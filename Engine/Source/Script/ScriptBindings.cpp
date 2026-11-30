// sol2 は <Windows.h> より先に include する（LuaInclude.h の説明）
#include "Engine/Source/Script/ScriptBindings.h"

// Lua に公開する型・関数・キー名を変えたら、型定義 Engine/ScriptTypes/Asteroid.lua（エディタ補完用）も直す

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <unordered_map>

#include "Engine/Source/Script/ScriptComponent.h"
#include "Engine/Source/Manager/ObjectManager.h"
#include "Engine/Source/Manager/ComponentFactory.h"
#include "Engine/Source/GameObject/GameObject.h"
#include "Engine/Source/Component/Transform/Transform.h"
#include "Engine/Source/Utility/FrameTime.h"
#include "Engine/Source/Input/Input.h"
#include "Engine/Source/Scene/SceneManager.h"
#include "Engine/Source/Script/ScriptSystem.h"
#include "Engine/Source/Utility/Log.h"
#include "Engine/Source/Utility/ResourcePath.h"

#include <Windows.h>

// Lua から呼ばれる C++ の関数（sol2 のバインディング）では、エラーを std::runtime_error で投げる。
// sol2 が受け止めて Lua のエラーにするので、スクリプトからはふつうの Lua のエラーに見える（エンジンは落ちない）

namespace EngineCore::Script {

	namespace {

		Manager::ObjectManager& Objects() {
			return *Manager::ObjectManager::GetInstance();
		}

		General::GameObject* Resolve(const GameObjectRef& ref) {
			General::GameObject* object = Objects().FindObject(ref.id);
			if (!object) {
				throw std::runtime_error("attempt to access a destroyed GameObject");
			}
			return object;
		}

		General::Transform* Resolve(const TransformRef& ref) {
			General::GameObject* object = Objects().FindObject(ref.objectId);
			if (!object) {
				throw std::runtime_error("attempt to access the Transform of a destroyed GameObject");
			}
			General::Transform* transform = object->GetComponent<General::Transform>();
			if (!transform) {
				throw std::runtime_error("the GameObject '" + object->GetName() + "' has no Transform");
			}
			return transform;
		}

		// コンポーネントを Lua の値にする
		// Lua のスクリプト → そのインスタンス（self と同じ表）、Transform → TransformRef、それ以外（未対応の C++ コンポーネント） → nil
		sol::object ComponentToLua(lua_State* L, General::Component* component) {
			if (!component) {
				return sol::make_object(L, sol::lua_nil);
			}
			if (auto* script = dynamic_cast<ScriptComponent*>(component)) {
				lua_getfield(L, LUA_REGISTRYINDEX, InstanceTableRegistryKey);
				lua_rawgeti(L, -1, static_cast<lua_Integer>(script->GetInstanceHandle()));
				sol::object instance(L, -1);
				lua_pop(L, 2);
				return instance;
			}
			if (dynamic_cast<General::Transform*>(component)) {
				return sol::make_object(L, TransformRef{ component->GetOwner()->GetID() });
			}
			return sol::make_object(L, sol::lua_nil);
		}

		General::Component* FindComponent(General::GameObject* object, const std::string& typeName) {
			for (const auto& component : object->GetComponents()) {
				if (component && typeName == component->GetTypeName()) {
					return component.get();
				}
			}
			return nullptr;
		}

