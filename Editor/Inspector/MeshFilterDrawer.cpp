#include "InspectorRegistry.h"

#include "ThirdParty/ImGui/Code/imgui.h"
#include "Engine/Source/Component/Polygon/MeshFilter.h"
#include "Engine/Source/Scene/SceneManager.h"
#include "Engine/Source/Utility/ResourcePath.h"
#include "Editor/Utility/FileOperations.h"
#include "Editor/Utility/FilePicker.h"

static void DrawMeshFilter(EngineCore::General::Component& component) {
	auto& meshFilter = static_cast<EngineCore::General::MeshFilter&>(component);

	if (ImGui::Button("Open Model")) {
		std::wstring initialDir;
		if (EngineCore::ResourcePath::HasProjectRoot()) {
			initialDir = Editor::FileOperations::Utf8ToWide(EngineCore::ResourcePath::ProjectAssetsDir());
		}
		const std::string path = OpenFileDialog(nullptr, 0, initialDir.empty() ? nullptr : initialDir.c_str());
		if (!path.empty()) {
			meshFilter.LoadModel(path);
			if (auto* sceneMgr = EngineCore::Scene::SceneManager::GetInstance()) {
				sceneMgr->MarkDirty();
			}
		}
	}
}
REGISTER_INSPECTOR(MeshFilter, DrawMeshFilter)
