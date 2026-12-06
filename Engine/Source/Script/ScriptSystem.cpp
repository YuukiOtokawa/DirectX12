// sol2 は <Windows.h>（Log.h などが include する）より先に include する（LuaInclude.h の説明）
#include "Engine/Source/Script/LuaInclude.h"
#include "Engine/Source/Script/ScriptBindings.h"

#include "ScriptSystem.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "Engine/Source/Script/ScriptComponent.h"
#include "Engine/Source/Script/ScriptPrelude.h"
#include "Engine/Source/Manager/ComponentFactory.h"
#include "Engine/Source/Manager/ObjectManager.h"
#include "Engine/Source/GameObject/GameObject.h"
#include "Engine/Source/Utility/Log.h"
#include "Engine/Source/Utility/ResourcePath.h"

// 注意: Lua は C としてビルドしているので、Lua のエラーは longjmp で伝わる。
// Lua から呼ばれる C 関数（lua_CFunction）の中では、Lua の API がエラーを投げうる間は
// デストラクタを持つ C++ のオブジェクト（std::string など）を作らないこと（longjmp で飛ばされて解放されない）

namespace EngineCore::Script {

	namespace {
		namespace fs = std::filesystem;
		using Clock = std::chrono::steady_clock;

		ScriptSystem* s_Instance = nullptr;

		// 見張りのフックを呼ぶ間隔（Lua の命令数）。小さいほど早く止まるが遅くなる
		constexpr int WatchdogHookInstructionCount = 10000;

		// 見張りの状態。Lua VM は1つだけなので、ファイル内の変数で持つ
		int s_CallDepth = 0;				// スクリプト実行の入れ子の深さ。0 なら実行中ではない
		Clock::time_point s_Deadline{};		// 一番外側の実行を打ち切る時刻

		// 命令数フック。時間切れなら Lua のエラーにして実行を打ち切る
		// 時間切れの後は、実行が終わるまでフックのたびにエラーを投げ続ける（スクリプト側の pcall で握りつぶされても止まるように）
		void WatchdogHook(lua_State* L, lua_Debug*) {
			if (s_CallDepth == 0 || Clock::now() < s_Deadline) {
				return;
			}
			luaL_error(L, "script timed out (took longer than %.1f seconds; infinite loop?)", ScriptSystem::WatchdogLimitSeconds);
		}

		// スクリプトを1回実行する間だけ有効にする。入れ子になったら一番外側の時刻で打ち切る
		class CallScope {
		public:
			CallScope() {
				if (s_CallDepth++ == 0) {
					const auto limit = std::chrono::duration<double>(ScriptSystem::WatchdogLimitSeconds);
					s_Deadline = Clock::now() + std::chrono::duration_cast<Clock::duration>(limit);
				}
			}
			~CallScope() {
				--s_CallDepth;
			}
			CallScope(const CallScope&) = delete;
			CallScope& operator=(const CallScope&) = delete;
		};

		// lua_pcall のメッセージハンドラ。エラー文にスタックトレースを付ける（lua.c の msghandler と同じ）
		int MessageHandler(lua_State* L) {
			const char* message = lua_tostring(L, 1);
			if (!message) {
				if (luaL_callmeta(L, 1, "__tostring") && lua_type(L, -1) == LUA_TSTRING) {
					return 1;
				}
				message = lua_pushfstring(L, "(error object is a %s value)", luaL_typename(L, 1));
			}
			luaL_traceback(L, L, message, 1);
			return 1;
		}

		// 引数をすべて文字列にしてタブでつなぎ、スタックの一番上に積む（print と同じ書式）
		void PushJoinedArguments(lua_State* L) {
			const int count = lua_gettop(L);
			luaL_Buffer buffer;
			luaL_buffinit(L, &buffer);
			for (int i = 1; i <= count; ++i) {
				if (i > 1) {
					luaL_addchar(&buffer, '\t');
				}
				luaL_tolstring(L, i, nullptr);
				luaL_addvalue(&buffer);
			}
			luaL_pushresult(&buffer);
		}

		// print の置き換え。stdout ではなくエンジンのログ（ログウィンドウ）に出す
		int LuaPrint(lua_State* L) {
			PushJoinedArguments(L);
			size_t length = 0;
			const char* text = lua_tolstring(L, -1, &length);
			// ここから先は Lua のエラーが起きないので、C++ の文字列を作ってよい
			EngineCore::Log::Write(EngineCore::Log::Level::Info, "[Lua] " + std::string(text, length));
			return 0;
		}

		// Log.Info / Log.Warning / Log.Error。レベルは upvalue に入れておく
		int LuaLog(lua_State* L) {
			const auto level = static_cast<EngineCore::Log::Level>(lua_tointeger(L, lua_upvalueindex(1)));
			PushJoinedArguments(L);
			size_t length = 0;
			const char* text = lua_tolstring(L, -1, &length);
			EngineCore::Log::Write(level, "[Lua] " + std::string(text, length));
			return 0;
		}

