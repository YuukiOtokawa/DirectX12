#pragma once
#include "Object.h"
#include "Engine/Public/EngineAPI.h"

#include <string>
#include <vector>
#include <memory>

namespace EngineCore::General {
	class Component;
}

namespace EngineCore::General {
    class ENGINE_API GameObject :
        public Object {

		bool m_IsStarted = false;

		bool m_IsActive = true;
		// true の場合、シーン保存の対象外かつシーン切替時に破棄されない（EditorCamera 等）
		bool m_IsPersistent = false;
        std::string m_Name = "object";
    
		std::vector<std::unique_ptr<Component>> m_Components;
	public:

        GameObject();
		~GameObject();
		GameObject(const GameObject&) = delete;
		GameObject& operator=(const GameObject&) = delete;

		const std::vector<std::unique_ptr<Component>>& GetComponents() const;
		void ExecUpdate() {
			if (!m_IsStarted) {
				// コンポーネントの Start は各コンポーネントが初めて Update される直前に呼ぶ（GameObject::Update）
				m_IsStarted = true;
			}
			if (m_IsActive) {
				Update();
			}
		}
		virtual void Update();
		// active のときだけ、Start 済みのコンポーネントの LateUpdate を呼ぶ
		void ExecLateUpdate() {
			if (m_IsActive) {
				LateUpdate();
			}
		}
		virtual void LateUpdate();
        void Draw();

		bool IsActive() const { return m_IsActive; }
		void SetActive(bool active) { m_IsActive = active; }
		bool IsPersistent() const { return m_IsPersistent; }
		void SetPersistent(bool persistent) { m_IsPersistent = persistent; }
		std::string GetName() const { return m_Name; }
		void SetName(const std::string& name);	

		template<typename T>
		T* AddComponent();

		// 生成済みのコンポーネントを追加する（エディタの Add Component など、型名から生成した場合）
		Component* AddComponent(std::unique_ptr<Component> component);

		template<typename T>
		T* GetComponent();
    };

}

// ==========================================
// Template Inline Implementations
// ==========================================

template<typename T>
inline T* EngineCore::General::GameObject::AddComponent() {
	std::unique_ptr<T> component = std::make_unique<T>();
	T* raw = component.get();
	component->SetOwner(this);
	m_Components.push_back(std::move(component));
	// OnAttach の中でさらに AddComponent されると配列が伸びるので、先に取ったポインタを使う
	raw->OnAttach();
    return raw;
}

template<typename T>
inline T* EngineCore::General::GameObject::GetComponent() {
	for (const auto& component : m_Components) {
		if (auto casted = dynamic_cast<T*>(component.get())) {
			return casted;
		}
	}
	return nullptr;
}
