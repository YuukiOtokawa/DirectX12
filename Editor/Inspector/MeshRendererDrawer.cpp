#include "InspectorRegistry.h"

#include "ThirdParty/ImGui/Code/imgui.h"
#include "Engine/Source/Component/Polygon/MeshRenderer.h"
#include "Engine/Source/Scene/SceneManager.h"
#include "Engine/Source/Utility/ResourcePath.h"
#include "Editor/Inspector/AssetDropField.h"
#include "Editor/Inspector/MaterialAssetInspector.h"
#include "Editor/Utility/EditorDragDrop.h"
#include "Editor/Utility/FileOperations.h"
#include "Editor/Utility/FilePicker.h"

#include <filesystem>
#include <string>

static void DrawMeshRenderer(EngineCore::General::Component& component) {
	auto& meshRenderer = static_cast<EngineCore::General::MeshRenderer&>(component);

	auto* sceneMgr = EngineCore::Scene::SceneManager::GetInstance();
	auto markSceneDirty = [sceneMgr]() {
		if (sceneMgr) {
			sceneMgr->MarkDirty();
		}
	};

	bool castShadows = meshRenderer.GetCastShadows();
	if (ImGui::Checkbox("Cast Shadows", &castShadows)) {
		meshRenderer.SetCastShadows(castShadows);
		markSceneDirty();
	}

	// --- Render Pass Picker ---
	ImGui::Text("Render Pass");
	ImGui::SameLine();
	int currentPassType = static_cast<int>(meshRenderer.GetRenderPassType());
	const char* passTypeNames[] = { "Deferred Opaque", "Forward Opaque", "Forward Transparent" };
	if (ImGui::Combo("##RenderPass", &currentPassType, passTypeNames, _countof(passTypeNames))) {
		meshRenderer.SetRenderPassType(static_cast<EngineCore::Render::RenderPassType>(currentPassType));
		markSceneDirty();
	}

	// --- Cull Mode Picker ---
	ImGui::Text("Cull Mode");
	ImGui::SameLine();
	int currentCullMode = static_cast<int>(meshRenderer.GetCullMode());
	const char* cullModeNames[] = { "None", "Front", "Back" };
	if (ImGui::Combo("##CullMode", &currentCullMode, cullModeNames, _countof(cullModeNames))) {
		meshRenderer.SetCullMode(static_cast<EngineCore::Render::CullMode>(currentCullMode));
		markSceneDirty();
	}

	// --- Material Asset Picker ---
	ImGui::Text("Material");
	const auto assignedMaterial = meshRenderer.GetMaterial();
	const std::string currentMaterialPath = assignedMaterial ? assignedMaterial->GetAssetPath() : std::string{};
	std::string droppedMaterialPath;
	bool selectMaterialClicked = false;
	bool clearMaterialClicked = false;
	const bool materialDropped = EditorUI::DrawAssetSlot(
		"MeshRendererMaterial",
		currentMaterialPath,
		"(None)",
		Editor::DragDrop::AssetKind::Material,
		droppedMaterialPath,
		"Select Material",
		&selectMaterialClicked,
		&clearMaterialClicked,
		{ Editor::DragDrop::AssetKind::LuaScript });

	std::string materialToApply;
	if (materialDropped) {
		materialToApply = droppedMaterialPath;
	} else if (selectMaterialClicked) {
		COMDLG_FILTERSPEC matFilter[] = {
			{ L"Material Files (*.mat.yaml)", L"*.mat.yaml" },
			{ L"All Files", L"*.*" }
		};
		std::wstring initialDir;
		if (EngineCore::ResourcePath::HasProjectRoot()) {
			const std::filesystem::path assetsDir =
				Editor::FileOperations::PathFromUtf8(EngineCore::ResourcePath::ProjectAssetsDir());
			const std::filesystem::path materialsDir = assetsDir / "Materials";
			std::error_code ec;
			if (std::filesystem::is_directory(materialsDir, ec) && !ec) {
				initialDir = materialsDir.wstring();
			} else {
				initialDir = assetsDir.wstring();
			}
		}
		materialToApply = OpenFileDialog(
			matFilter,
			_countof(matFilter),
			initialDir.empty() ? nullptr : initialDir.c_str());
	}

	if (!materialToApply.empty()) {
		if (meshRenderer.SetMaterialPath(materialToApply)) {
			markSceneDirty();
		}
	} else if (clearMaterialClicked) {
		meshRenderer.SetMaterial(nullptr);
		markSceneDirty();
	}

	ImGui::Separator();

	// --- Embedded Material Asset Editor (edits mark Material dirty, not Scene) ---
	const auto effectiveMaterial = meshRenderer.GetEffectiveMaterial();
	if (effectiveMaterial) {
		std::string headerLabel;
		if (effectiveMaterial->IsReadOnly()) {
			headerLabel = "Material (Default)###MeshRendererMaterialEditor";
		} else {
			std::string matName = Editor::FileOperations::PathToUtf8(
				Editor::FileOperations::PathFromUtf8(effectiveMaterial->GetAssetPath()).filename());
			if (matName.empty()) {
				matName = "Material";
			}
			headerLabel = "Material (" + matName + (effectiveMaterial->IsDirty() ? "*" : "") +
				")###MeshRendererMaterialEditor";
		}

		if (ImGui::CollapsingHeader(headerLabel.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
			ImGui::Indent();
			EditorUI::DrawMaterialAssetInspector(
				effectiveMaterial,
				meshRenderer.GetRenderPassType(),
				meshRenderer.GetCullMode(),
				"MeshRendererMaterialInspector");
			ImGui::Unindent();
		}
	}
}
REGISTER_INSPECTOR(MeshRenderer, DrawMeshRenderer)