		void RegisterLogFunction(lua_State* L, const char* name, EngineCore::Log::Level level) {
			lua_pushinteger(L, static_cast<lua_Integer>(level));
			lua_pushcclosure(L, LuaLog, 1);
			lua_setfield(L, -2, name);
		}

		std::string ToUtf8(const fs::path& path) {
			const std::u8string text = path.generic_u8string();
			return std::string(reinterpret_cast<const char*>(text.data()), text.size());
		}

		fs::path PathFromUtf8(const std::string& utf8) {
			return fs::path(reinterpret_cast<const char8_t*>(utf8.c_str()));
		}

		bool IsLuaFile(const fs::path& path) {
			std::wstring extension = path.extension().wstring();
			std::transform(extension.begin(), extension.end(), extension.begin(),
				[](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
			return extension == L".lua";
		}

		bool ReadFile(const fs::path& path, std::string& out) {
			std::ifstream stream(path, std::ios::binary);
			if (!stream) {
				return false;
			}
			out.assign(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
			// エディタが付ける UTF-8 の BOM は Lua の構文エラーになるので外す
			if (out.size() >= 3 && out.compare(0, 3, "\xEF\xBB\xBF") == 0) {
				out.erase(0, 3);
			}
			return true;
		}

		void LogError(const std::string& message) {
			EngineCore::Log::Write(EngineCore::Log::Level::Error, "[Lua] " + message);
		}

		std::string ObjectName(std::uint64_t id) {
			General::GameObject* object = Manager::ObjectManager::GetInstance()->FindObject(id);
			return object ? object->GetName() : std::string("(destroyed)");
		}

		// --- プロパティの読み書き（Inspector 用） ---
		// どれも rawget / rawset だけを使い、Lua のコードを実行しない（メタメソッドを呼ばないので Lua のエラーは起きない）

		// t[key] を積む（メタメソッドを使わない）
		void RawGetField(lua_State* L, int tableIndex, const char* key) {
			tableIndex = lua_absindex(L, tableIndex);
			lua_pushstring(L, key);
			lua_rawget(L, tableIndex);
		}

		// Asteroid.classes[className] を積む。クラスの表なら true
		bool PushClass(lua_State* L, const std::string& className) {
			lua_getfield(L, LUA_REGISTRYINDEX, ClassTableRegistryKey);
			lua_pushlstring(L, className.data(), className.size());
			lua_rawget(L, -2);
			lua_remove(L, -2);
			return lua_istable(L, -1);
		}

		// Asteroid.instances[handle] を積む。インスタンスの表なら true
		bool PushInstance(lua_State* L, std::int64_t handle) {
			lua_getfield(L, LUA_REGISTRYINDEX, InstanceTableRegistryKey);
			lua_rawgeti(L, -1, static_cast<lua_Integer>(handle));
			lua_remove(L, -2);
			return lua_istable(L, -1);
		}

		std::optional<PropertyType> ParsePropertyType(const char* name) {
			if (!name) return std::nullopt;
			static const std::pair<const char*, PropertyType> types[] = {
				{ "Number", PropertyType::Number }, { "Integer", PropertyType::Integer },
				{ "Boolean", PropertyType::Boolean }, { "String", PropertyType::String },
				{ "Vector3", PropertyType::Vector3 }, { "GameObject", PropertyType::GameObject },
			};
			for (const auto& [text, type] : types) {
				if (std::strcmp(name, text) == 0) return type;
			}
			return std::nullopt;
		}

		// スタックの index の値を、type の値として読む。型が合わなければ false
		bool ReadValue(lua_State* L, int index, PropertyType type, PropertyValue& out) {
			index = lua_absindex(L, index);
			switch (type) {
			case PropertyType::Number:
				if (lua_type(L, index) != LUA_TNUMBER) return false;
				out = static_cast<double>(lua_tonumber(L, index));
				return true;
			case PropertyType::Integer:
				if (!lua_isinteger(L, index)) return false;
				out = static_cast<std::int64_t>(lua_tointeger(L, index));
				return true;
			case PropertyType::Boolean:
				if (lua_type(L, index) != LUA_TBOOLEAN) return false;
				out = lua_toboolean(L, index) != 0;
				return true;
			case PropertyType::String: {
				// lua_isstring は数値でも true になるので、型で調べる
				if (lua_type(L, index) != LUA_TSTRING) return false;
				size_t length = 0;
				const char* text = lua_tolstring(L, index, &length);
				out = std::string(text, length);
				return true;
			}
			case PropertyType::Vector3: {
				sol::object value(L, index);
				if (!value.is<Vector3>()) return false;
				out = value.as<Vector3>();
				return true;
			}
			case PropertyType::GameObject: {
				if (lua_isnil(L, index)) {
					out = GameObjectValue{};
					return true;
				}
				sol::object value(L, index);
				if (!value.is<GameObjectRef>()) return false;
				out = GameObjectValue{ value.as<GameObjectRef>().id };
				return true;
			}
			}
			return false;
		}

		// value を type の Lua の値として積む。value の型が type と合わなければ何も積まずに false
		bool PushValue(lua_State* L, PropertyType type, const PropertyValue& value) {
			switch (type) {
			case PropertyType::Number:
				if (auto* v = std::get_if<double>(&value)) { lua_pushnumber(L, *v); return true; }
				return false;
			case PropertyType::Integer:
				if (auto* v = std::get_if<std::int64_t>(&value)) { lua_pushinteger(L, static_cast<lua_Integer>(*v)); return true; }
				return false;
			case PropertyType::Boolean:
				if (auto* v = std::get_if<bool>(&value)) { lua_pushboolean(L, *v ? 1 : 0); return true; }
				return false;
			case PropertyType::String:
				if (auto* v = std::get_if<std::string>(&value)) { lua_pushlstring(L, v->data(), v->size()); return true; }
				return false;
			case PropertyType::Vector3:
				// 新しい userdata を作る（他のインスタンスや既定値と同じ値を共有しない）
				if (auto* v = std::get_if<Vector3>(&value)) { sol::stack::push(L, *v); return true; }
				return false;
			case PropertyType::GameObject:
				if (auto* v = std::get_if<GameObjectValue>(&value)) {
					if (v->id == 0) {
						lua_pushnil(L);
					}
					else {
						sol::stack::push(L, GameObjectRef{ v->id });
					}
					return true;
				}
				return false;
			}
			return false;
		}
	}

	struct ScriptSystem::Impl {
		struct InstanceInfo {
			std::string className;
			std::uint64_t ownerId = 0;
			bool faulted = false;
			std::string fault;
			// クラスのファイルが消えた（Missing Script）。フィールドは残し、コールバックは呼ばない
			bool missing = false;
		};

		// 監視している .lua ファイル
		struct ScriptFile {
			fs::file_time_type lastWrite{};
			// このファイルが定義しているクラス名。読み込みに失敗して、まだ一度もクラスを定義していなければ空
			std::string className;
		};

		sol::state lua;
		bool watchdogEnabled = false;
		bool running = false;
		bool hotReloadEnabled = false;
		bool deferAwake = false;
		Clock::time_point nextPoll{};
		bool warnedMissingFolder = false;

		// prelude の Asteroid 表の関数（レジストリの参照）
		int refCall = LUA_NOREF;
		int refCreateInstance = LUA_NOREF;
		int refDestroyInstance = LUA_NOREF;
		int refRegisterClass = LUA_NOREF;
		int refReloadClass = LUA_NOREF;
		int refSetLoading = LUA_NOREF;

		// 使えるクラス（Add Component に出る）
		std::set<std::string> classNames;
		// ファイルが消えたクラス。Lua 側のクラスの表は残っていて、同じ名前のファイルが戻ると再接続する
		std::set<std::string> missingClasses;
		// クラス名 → そのクラスを定義しているファイル
		std::map<std::string, fs::path> classOwners;
		// 監視している .lua ファイル（パス順）
		std::map<fs::path, ScriptFile> files;
		// 呼び出しの途中で要素が増減しても他の要素が動かないよう、std::map にする
		std::map<InstanceHandle, InstanceInfo> instances;
		InstanceHandle nextHandle = 1;

		lua_State* State() { return lua.lua_state(); }

		// レジストリの関数 functionRef を、pushArgs が積んだ引数で保護呼び出しする（戻り値は捨てる）
		// pushArgs は引数を積んで、その数を返す。失敗したら error にスタックトレース付きのエラー文を入れて false
		template <typename PushArgs>
		bool Invoke(int functionRef, PushArgs&& pushArgs, std::string* error) {
			lua_State* L = State();
			const int base = lua_gettop(L);
			lua_pushcfunction(L, MessageHandler);
			lua_rawgeti(L, LUA_REGISTRYINDEX, functionRef);
			const int argumentCount = pushArgs(L);
			int status;
			{
				CallScope scope;
				status = lua_pcall(L, argumentCount, 0, base + 1);
			}
			if (status != LUA_OK && error) {
				const char* message = lua_tostring(L, -1);
				*error = message ? message : "(unknown error)";
			}
			lua_settop(L, base);
			return status == LUA_OK;
		}

		void SetLoading(bool loading) {
			Invoke(refSetLoading, [loading](lua_State* L) { lua_pushboolean(L, loading ? 1 : 0); return 1; }, nullptr);
		}

		// Asteroid.call(handle, method[, deltaTime])。失敗したらインスタンスを停止してログに出す
		void CallMethod(InstanceHandle handle, const char* method, const float* deltaTime) {
			const auto it = instances.find(handle);
			if (it == instances.end() || it->second.faulted || it->second.missing) {
				return;
			}
			const std::string className = it->second.className;
			const std::uint64_t ownerId = it->second.ownerId;

			std::string error;
			const bool succeeded = Invoke(refCall, [&](lua_State* L) {
				lua_pushinteger(L, static_cast<lua_Integer>(handle));
				lua_pushstring(L, method);
				if (deltaTime) {
					lua_pushnumber(L, *deltaTime);
					return 3;
				}
				return 2;
			}, &error);
			if (succeeded) {
				return;
			}

			// 呼び出しの中でインスタンスが消えていることもあるので、引き直す
			const auto again = instances.find(handle);
			if (again != instances.end()) {
				again->second.faulted = true;
				again->second.fault = error;
			}
			LogError(className + " on '" + ObjectName(ownerId) + "' stopped in " + method + ": " + error);
		}

		// prelude を実行し、Asteroid 表の関数をレジストリに取っておく。prelude はエンジンのコードなので、失敗したら例外にする
		void RunPrelude(sol::table native) {
			lua_State* L = State();
			const int base = lua_gettop(L);
			lua_pushcfunction(L, MessageHandler);
			if (luaL_loadbufferx(L, ScriptPrelude, std::strlen(ScriptPrelude), "=[AsteroidPrelude]", "t") != LUA_OK) {
				const std::string message = lua_tostring(L, -1);
				lua_settop(L, base);
				throw std::runtime_error("Failed to load the script prelude: " + message);
			}
			sol::stack::push(L, native);
			if (lua_pcall(L, 1, 1, base + 1) != LUA_OK) {
				const std::string message = lua_tostring(L, -1);
				lua_settop(L, base);
				throw std::runtime_error("Failed to run the script prelude: " + message);
			}

			// スタック: [handler] [Asteroid]
			auto takeFunction = [L](const char* name) {
				lua_getfield(L, -1, name);
				return luaL_ref(L, LUA_REGISTRYINDEX);
			};
			refCall = takeFunction("call");
			refCreateInstance = takeFunction("createInstance");
			refDestroyInstance = takeFunction("destroyInstance");
			refRegisterClass = takeFunction("registerClass");
			refReloadClass = takeFunction("reloadClass");
			refSetLoading = takeFunction("setLoading");

			// バインディング（GameObject:GetComponent）がインスタンスを引けるよう、インスタンス表をレジストリに置く
			lua_getfield(L, -1, "instances");
			lua_setfield(L, LUA_REGISTRYINDEX, InstanceTableRegistryKey);
			// Inspector がプロパティの宣言を読めるよう、クラス表もレジストリに置く
			lua_getfield(L, -1, "classes");
			lua_setfield(L, LUA_REGISTRYINDEX, ClassTableRegistryKey);

			lua_settop(L, base);
		}

		// 1つのファイルを実行し、戻り値をクラス className として登録する。エラーならログに出して false
		// reload が true なら、登録済みのクラスの中身を入れ替える（Asteroid.reloadClass）。型が変わったプロパティの名前を typeChanged に入れる
		// chunkName はエラー文に出る名前（"Rotator.lua:12: ..." の "Rotator.lua"）。バイトコードではコンパイル時の名前が使われる
		// mode は luaL_loadbufferx のモード。"t" はテキストだけ、"b" はバイトコードだけ
		// 壊れた・細工されたバイトコードは VM を落とせるので、"b" は exe に埋め込んだパック（LoadPack）にだけ使う
		bool LoadClass(const std::string& chunkName, const std::string& className, const std::string& source,
			const char* mode, bool reload, std::vector<std::string>* typeChanged) {
			lua_State* L = State();
			const int base = lua_gettop(L);

			SetLoading(true);
			lua_pushcfunction(L, MessageHandler);
			const std::string name = "@" + chunkName;
			int status = luaL_loadbufferx(L, source.data(), source.size(), name.c_str(), mode);
			if (status == LUA_OK) {
				CallScope scope;
				status = lua_pcall(L, 0, 1, base + 1);
			}
			SetLoading(false);

			if (status == LUA_OK) {
				// スタック: [handler] [ファイルの戻り値]
				lua_rawgeti(L, LUA_REGISTRYINDEX, reload ? refReloadClass : refRegisterClass);
				lua_pushlstring(L, className.data(), className.size());
				lua_pushvalue(L, base + 2);
				status = lua_pcall(L, 2, 1, base + 1);

				// reloadClass は型が変わったプロパティの名前の配列を返す
				if (status == LUA_OK && typeChanged && lua_istable(L, -1)) {
					const lua_Integer count = static_cast<lua_Integer>(lua_rawlen(L, -1));
					for (lua_Integer i = 1; i <= count; ++i) {
						lua_rawgeti(L, -1, i);
						if (lua_type(L, -1) == LUA_TSTRING) {
							typeChanged->push_back(lua_tostring(L, -1));
						}
						lua_pop(L, 1);
					}
				}
			}

			const bool succeeded = status == LUA_OK;
			if (!succeeded) {
				const char* message = lua_tostring(L, -1);
				LogError(message ? message : "(unknown error)");
			}
			lua_settop(L, base);
			return succeeded;
		}

		std::vector<InstanceHandle> InstancesOf(const std::string& className) const {
			std::vector<InstanceHandle> handles;
			for (const auto& [handle, info] : instances) {
				if (info.className == className) {
					handles.push_back(handle);
				}
			}
			return handles;
		}

		void RegisterFactory(const std::string& className) {
			auto* factory = Manager::ComponentFactory::GetInstance();
			if (!factory->IsRegistered(className)) {
				factory->RegisterComponent(className, [className]() -> std::unique_ptr<General::Component> {
					return std::make_unique<ScriptComponent>(className);
				});
			}
		}

		// クラスのファイルが消えた。付いているインスタンスは Missing Script にし、Add Component から外す
		void MarkMissing(const std::string& className) {
			if (classNames.erase(className) == 0) {
				return;
			}
			missingClasses.insert(className);
			classOwners.erase(className);
			Manager::ComponentFactory::GetInstance()->UnregisterComponent(className);
			for (const InstanceHandle handle : InstancesOf(className)) {
				instances[handle].missing = true;
			}
		}

		// 名前の検査をしてから読み込み、クラスを登録する（ファイルからとパックからで共通）
		// owner はクラスを定義している場所（ファイルのパス。パックならパック内の相対パス）。読み込めたら true
		bool LoadSource(const fs::path& owner, const std::string& chunkName, const std::string& source, const char* mode) {
			// クラス名はファイル名（拡張子なし）
			const std::string className = ToUtf8(owner.stem());

			// 同じクラス名を別のファイルが定義している
			const auto existing = classOwners.find(className);
			if (existing != classOwners.end() && existing->second != owner) {
				LogError(chunkName + ": class '" + className + "' is already defined by " + ToUtf8(existing->second.filename()) + " (skipped)");
				return false;
			}
			// C++ のコンポーネントと同じ名前（自分が登録したクラス・消えたクラスの名前は除く）
			const bool knownClass = classNames.count(className) != 0 || missingClasses.count(className) != 0;
			if (!knownClass && Manager::ComponentFactory::GetInstance()->IsRegistered(className)) {
				LogError(chunkName + ": '" + className + "' is the name of a C++ component (skipped; rename the file)");
				return false;
			}

			const auto start = Clock::now();
			std::vector<std::string> typeChanged;
			if (!LoadClass(chunkName, className, source, mode, knownClass, &typeChanged)) {
				if (classNames.count(className) != 0) {
					EngineCore::Log::Write(EngineCore::Log::Level::Warning,
						"[Lua] " + chunkName + " has errors; " + className + " keeps running the previous version");
				}
				return false;
			}
			const double milliseconds = std::chrono::duration<double, std::milli>(Clock::now() - start).count();

			classOwners[className] = owner;
			classNames.insert(className);
			const bool wasMissing = missingClasses.erase(className) != 0;
			RegisterFactory(className);

			if (!knownClass) {
				EngineCore::Log::Write(EngineCore::Log::Level::Info,
					"[Lua] Loaded class " + className + " from " + chunkName + " (" + std::to_string(milliseconds) + " ms)");
				return true;
			}

			// ホットリロード: 停止・Missing を解除して OnReload を呼ぶ（Awake / Start は呼び直さない）
			EngineCore::Log::Write(EngineCore::Log::Level::Info,
				std::string("[Lua] ") + (wasMissing ? "Reconnected " : "Reloaded ") + className + " from " + chunkName +
				" (" + std::to_string(milliseconds) + " ms)");
			for (const auto& name : typeChanged) {
				EngineCore::Log::Write(EngineCore::Log::Level::Warning,
					"[Lua] " + className + "." + name + ": the property type changed; reset to the default value");
			}
			const auto handles = InstancesOf(className);
			for (const InstanceHandle handle : handles) {
				auto& info = instances[handle];
				info.faulted = false;
				info.fault.clear();
				info.missing = false;
			}
			for (const InstanceHandle handle : handles) {
				CallMethod(handle, "OnReload", nullptr);
			}
			return true;
		}

		// 1つのファイルを（再）読み込みする。ファイルの更新時刻は呼び出し側が file に入れておく
		void LoadFile(const fs::path& root, const fs::path& path, ScriptFile& file) {
			std::error_code relativeError;
			const fs::path relative = fs::relative(path, root, relativeError);
			const std::string chunkName = ToUtf8(relativeError ? path : relative);

			std::string source;
			if (!ReadFile(path, source)) {
				// エディタが書き込み中などで読めないときは、次の確認でもう一度読む
				file.lastWrite = {};
				LogError("Failed to read " + chunkName);
				return;
			}
			// ファイルからはテキストだけを読む
			if (LoadSource(path, chunkName, source, "t")) {
				file.className = ToUtf8(path.stem());
			}
		}

		// ScriptCompiler が作ったパック（exe に埋め込んだもの）を読む。形式は Tools/ScriptCompiler/Main.cpp の説明
		void LoadPack(const void* data, std::size_t size) {
			const auto* bytes = static_cast<const unsigned char*>(data);
			std::size_t offset = 0;
			auto readUInt32 = [&](std::uint32_t& value) {
				if (size - offset < 4) return false;
				value = static_cast<std::uint32_t>(bytes[offset]) | (static_cast<std::uint32_t>(bytes[offset + 1]) << 8) |
					(static_cast<std::uint32_t>(bytes[offset + 2]) << 16) | (static_cast<std::uint32_t>(bytes[offset + 3]) << 24);
				offset += 4;
				return true;
			};
			auto readBytes = [&](std::uint32_t length, std::string& out) {
				if (size - offset < length) return false;
				out.assign(reinterpret_cast<const char*>(bytes + offset), length);
				offset += length;
				return true;
			};

			std::string magic;
			std::uint32_t version = 0;
			std::uint32_t count = 0;
			if (!data || !readBytes(4, magic) || magic != "ASCR" || !readUInt32(version) || !readUInt32(count)) {
				LogError("The embedded script pack is broken (bad header)");
				return;
			}
			if (version != 1) {
				LogError("The embedded script pack has an unsupported version " + std::to_string(version));
				return;
			}

			for (std::uint32_t i = 0; i < count; ++i) {
				std::uint32_t nameLength = 0;
				std::uint32_t codeLength = 0;
				std::string name;
				std::string bytecode;
				if (!readUInt32(nameLength) || !readBytes(nameLength, name) || !readUInt32(codeLength) || !readBytes(codeLength, bytecode)) {
					LogError("The embedded script pack is broken (entry " + std::to_string(i) + ")");
					return;
				}
				const fs::path owner(std::u8string(reinterpret_cast<const char8_t*>(name.data()), name.size()));
				LoadSource(owner, name, bytecode, "b");
			}
			EngineCore::Log::Write(EngineCore::Log::Level::Info,
				"[Lua] Loaded " + std::to_string(classNames.size()) + " class(es) from the embedded script pack");
		}

		// スクリプトのフォルダを調べ、増えた・変わったファイルを読み込み、消えたファイルのクラスを Missing にする
		void Scan() {
			const fs::path root = PathFromUtf8(EngineCore::ResourcePath::Script(""));

			std::map<fs::path, fs::file_time_type> current;
			std::error_code ec;
			if (fs::is_directory(root, ec)) {
				warnedMissingFolder = false;
				for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
					std::error_code fileError;
					if (it->is_regular_file(fileError) && IsLuaFile(it->path())) {
						const auto time = fs::last_write_time(it->path(), fileError);
						if (!fileError) {
							current[it->path()] = time;
						}
					}
				}
				if (ec) {
					LogError("Failed to list scripts in " + ToUtf8(root) + ": " + ec.message());
					return;	// 一覧が不完全なので、消えたファイルの扱いをしない
				}
			}
			else if (!warnedMissingFolder) {
				warnedMissingFolder = true;
				EngineCore::Log::Write(EngineCore::Log::Level::Warning, "[Lua] Script folder not found: " + ToUtf8(root));
			}

			// 消えたファイル
			for (auto it = files.begin(); it != files.end();) {
				if (current.count(it->first) != 0) {
					++it;
					continue;
				}
				const std::string& className = it->second.className;
				if (!className.empty() && classOwners.count(className) != 0 && classOwners[className] == it->first) {
					EngineCore::Log::Write(EngineCore::Log::Level::Warning,
						"[Lua] " + ToUtf8(it->first.filename()) + " was removed or renamed; " + className + " components are now Missing Script");
					MarkMissing(className);
				}
				it = files.erase(it);
			}

			// 増えた・変わったファイル（パス順。クラス名が重複したときに、どちらが残るかを決めるため）
			for (const auto& [path, time] : current) {
				const auto found = files.find(path);
				if (found != files.end() && found->second.lastWrite == time) {
					continue;
				}
				ScriptFile& file = files[path];
				file.lastWrite = time;
				LoadFile(root, path, file);
			}
		}

		void InitializeLuaState() {
			// io / os / package / debug は開かない（ファイル・プロセス・DLL を触れるため）
			lua.open_libraries(sol::lib::base, sol::lib::table, sol::lib::string,
				sol::lib::math, sol::lib::utf8, sol::lib::coroutine);

			lua_State* L = lua.lua_state();

			// base のうち、ファイルを読む関数と、バイトコードを読める load は消す
			lua_pushnil(L);
			lua_setglobal(L, "dofile");
			lua_pushnil(L);
			lua_setglobal(L, "loadfile");
			lua_pushnil(L);
			lua_setglobal(L, "load");

			lua_register(L, "print", LuaPrint);

			lua_newtable(L);
			RegisterLogFunction(L, "Info", EngineCore::Log::Level::Info);
			RegisterLogFunction(L, "Warning", EngineCore::Log::Level::Warning);
			RegisterLogFunction(L, "Error", EngineCore::Log::Level::Error);
			lua_setglobal(L, "Log");

			// GameObject / Transform / Vector3 と、クラスの仕組み（Script / Type / Time / Input）
			RunPrelude(RegisterBindings(lua));
		}
	};

	ScriptSystem* ScriptSystem::GetInstance() {
		return s_Instance;
	}

	ScriptSystem::ScriptSystem() : m_Impl(std::make_unique<Impl>()) {
		m_Impl->InitializeLuaState();
		s_Instance = this;
	}

	ScriptSystem::~ScriptSystem() {
		// 以後、残っている ScriptComponent のデストラクタは何もしない（Lua VM はこの後 Impl と一緒に閉じる）
		if (s_Instance == this) {
			s_Instance = nullptr;
		}
	}

	void ScriptSystem::SetWatchdogEnabled(bool enabled) {
		m_Impl->watchdogEnabled = enabled;
		lua_State* L = m_Impl->State();
		if (enabled) {
			lua_sethook(L, WatchdogHook, LUA_MASKCOUNT, WatchdogHookInstructionCount);
		}
		else {
			lua_sethook(L, nullptr, 0, 0);
		}
	}

	bool ScriptSystem::IsWatchdogEnabled() const {
		return m_Impl->watchdogEnabled;
	}

	void ScriptSystem::SetRunning(bool running) {
		m_Impl->running = running;
	}

	bool ScriptSystem::IsRunning() const {
		return m_Impl->running;
	}

	void ScriptSystem::LoadScripts() {
		m_Impl->Scan();
		m_Impl->nextPoll = Clock::now() + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(HotReloadIntervalSeconds));
	}

