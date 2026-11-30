#pragma once

#include "Engine/Public/EngineAPI.h"
#include "Object.h"
#include "Engine/Source/Manager/ComponentFactory.h"

namespace EngineCore::General {
	class GameObject;
}

namespace EngineCore::General {

	enum class DrawOrder {
		Camera = 0,
		Default = 1,
	};

#define REGISTER_COMPONENT(Type) \
public: \
	/* ComponentFactory の登録キーと同じ型名。エディタの Drawer もこの名前で引く */ \
	virtual const char* GetTypeName() const { return #Type; } \
private: \
	static const char* GetClassName() { return #Type; } \
	static inline bool registered = []() { \
		::EngineCore::Manager::ComponentFactory::GetInstance()->RegisterComponent( \
			GetClassName(), \
			[]() -> std::unique_ptr<Component> { return std::make_unique<Type>(); } \
		); \
		return true; \
	 }();

	class ENGINE_API Component : public Object {
		REGISTER_COMPONENT(Component)

	protected:
		GameObject* m_Owner = nullptr;
	private:
		bool m_IsStarted = false;
	public:
		virtual ~Component() = default;
		virtual void Start();
		virtual void Update();
		// 全オブジェクトの Update が終わった後に呼ぶ（Engine::Update → ObjectManager::LateUpdateObjects）
		// Start 済みのコンポーネントにだけ呼ぶ。このフレームの Update の中で追加されたものは次のフレームから
		virtual void LateUpdate() {}

		// まだなら Start を1回だけ呼ぶ。GameObject の更新ループが Update の直前に呼ぶ
		void ExecStart() {
			if (m_IsStarted) {
				return;
			}
			// Start の中で再び呼ばれても2回目にならないよう、先に済みにする
			m_IsStarted = true;
			Start();
		}
		bool IsStarted() const { return m_IsStarted; }

		// エディタの Drawer（InspectorRegistry）を引く名前。既定は GetTypeName()
		// Lua のスクリプトはクラス名ごとに Drawer を登録できないので、ScriptComponent が "ScriptComponent" を返して共通の Drawer を使う
		virtual const char* GetInspectorTypeName() const { return GetTypeName(); }

		// GameObject::AddComponent が、owner を設定して配列に入れた直後に呼ぶ（Lua の Awake 用）
		virtual void OnAttach() {}
		// GameObject が破棄される直前（ObjectManager::RemoveObject）に呼ぶ。この時点ではまだ GameObject は有効（Lua の OnDestroy 用）
		virtual void OnBeforeDestroy() {}

		virtual void Draw() {}
		virtual DrawOrder GetDrawOrder() const { return DrawOrder::Default; }

		void SetOwner(GameObject* owner) { m_Owner = owner; }
		GameObject* GetOwner() const { return m_Owner; }

	};

}