		std::string ToLower(std::string text) {
			std::transform(text.begin(), text.end(), text.begin(),
				[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return text;
		}

		// "W"、"Space"、"LeftShift" などのキー名を仮想キーコードにする（大文字小文字は区別しない）
		int KeyFromName(const std::string& name) {
			const std::string key = ToLower(name);
			if (key.size() == 1) {
				const char c = key[0];
				if (c >= 'a' && c <= 'z') return 'A' + (c - 'a');
				if (c >= '0' && c <= '9') return c;
			}
			if (key.size() >= 2 && key.size() <= 3 && key[0] == 'f') {
				const int number = std::atoi(key.c_str() + 1);
				if (number >= 1 && number <= 12) return VK_F1 + (number - 1);
			}
			static const std::unordered_map<std::string, int> keys = {
				{ "space", VK_SPACE }, { "enter", VK_RETURN }, { "return", VK_RETURN },
				{ "escape", VK_ESCAPE }, { "esc", VK_ESCAPE }, { "tab", VK_TAB }, { "backspace", VK_BACK },
				{ "shift", VK_SHIFT }, { "leftshift", VK_LSHIFT }, { "rightshift", VK_RSHIFT },
				{ "ctrl", VK_CONTROL }, { "control", VK_CONTROL }, { "leftctrl", VK_LCONTROL }, { "rightctrl", VK_RCONTROL },
				{ "alt", VK_MENU }, { "leftalt", VK_LMENU }, { "rightalt", VK_RMENU },
				{ "up", VK_UP }, { "down", VK_DOWN }, { "left", VK_LEFT }, { "right", VK_RIGHT },
				{ "insert", VK_INSERT }, { "delete", VK_DELETE }, { "home", VK_HOME }, { "end", VK_END },
				{ "pageup", VK_PRIOR }, { "pagedown", VK_NEXT },
			};
			const auto it = keys.find(key);
			if (it == keys.end()) {
				throw std::runtime_error("unknown key name '" + name + "'");
			}
			return it->second;
		}

		Input::MouseButton ButtonFromIndex(int index) {
			if (index < 0 || index > 2) {
				throw std::runtime_error("mouse button must be 0 (left), 1 (right) or 2 (middle)");
			}
			return static_cast<Input::MouseButton>(index);
		}

		std::string FormatVector(const Vector3& v) {
			char buffer[96];
			std::snprintf(buffer, sizeof(buffer), "(%g, %g, %g)", v.x, v.y, v.z);
			return buffer;
		}

		void RegisterVector3(sol::state& lua) {
			lua.new_usertype<Vector3>("Vector3",
				"new", sol::factories(
					[]() { return Vector3(); },
					[](float x, float y, float z) { return Vector3(x, y, z); }),
				"x", &Vector3::x,
				"y", &Vector3::y,
				"z", &Vector3::z,
				"Length", [](const Vector3& v) { return v.Length(); },
				"Normalize", [](const Vector3& v) { return v.Normalize(); },
				"Dot", [](const Vector3& a, const Vector3& b) { return a.Dot(b); },
				"Cross", [](const Vector3& a, const Vector3& b) { return Vector3::Cross(a, b); },
				"Lerp", [](const Vector3& a, const Vector3& b, float t) { return Vector3::Lerp(a, b, t); },
				sol::meta_function::addition, [](const Vector3& a, const Vector3& b) { return a + b; },
				sol::meta_function::subtraction, [](const Vector3& a, const Vector3& b) { return a - b; },
				sol::meta_function::multiplication, sol::overload(
					[](const Vector3& v, float s) { return v * s; },
					[](float s, const Vector3& v) { return v * s; }),
				sol::meta_function::division, [](const Vector3& v, float s) { return v / s; },
				sol::meta_function::unary_minus, [](const Vector3& v) { return v * -1.0f; },
				sol::meta_function::equal_to, [](const Vector3& a, const Vector3& b) { return a == b; },
				sol::meta_function::to_string, [](const Vector3& v) { return "Vector3" + FormatVector(v); });
		}

		void RegisterGameObject(sol::state& lua) {
			lua.new_usertype<GameObjectRef>("GameObject",
				sol::no_constructor,
				"name", sol::property(
					[](const GameObjectRef& self) { return Resolve(self)->GetName(); },
					[](const GameObjectRef& self, const std::string& name) { Resolve(self)->SetName(name); }),
				"active", sol::property(
					[](const GameObjectRef& self) { return Resolve(self)->IsActive(); },
					[](const GameObjectRef& self, bool active) { Resolve(self)->SetActive(active); }),
				"id", sol::readonly_property([](const GameObjectRef& self) { return static_cast<lua_Integer>(self.id); }),
				"IsValid", [](const GameObjectRef& self) { return Objects().FindObject(self.id) != nullptr; },
				"GetComponent", [](const GameObjectRef& self, const std::string& typeName, sol::this_state state) {
					return ComponentToLua(state, FindComponent(Resolve(self), typeName));
				},
				"AddComponent", [](const GameObjectRef& self, const std::string& typeName, sol::this_state state) {
					General::GameObject* object = Resolve(self);
					auto component = Manager::ComponentFactory::GetInstance()->CreateComponent(typeName);
					if (!component) {
						throw std::runtime_error("unknown component '" + typeName + "'");
					}
					// 追加したときに Lua のスクリプトなら Awake が呼ばれる
					return ComponentToLua(state, object->AddComponent(std::move(component)));
				},
				// 破棄は次のフレームの頭（FlushRemovedObjects）で行う。その直前に OnDestroy が呼ばれる
				"Destroy", [](const GameObjectRef& self) { Objects().RequestRemoveObject(Resolve(self)->GetID()); },
				"Find", [](const std::string& name, sol::this_state state) {
					for (const auto& entry : Objects().GetObjects()) {
						if (entry.object && entry.object->GetName() == name) {
							return sol::make_object(state, GameObjectRef{ entry.object->GetID() });
						}
					}
					return sol::make_object(state, sol::lua_nil);
				},
				// Transform を付けた状態で作る（Unity と同じく、GameObject には必ず Transform がある前提にする）
				"Create", [](sol::optional<std::string> name) {
					General::GameObject* object = Objects().CreateObject();
					object->SetName(name.value_or("GameObject"));
					object->AddComponent<General::Transform>();
					return GameObjectRef{ object->GetID() };
				},
				sol::meta_function::equal_to, [](const GameObjectRef& a, const GameObjectRef& b) { return a.id == b.id; },
				sol::meta_function::to_string, [](const GameObjectRef& self) {
					General::GameObject* object = Objects().FindObject(self.id);
					return object ? "GameObject(" + object->GetName() + ")" : std::string("GameObject(destroyed)");
				});
		}

		void RegisterTransform(sol::state& lua) {
			lua.new_usertype<TransformRef>("Transform",
				sol::no_constructor,
				"position", sol::property(
					[](const TransformRef& self) { return Resolve(self)->GetPosition(); },
					[](const TransformRef& self, const Vector3& value) { Resolve(self)->SetPosition(value); }),
				"rotation", sol::property(
					[](const TransformRef& self) { return Resolve(self)->GetRotation(); },
					[](const TransformRef& self, const Vector3& value) { Resolve(self)->SetRotation(value); }),
				"scale", sol::property(
					[](const TransformRef& self) { return Resolve(self)->GetScale(); },
					[](const TransformRef& self, const Vector3& value) { Resolve(self)->SetScale(value); }),
				"forward", sol::readonly_property([](const TransformRef& self) { return Resolve(self)->GetForward(); }),
				"right", sol::readonly_property([](const TransformRef& self) { return Resolve(self)->GetRight(); }),
				"up", sol::readonly_property([](const TransformRef& self) { return Resolve(self)->GetUp(); }),
				"gameObject", sol::readonly_property([](const TransformRef& self) { return GameObjectRef{ self.objectId }; }),
				sol::meta_function::equal_to, [](const TransformRef& a, const TransformRef& b) { return a.objectId == b.objectId; },
				sol::meta_function::to_string, [](const TransformRef& self) {
					General::GameObject* object = Objects().FindObject(self.objectId);
					return object ? "Transform(" + object->GetName() + ")" : std::string("Transform(destroyed)");
				});
		}

		sol::table CreateNativeTable(sol::state& lua) {
			sol::table native = lua.create_table();

			native.set_function("isVector3", [](sol::object value) { return value.is<Vector3>(); });
			native.set_function("isGameObject", [](sol::object value) { return value.is<GameObjectRef>(); });

			native.set_function("getDeltaTime", []() { return EngineCore::Time::GetDeltaTime(); });
			native.set_function("getTime", []() { return EngineCore::Time::GetTime(); });
			native.set_function("getFrameCount", []() { return static_cast<lua_Integer>(EngineCore::Time::GetFrameCount()); });

			native.set_function("getKey", [](const std::string& key) { return Input::GetKey(KeyFromName(key)); });
			native.set_function("getKeyDown", [](const std::string& key) { return Input::GetKeyDown(KeyFromName(key)); });
			native.set_function("getKeyUp", [](const std::string& key) { return Input::GetKeyUp(KeyFromName(key)); });
			native.set_function("getMouseButton", [](int button) { return Input::GetMouseButton(ButtonFromIndex(button)); });
			native.set_function("getMouseButtonDown", [](int button) { return Input::GetMouseButtonDown(ButtonFromIndex(button)); });
			native.set_function("getMouseButtonUp", [](int button) { return Input::GetMouseButtonUp(ButtonFromIndex(button)); });
			// マウスの位置・移動量は z = 0 の Vector3 で返す（Unity の Input.mousePosition と同じ）
			native.set_function("getMousePosition", []() {
				const auto p = Input::GetMousePosition();
				return Vector3(p.x, p.y, 0.0f);
			});
			native.set_function("getMouseDelta", []() {
				const auto d = Input::GetMouseDelta();
				return Vector3(d.x, d.y, 0.0f);
			});

			native.set_function("loadScene", [](const std::string& sceneName) {
				// 編集モード中（Awake 等）からのシーン切替は意図しない遷移になるため無視する
				auto* scriptSystem = ScriptSystem::GetInstance();
				if (scriptSystem && !scriptSystem->IsRunning()) {
					Log::Write(Log::Level::Warning, "[Scene] Scene.Load('" + sceneName + "') ignored while scripts are stopped.");
					return;
				}
				const std::string resolved = ResourcePath::ResolveScenePathInScenesDir(sceneName);
				if (resolved.empty()) {
					Log::Write(Log::Level::Error, "[Scene] Invalid scene name (must be inside Scenes folder): " + sceneName);
					return;
				}
				if (auto* sceneManager = Scene::SceneManager::GetInstance()) {
					sceneManager->RequestLoadScene(resolved);
				}
			});
			native.set_function("getCurrentSceneName", []() {
				if (auto* sceneManager = Scene::SceneManager::GetInstance()) {
					return sceneManager->GetCurrentSceneName();
				}
				return std::string();
			});

			return native;
		}
	}

	sol::table RegisterBindings(sol::state& lua) {
		RegisterVector3(lua);
		RegisterGameObject(lua);
		RegisterTransform(lua);
		return CreateNativeTable(lua);
	}
}