	void ScriptSystem::LoadScriptsFromPack(const void* data, std::size_t size) {
		m_Impl->LoadPack(data, size);
	}

	void ScriptSystem::Reset() {
		if (auto* factory = Manager::ComponentFactory::GetInstance()) {
			for (const auto& className : m_Impl->classNames) {
				factory->UnregisterComponent(className);
			}
			for (const auto& className : m_Impl->missingClasses) {
				factory->UnregisterComponent(className);
			}
		}

		m_Impl->files.clear();
		m_Impl->classNames.clear();
		m_Impl->classOwners.clear();
		m_Impl->missingClasses.clear();
		m_Impl->instances.clear();
		m_Impl->nextHandle = 1;
		m_Impl->nextPoll = {};
		m_Impl->warnedMissingFolder = false;
		m_Impl->deferAwake = false;

		m_Impl->refCall = LUA_NOREF;
		m_Impl->refCreateInstance = LUA_NOREF;
		m_Impl->refDestroyInstance = LUA_NOREF;
		m_Impl->refRegisterClass = LUA_NOREF;
		m_Impl->refReloadClass = LUA_NOREF;
		m_Impl->refSetLoading = LUA_NOREF;

		m_Impl->lua = sol::state();
		m_Impl->InitializeLuaState();
		SetWatchdogEnabled(m_Impl->watchdogEnabled);
	}

