#include "InspectorWindowController.h"

#include "Manager/ObjectManager.h"
#include "Manager/ComponentFactory.h"
#include "Engine/Source/Asset/MaterialAsset.h"
#include "Engine/Source/Scene/SceneManager.h"
using namespace EngineCore::Manager;

#include "Engine/Source/GameObject/GameObject.h"
#include "Engine/Source/Component/Component.h"
using namespace EngineCore::General;

#include "ObjectNameEditor.h"
#include "Editor/EditorApp.h"
#include "Editor/Inspector/InspectorRegistry.h"
#include "Editor/Inspector/MaterialAssetInspector.h"
#include "Editor/Utility/EditorAssetActions.h"
#include "Editor/Utility/EditorDragDrop.h"
#include "Editor/Utility/FileOperations.h"

#include <string>

void GUIController::Window::InspectorWindowController::ClearCachedMaterial() {
	m_LoadedAssetPath.clear();
	m_LoadedMaterial.reset();
	m_AssetLoadFailed = false;
}

void GUIController::Window::InspectorWindowController::Draw() {
	auto selectedObject = ObjectManager::GetInstance()->GetSelectedObject();
	auto* editorApp = Editor::EditorApp::GetInstance();

	// No GameObject selected: check for selected Material asset
	if (!selectedObject) {
		const std::string selectedAssetPath = editorApp ? editorApp->GetSelectedAssetPath() : std::string{};
		if (!selectedAssetPath.empty() &&
			Editor::DragDrop::ClassifyAssetPath(
				Editor::FileOperations::PathFromUtf8(selectedAssetPath),
				false) == Editor::DragDrop::AssetKind::Material) {
			if (selectedAssetPath != m_LoadedAssetPath) {
				m_LoadedAssetPath = selectedAssetPath;
				m_LoadedMaterial = EngineCore::Asset::LoadMaterial(selectedAssetPath);
				m_AssetLoadFailed = (m_LoadedMaterial == nullptr);
			}

			if (m_AssetLoadFailed || !m_LoadedMaterial) {
				ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "Failed to load material asset.");
				ImGui::TextDisabled("%s", selectedAssetPath.c_str());
				if (ImGui::Button("Retry")) {
					m_LoadedMaterial = EngineCore::Asset::LoadMaterial(selectedAssetPath);
					m_AssetLoadFailed = (m_LoadedMaterial == nullptr);
				}
				return;
			}

			EditorUI::DrawMaterialAssetInspector(
				m_LoadedMaterial,
				EngineCore::Render::RenderPassType::DeferredOpaque,
				EngineCore::Render::CullMode::Back,
				"ProjectMaterialInspector");
			return;
		}

		if (!m_LoadedAssetPath.empty() || m_LoadedMaterial || m_AssetLoadFailed) {
			ClearCachedMaterial();
		}
		ImGui::Text("No object selected.");
		return;
	}

	// GameObject is selected: clear Project asset selection and cached material reference
	if (editorApp && !editorApp->GetSelectedAssetPath().empty()) {
		editorApp->ClearSelectedAssetPath();
	}
	if (!m_LoadedAssetPath.empty() || m_LoadedMaterial || m_AssetLoadFailed) {
		ClearCachedMaterial();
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
