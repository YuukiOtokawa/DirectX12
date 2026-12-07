#include "HierarchyWindowController.h"
#include "ObjectNameEditor.h"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>

#include "Engine/Source/Manager/ObjectManager.h"
#include "Engine/Source/Scene/SceneManager.h"
#include "Editor/EditorApp.h"
#include "Editor/Utility/EditorAssetActions.h"
#include "Editor/Utility/EditorDragDrop.h"
using namespace EngineCore::Manager;

#include "Engine/Source/GameObject/GameObject.h"
using namespace EngineCore::General;

void GUIController::Window::HierarchyWindowController::Draw() {

	if (ImGui::Button("Create Object")) {
		ObjectManager::GetInstance()->CreateObject();
		if (auto* sm = EngineCore::Scene::SceneManager::GetInstance()) {
			sm->MarkDirty();
		}
	}

	auto& objects = ObjectManager::GetInstance()->GetObjects();

	std::optional<uint64_t> editorCameraID;
	if (auto editorApp = Editor::EditorApp::GetInstance()) {
		editorCameraID = editorApp->GetEditorCameraID();
	}

	struct PendingRowDrop {
		std::uint64_t objectId = 0;
		std::string assetPath;
		Editor::DragDrop::AssetKind kind = Editor::DragDrop::AssetKind::Unknown;
	};
	std::optional<PendingRowDrop> pendingRowDrop;

	for (auto& object : objects) {
		auto raw = object.object.get();
		if (!raw) {
			continue;
		}
		const auto objectKey = std::to_string(raw->GetID());
		ImGui::PushID(objectKey.c_str());
		auto isActive = raw->IsActive();
		if (ImGui::Checkbox("##Active", &isActive)) {
			raw->SetActive(isActive);
			if (auto* sm = EngineCore::Scene::SceneManager::GetInstance()) {
				sm->MarkDirty();
			}
		}
		ImGui::SameLine();
		const bool isSelected = raw == ObjectManager::GetInstance()->GetSelectedObject();
		if (Gui::ObjectNameEditor::Draw(*raw, isSelected, isSelected)) {
			ObjectManager::GetInstance()->SelectObject(raw);
		}
		if (!Gui::ObjectNameEditor::IsEditing(raw->GetID())) {
			Editor::DragDrop::BeginGameObjectDragSource(raw->GetID(), raw->GetName());

			std::string droppedPath;
			Editor::DragDrop::AssetKind matchedKind = Editor::DragDrop::AssetKind::Unknown;
			if (Editor::DragDrop::AcceptAssetDropAny(
				{
					Editor::DragDrop::AssetKind::LuaScript,
					Editor::DragDrop::AssetKind::Model,
					Editor::DragDrop::AssetKind::Material,
					Editor::DragDrop::AssetKind::Texture,
					Editor::DragDrop::AssetKind::Shader,
				},
				droppedPath,
				matchedKind,
				{ Editor::DragDrop::AssetKind::Scene })) {
				pendingRowDrop = PendingRowDrop{ raw->GetID(), std::move(droppedPath), matchedKind };
			}
		}
		if (ImGui::BeginPopupContextItem("ObjectContextMenu")) {
			// EditorCameraを消すとシーンビューを復帰できないため削除不可にする
			const bool canDelete = !editorCameraID || raw->GetID() != *editorCameraID;
			if (ImGui::MenuItem("Delete", nullptr, false, canDelete)) {
				ObjectManager::GetInstance()->RequestRemoveObject(raw->GetID());
				if (auto* sm = EngineCore::Scene::SceneManager::GetInstance()) {
					sm->MarkDirty();
				}
			}
			ImGui::EndPopup();
		}
		ImGui::PopID();
	}

	if (pendingRowDrop) {
		if (auto* targetObject = ObjectManager::GetInstance()->FindObject(pendingRowDrop->objectId)) {
			switch (pendingRowDrop->kind) {
			case Editor::DragDrop::AssetKind::LuaScript:
				Editor::AssetActions::AttachLuaScriptToObject(*targetObject, pendingRowDrop->assetPath);
				break;
			case Editor::DragDrop::AssetKind::Model:
				Editor::AssetActions::ApplyModelToObject(*targetObject, pendingRowDrop->assetPath);
				break;
			case Editor::DragDrop::AssetKind::Material:
				Editor::AssetActions::ApplyMaterialToObject(*targetObject, pendingRowDrop->assetPath);
				break;
			case Editor::DragDrop::AssetKind::Texture:
				Editor::AssetActions::ApplyTextureToObject(*targetObject, pendingRowDrop->assetPath);
				break;
			case Editor::DragDrop::AssetKind::Shader:
				Editor::AssetActions::ApplyShaderToObject(*targetObject, pendingRowDrop->assetPath);
				break;
			default:
				break;
			}
		}
	}

	// 項目の上では開かず、何もないところの右クリックだけで開く
	if (ImGui::BeginPopupContextWindow("HierarchyContextMenu", ImGuiPopupFlags_NoOpenOverItems)) {
		if (ImGui::MenuItem("New GameObject")) {
			ObjectManager::GetInstance()->CreateObject();
			if (auto* sm = EngineCore::Scene::SceneManager::GetInstance()) {
				sm->MarkDirty();
			}
		}
		ImGui::EndPopup();
	}

	if (!pendingRowDrop) {
		std::string droppedPath;
		Editor::DragDrop::AssetKind matchedKind = Editor::DragDrop::AssetKind::Unknown;
		if (Editor::DragDrop::AcceptWindowAssetDropAny(
			{ Editor::DragDrop::AssetKind::Model, Editor::DragDrop::AssetKind::Scene },
			droppedPath,
			matchedKind)) {
			if (matchedKind == Editor::DragDrop::AssetKind::Model) {
				Editor::AssetActions::SpawnModelGameObject(droppedPath, Vector3{ 0.0f, 0.0f, 0.0f });
			} else if (matchedKind == Editor::DragDrop::AssetKind::Scene) {
				if (auto* editorApp = Editor::EditorApp::GetInstance()) {
					editorApp->RequestOpenScene(droppedPath);
				}
			}
		}
	}
}