	void ScriptSystem::SetHotReloadEnabled(bool enabled) {
		m_Impl->hotReloadEnabled = enabled;
	}

	bool ScriptSystem::IsHotReloadEnabled() const {
		return m_Impl->hotReloadEnabled;
	}

	void ScriptSystem::Update() {
		if (!m_Impl->hotReloadEnabled) {
			return;
		}
		const auto now = Clock::now();
		if (now < m_Impl->nextPoll) {
			return;
		}
		m_Impl->nextPoll = now + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(HotReloadIntervalSeconds));
		m_Impl->Scan();
	}

	bool ScriptSystem::IsMissing(InstanceHandle handle) const {
		const auto it = m_Impl->instances.find(handle);
		return it != m_Impl->instances.end() && it->second.missing;
	}

	bool ScriptSystem::HasClass(const std::string& className) const {
		return m_Impl->classNames.count(className) != 0;
	}

	std::vector<std::string> ScriptSystem::GetClassNames() const {
		return std::vector<std::string>(m_Impl->classNames.begin(), m_Impl->classNames.end());
	}

	ScriptSystem::InstanceHandle ScriptSystem::CreateInstance(const std::string& className, General::GameObject* owner) {
		if (!owner) {
			return 0;
		}
		if (!HasClass(className)) {
			LogError("script class '" + className + "' is not loaded");
			return 0;
		}

		const InstanceHandle handle = m_Impl->nextHandle++;
		const GameObjectRef ownerRef{ owner->GetID() };
		std::string error;
		const bool created = m_Impl->Invoke(m_Impl->refCreateInstance, [&](lua_State* L) {
			lua_pushinteger(L, static_cast<lua_Integer>(handle));
			lua_pushlstring(L, className.data(), className.size());
			sol::stack::push(L, ownerRef);
			return 3;
		}, &error);
		if (!created) {
			LogError("Failed to create " + className + " on '" + owner->GetName() + "': " + error);
			return 0;
		}

		m_Impl->instances.emplace(handle, Impl::InstanceInfo{ className, owner->GetID() });
		if (!m_Impl->deferAwake) {
			m_Impl->CallMethod(handle, "Awake", nullptr);
		}
		return handle;
	}

