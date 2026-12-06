#include "InspectorWindowController.h"

#include "Manager/ObjectManager.h"
#include "Manager/ComponentFactory.h"
#include "Engine/Source/Scene/SceneManager.h"
using namespace EngineCore::Manager;

#include "Engine/Source/GameObject/GameObject.h"
#include "Engine/Source/Component/Component.h"
using namespace EngineCore::General;

#include "ObjectNameEditor.h"
#include "Editor/Inspector/InspectorRegistry.h"
#include "Editor/Utility/EditorAssetActions.h"
#include "Editor/Utility/EditorDragDrop.h"

#include <string>

void GUIController::Window::InspectorWindowController::Draw() {
	auto selectedObject = ObjectManager::GetInstance()->GetSelectedObject();

	// No object selected
	if (!selectedObject) {
		ImGui::Text("No object selected.");
		return;
	}

	// Active Checkbox
	bool isActive = selectedObject->IsActive();
	if (ImGui::Checkbox("###Active", &isActive)) {
		selectedObject->SetActive(isActive);
		if (auto* sm = EngineCore::Scene::SceneManager::GetInstance()) {
			sm->MarkDirty();
		}
	}

	// GameObject Name
	ImGui::TextUnformatted("Name:");
	ImGui::SameLine();
	GUIController::Gui::ObjectNameEditor::Draw(*selectedObject);
	ImGui::Separator();

	for (const auto& component : selectedObject->GetComponents()) {
		if (component) {
			EditorUI::InspectorRegistry::Get().Draw(*component);
		}
	}

	// Add Component Button
	const char* label = "Add Component";

	float windowWidth = ImGui::GetContentRegionAvail().x;
	float textWidth = ImGui::CalcTextSize(label).x;

	ImGui::SetCursorPosX((windowWidth - textWidth) * 0.5f);
	if (ImGui::Button(label)) {
		ImGui::OpenPopup("AddComponentPopup");
	}

	// Add Component Popup
	if (ImGui::BeginPopup("AddComponentPopup")) {
		auto componentNames = ComponentFactory::GetInstance()->GetRegisteredComponentNames();

		for (const auto& componentName : componentNames) {
			if (ImGui::MenuItem(componentName.c_str())) {
				selectedObject->AddComponent(ComponentFactory::GetInstance()->CreateComponent(componentName));
				if (auto* sm = EngineCore::Scene::SceneManager::GetInstance()) {
					sm->MarkDirty();
				}
			}
		}

		ImGui::EndPopup();
	}

	// Whole-window drop target for attaching Lua scripts
	std::string droppedPath;
	Editor::DragDrop::AssetKind matchedKind = Editor::DragDrop::AssetKind::Unknown;
	if (Editor::DragDrop::AcceptWindowAssetDropAny(
			{ Editor::DragDrop::AssetKind::LuaScript },
			droppedPath,
			matchedKind)) {
		Editor::AssetActions::AttachLuaScriptToObject(*selectedObject, droppedPath);
	}
}
