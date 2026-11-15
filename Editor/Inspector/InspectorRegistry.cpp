#include "InspectorRegistry.h"

#include "ThirdParty/ImGui/Code/imgui.h"
#include "Engine/Source/Component/Component.h"

namespace EditorUI {

	InspectorRegistry& InspectorRegistry::Get() {
		static InspectorRegistry instance;
		return instance;
	}

	void InspectorRegistry::Register(const std::string& typeName, ComponentDrawer drawer) {
		m_Drawers[typeName] = std::move(drawer);
	}

	void InspectorRegistry::Draw(EngineCore::General::Component& component) {
		// 見出しは型名（Lua のスクリプトならクラス名）、Drawer は GetInspectorTypeName で引く（スクリプトは共通の Drawer）
		ImGui::Text("%s", component.GetTypeName());

		if (!DrawAs(component.GetInspectorTypeName(), component)) {
			ImGui::TextDisabled("No custom inspector");
		}
	}

	bool InspectorRegistry::DrawAs(const std::string& typeName, EngineCore::General::Component& component) {
		auto it = m_Drawers.find(typeName);
		if (it == m_Drawers.end()) {
			return false;
		}
		it->second(component);
		return true;
	}
}