	void ScriptSystem::SetDeferAwake(bool defer) {
		m_Impl->deferAwake = defer;
	}

	bool ScriptSystem::IsDeferAwake() const {
		return m_Impl->deferAwake;
	}

	void ScriptSystem::CallAwake(InstanceHandle handle) {
		m_Impl->CallMethod(handle, "Awake", nullptr);
	}

	void ScriptSystem::DestroyInstance(InstanceHandle handle) {
		if (m_Impl->instances.erase(handle) == 0) {
			return;
		}
		m_Impl->Invoke(m_Impl->refDestroyInstance, [handle](lua_State* L) {
			lua_pushinteger(L, static_cast<lua_Integer>(handle));
			return 1;
		}, nullptr);
	}

	void ScriptSystem::CallStart(InstanceHandle handle) {
		m_Impl->CallMethod(handle, "Start", nullptr);
	}

	void ScriptSystem::CallUpdate(InstanceHandle handle, float deltaTime) {
		m_Impl->CallMethod(handle, "Update", &deltaTime);
	}

	void ScriptSystem::CallLateUpdate(InstanceHandle handle, float deltaTime) {
		m_Impl->CallMethod(handle, "LateUpdate", &deltaTime);
	}

	void ScriptSystem::CallOnDestroy(InstanceHandle handle) {
		m_Impl->CallMethod(handle, "OnDestroy", nullptr);
	}

