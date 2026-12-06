#include "InspectorRegistry.h"

#include "ThirdParty/ImGui/Code/imgui.h"
#include "Engine/Source/Component/Transform/Transform.h"
#include "Engine/Source/Scene/SceneManager.h"

static void DrawTransform(EngineCore::General::Component& component) {
	auto& transform = static_cast<EngineCore::General::Transform&>(component);

	bool changed = false;
	changed |= ImGui::DragFloat3("Position", &transform.Position.x, 0.1f);
	changed |= ImGui::DragFloat3("Rotation", &transform.Rotation.x, 0.1f);
	changed |= ImGui::DragFloat3("Scale", &transform.Scale.x, 0.1f);
	if (changed) {
		if (auto* sceneMgr = EngineCore::Scene::SceneManager::GetInstance()) {
			sceneMgr->MarkDirty();
		}
	}
}
REGISTER_INSPECTOR(Transform, DrawTransform)
