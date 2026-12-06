#include "InspectorRegistry.h"

#include "ThirdParty/ImGui/Code/imgui.h"
#include "Engine/Source/Component/Polygon/MeshFilter.h"
#include "Engine/Source/Scene/SceneManager.h"
#include "Engine/Source/Utility/ResourcePath.h"
#include "Editor/Inspector/AssetDropField.h"
#include "Editor/Utility/EditorAssetActions.h"
#include "Editor/Utility/EditorDragDrop.h"
#include "Editor/Utility/FileOperations.h"
#include "Editor/Utility/FilePicker.h"

#include <string>

static void DrawMeshFilter(EngineCore::General::Component& component) {
	auto& meshFilter = static_cast<EngineCore::General::MeshFilter&>(component);

	const auto* vertexData = meshFilter.GetVertexData();
	const std::string currentPath = vertexData ? vertexData->GetFilePath() : std::string{};

	ImGui::Text("Model");
	std::string droppedPath;
	bool browseClicked = false;
	const bool dropped = EditorUI::DrawAssetSlot(
		"MeshFilterModel",
		currentPath,
		"(None)",
		Editor::DragDrop::AssetKind::Model,
		droppedPath,
		"Open Model",
		&browseClicked,
		nullptr,
		{ Editor::DragDrop::AssetKind::LuaScript });

	std::string selectedPath;
	if (dropped) {
		selectedPath = droppedPath;
	} else if (browseClicked) {
		std::wstring initialDir;
		if (EngineCore::ResourcePath::HasProjectRoot()) {
			initialDir = Editor::FileOperations::Utf8ToWide(EngineCore::ResourcePath::ProjectAssetsDir());
		}
		selectedPath = OpenFileDialog(nullptr, 0, initialDir.empty() ? nullptr : initialDir.c_str());
	}

	if (!selectedPath.empty() && Editor::AssetActions::LoadModelIntoMeshFilter(meshFilter, selectedPath)) {
		if (auto* sceneMgr = EngineCore::Scene::SceneManager::GetInstance()) {
			sceneMgr->MarkDirty();
		}
	}
}
REGISTER_INSPECTOR(MeshFilter, DrawMeshFilter)