	bool ScriptSystem::IsFaulted(InstanceHandle handle) const {
		const auto it = m_Impl->instances.find(handle);
		return it != m_Impl->instances.end() && it->second.faulted;
	}

	std::string ScriptSystem::GetFaultMessage(InstanceHandle handle) const {
		const auto it = m_Impl->instances.find(handle);
		return it != m_Impl->instances.end() ? it->second.fault : std::string();
	}

	void ScriptSystem::Resume(InstanceHandle handle) {
		const auto it = m_Impl->instances.find(handle);
		if (it != m_Impl->instances.end()) {
			it->second.faulted = false;
			it->second.fault.clear();
		}
	}

	std::vector<PropertyInfo> ScriptSystem::GetProperties(const std::string& className) const {
		std::vector<PropertyInfo> properties;
		lua_State* L = m_Impl->State();
		const int base = lua_gettop(L);

		if (PushClass(L, className)) {
			const int classIndex = lua_gettop(L);
			RawGetField(L, classIndex, "__propertyOrder");
			const int orderIndex = lua_gettop(L);
			RawGetField(L, classIndex, "__properties");
			const int propertiesIndex = lua_gettop(L);

			if (lua_istable(L, orderIndex) && lua_istable(L, propertiesIndex)) {
				const lua_Integer count = static_cast<lua_Integer>(lua_rawlen(L, orderIndex));
				for (lua_Integer i = 1; i <= count; ++i) {
					lua_rawgeti(L, orderIndex, i);
					if (lua_type(L, -1) == LUA_TSTRING) {
						PropertyInfo info;
						info.name = lua_tostring(L, -1);
						lua_rawget(L, propertiesIndex);	// 名前を取り除いて、宣言の表を積む
						const int declaration = lua_gettop(L);
						if (lua_istable(L, declaration)) {
							RawGetField(L, declaration, "type");
							const auto type = ParsePropertyType(lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : nullptr);
							RawGetField(L, declaration, "min");
							if (lua_type(L, -1) == LUA_TNUMBER) info.min = lua_tonumber(L, -1);
							RawGetField(L, declaration, "max");
							if (lua_type(L, -1) == LUA_TNUMBER) info.max = lua_tonumber(L, -1);
							RawGetField(L, declaration, "tooltip");
							if (lua_type(L, -1) == LUA_TSTRING) info.tooltip = lua_tostring(L, -1);
							if (type) {
								info.type = *type;
								properties.push_back(std::move(info));
							}
						}
					}
					lua_settop(L, propertiesIndex);
				}
			}
		}

		lua_settop(L, base);
		return properties;
	}

