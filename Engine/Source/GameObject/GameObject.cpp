#include "GameObject.h"

#include "Engine/Source/Manager/ObjectManager.h"
using namespace EngineCore::Manager;

#include "Engine/Source/Component/Component.h"

EngineCore::General::GameObject::GameObject() {}

EngineCore::General::GameObject::~GameObject() = default;

void EngineCore::General::GameObject::Update() {
    // Update の中で AddComponent されると配列が伸びるので、添字で回す
    // 途中で追加されたコンポーネントは、次のフレームから Start / Update する
    const size_t count = m_Components.size();
    for (size_t i = 0; i < count; ++i) {
        Component* component = m_Components[i].get();
        if (!component) {
            continue;
        }
        component->ExecStart();
        component->Update();
    }
}

void EngineCore::General::GameObject::LateUpdate() {
    // Update と同じく添字で回す。まだ Start していない（このフレームの Update の中で追加された）コンポーネントは飛ばす
    const size_t count = m_Components.size();
    for (size_t i = 0; i < count; ++i) {
        Component* component = m_Components[i].get();
        if (!component || !component->IsStarted()) {
            continue;
        }
        component->LateUpdate();
    }
}

void EngineCore::General::GameObject::Draw() {
	// グローバル描画順ソート（RenderSystem）に移行したため、ここでは何もしません
}

EngineCore::General::Component* EngineCore::General::GameObject::AddComponent(std::unique_ptr<Component> component) {
	if (!component) {
		return nullptr;
	}
	Component* raw = component.get();
	component->SetOwner(this);
	m_Components.push_back(std::move(component));
	// OnAttach の中でさらに AddComponent されると配列が伸びるので、先に取ったポインタを使う
	raw->OnAttach();
	return raw;
}

void EngineCore::General::GameObject::SetName(const std::string& name) {
	std::string n = name;
	if (n.empty()) {
		n = "object";
	}

	if (ObjectManager::GetInstance()->CheckObjectExists(n, this)) {
		int i = 1;
		while (ObjectManager::GetInstance()->CheckObjectExists(n + std::to_string(i), this)) {
			i++;
		}
		n += std::to_string(i);
	}
	m_Name = n;
}

const std::vector<std::unique_ptr<EngineCore::General::Component>>& EngineCore::General::GameObject::GetComponents() const {
	return m_Components;
}


