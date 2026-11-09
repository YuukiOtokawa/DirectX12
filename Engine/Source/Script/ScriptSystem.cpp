// sol2 は <Windows.h>（Log.h が include する）より先に include する（LuaInclude.h の説明）
#include "Engine/Source/Script/LuaInclude.h"

#include "ScriptSystem.h"

#include <algorithm>
#include <chrono>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "Engine/Source/Utility/Log.h"
#include "Engine/Source/Utility/ResourcePath.h"

// 注意: Lua は C としてビルドしているので、Lua のエラーは longjmp で伝わる。
// Lua から呼ばれる C 関数（lua_CFunction）の中では、Lua の API がエラーを投げうる間は
// デストラクタを持つ C++ のオブジェクト（std::string など）を作らないこと（longjmp で飛ばされて解放されない）

namespace EngineCore::Script {

	namespace {
		namespace fs = std::filesystem;
		using Clock = std::chrono::steady_clock;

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
	}

	struct ScriptSystem::Impl {
		sol::state lua;
		bool watchdogEnabled = false;

		// 1つのチャンク（ファイルの中身）を読み込んで実行する。エラーならログに出して false
		// chunkName はエラー文に出る名前（"Rotator.lua:12: ..." の "Rotator.lua"）
		bool RunChunk(const std::string& chunkName, const std::string& source) {
			lua_State* L = lua.lua_state();
			const int base = lua_gettop(L);

			lua_pushcfunction(L, MessageHandler);
			const std::string name = "@" + chunkName;
			// "t": テキストだけを受け付ける（バイトコードは壊れた内容で VM を落とせるため）
			int status = luaL_loadbufferx(L, source.data(), source.size(), name.c_str(), "t");
			if (status == LUA_OK) {
				CallScope scope;
				status = lua_pcall(L, 0, 0, base + 1);
			}

			bool succeeded = status == LUA_OK;
			if (!succeeded) {
				const char* message = lua_tostring(L, -1);
				EngineCore::Log::Write(EngineCore::Log::Level::Error,
					std::string("[Lua] ") + (message ? message : "(unknown error)"));
			}
			lua_settop(L, base);
			return succeeded;
		}
	};

	ScriptSystem::ScriptSystem() : m_Impl(std::make_unique<Impl>()) {
		sol::state& lua = m_Impl->lua;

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
	}

	ScriptSystem::~ScriptSystem() = default;

	void ScriptSystem::SetWatchdogEnabled(bool enabled) {
		m_Impl->watchdogEnabled = enabled;
		lua_State* L = m_Impl->lua.lua_state();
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

	void ScriptSystem::LoadScripts() {
		const fs::path root = EngineCore::ResourcePath::Script("");

		std::error_code ec;
		if (!fs::is_directory(root, ec)) {
			EngineCore::Log::Write(EngineCore::Log::Level::Warning, "[Lua] Script folder not found: " + ToUtf8(root));
			return;
		}

		std::vector<fs::path> files;
		for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
			std::error_code fileError;
			if (it->is_regular_file(fileError) && IsLuaFile(it->path())) {
				files.push_back(it->path());
			}
		}
		if (ec) {
			EngineCore::Log::Write(EngineCore::Log::Level::Error, "[Lua] Failed to list scripts in " + ToUtf8(root) + ": " + ec.message());
		}
		// 実行順をファイル名順に固定する
		std::sort(files.begin(), files.end());

		for (const auto& file : files) {
			std::error_code relativeError;
			fs::path relative = fs::relative(file, root, relativeError);
			const std::string chunkName = ToUtf8(relativeError ? file : relative);

			std::string source;
			if (!ReadFile(file, source)) {
				EngineCore::Log::Write(EngineCore::Log::Level::Error, "[Lua] Failed to read " + chunkName);
				continue;
			}

			const auto start = Clock::now();
			if (m_Impl->RunChunk(chunkName, source)) {
				const double milliseconds = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
				EngineCore::Log::Write(EngineCore::Log::Level::Info,
					"[Lua] Loaded " + chunkName + " (" + std::to_string(milliseconds) + " ms)");
			}
		}
	}
}