	bool ScriptSystem::GetProperty(InstanceHandle handle, const PropertyInfo& property, PropertyValue& out) const {
		lua_State* L = m_Impl->State();
		const int base = lua_gettop(L);
		bool succeeded = false;
		if (PushInstance(L, handle)) {
			RawGetField(L, -1, property.name.c_str());
			succeeded = ReadValue(L, -1, property.type, out);
		}
		lua_settop(L, base);
		return succeeded;
	}

	void ScriptSystem::SetProperty(InstanceHandle handle, const PropertyInfo& property, const PropertyValue& value) {
		lua_State* L = m_Impl->State();
		const int base = lua_gettop(L);
		if (PushInstance(L, handle)) {
			const int instanceIndex = lua_gettop(L);
			lua_pushlstring(L, property.name.data(), property.name.size());
			if (PushValue(L, property.type, value)) {
				lua_rawset(L, instanceIndex);
			}
		}
		lua_settop(L, base);
	}

	void ScriptSystem::ResetProperty(InstanceHandle handle, const PropertyInfo& property) {
		const auto it = m_Impl->instances.find(handle);
		if (it == m_Impl->instances.end()) {
			return;
		}

		// 既定値を読む（Vector3 は SetProperty が新しい userdata を作るので、既定値と共有しない）
		lua_State* L = m_Impl->State();
		const int base = lua_gettop(L);
		PropertyValue defaultValue;
		bool found = false;
		if (PushClass(L, it->second.className)) {
			RawGetField(L, -1, "__properties");
			if (lua_istable(L, -1)) {
				RawGetField(L, -1, property.name.c_str());
				if (lua_istable(L, -1)) {
					RawGetField(L, -1, "default");
					found = ReadValue(L, -1, property.type, defaultValue);
				}
			}
		}
		lua_settop(L, base);

		if (found) {
			SetProperty(handle, property, defaultValue);
		}
	}
}
