#include "InspectorRegistry.h"

#include "ThirdParty/ImGui/Code/imgui.h"
#include "Engine/Source/Component/PostProcessComponent.h"
#include "Engine/Source/Render/RenderManager.h"
#include "Engine/Source/Scene/SceneManager.h"
#include "Engine/Source/Utility/ResourcePath.h"
#include "Editor/Utility/EditorDragDrop.h"
#include "Editor/Utility/FileOperations.h"
#include "Editor/Utility/FilePicker.h"
#include "MaterialPropertyInspector.h"

#include <cstring>
#include <filesystem>
#include <string>

namespace {
	// 「Add New Pass」欄の入力途中の文字列。UI の状態なのでコンポーネントではなく Drawer が持つ
	// （Inspector に同時に表示されるのは選択中の1オブジェクトだけなので、1組を共有する）
	char s_NewName[256] = "";
	char s_NewShaderPath[256] = "";
}

static void DrawPostProcessComponent(EngineCore::General::Component& component) {
	auto& postProcess = static_cast<EngineCore::General::PostProcessComponent&>(component);
	auto& passes = postProcess.GetPasses();
	auto* renderManager = EngineCore::Render::RenderManager::GetInstance();

	ImGui::Text("Active Post-Process Passes:");
	ImGui::Separator();

	int removeIndex = -1;
	for (size_t i = 0; i < passes.size(); ++i) {
		ImGui::PushID((int)i);
		ImGui::Text("%d: %s -> %s", (int)(i + 1), passes[i].name.c_str(), passes[i].shaderPath.c_str());
		ImGui::SameLine();
		if (ImGui::Button("Remove")) {
			removeIndex = (int)i;
		}

		// パス独自のマテリアルプロパティ（HLSLのcbufferから動的生成）を編集
		if (renderManager) {
			// メタデータはファイル名で登録されるので、表示名ではなくマテリアルのシェーダー名で引く
			const EngineCore::Render::ShaderMetadata* meta = renderManager->GetShaderMetadata(passes[i].material.GetShaderName());
			if (meta && !meta->properties.empty()) {
				ImGui::Indent();
				if (GUIHelper::DrawMaterialProperties(passes[i].material, meta)) {
					// 値が変わったらバッファをRenderManagerへ反映
					postProcess.ApplyPassesToRenderManager();
					if (auto* sceneMgr = EngineCore::Scene::SceneManager::GetInstance()) {
						sceneMgr->MarkDirty();
					}
				}
				ImGui::Unindent();
			}
		}
		ImGui::Separator();
		ImGui::PopID();
	}

	if (removeIndex != -1) {
		postProcess.RemovePass((size_t)removeIndex);
		if (auto* sceneMgr = EngineCore::Scene::SceneManager::GetInstance()) {
			sceneMgr->MarkDirty();
		}
	}

	auto applySelectedShader = [](const std::string& selectedPath) {
		const std::string relStr = EngineCore::ResourcePath::ToRelativeShaderPath(selectedPath);
		const std::string stemName = Editor::FileOperations::PathToUtf8(
			Editor::FileOperations::PathFromUtf8(selectedPath).stem());

		strncpy_s(s_NewShaderPath, sizeof(s_NewShaderPath), relStr.c_str(), _TRUNCATE);
		strncpy_s(s_NewName, sizeof(s_NewName), stemName.c_str(), _TRUNCATE);
	};

	ImGui::Separator();
	ImGui::Text("Add New Pass:");
	ImGui::InputText("Pass Name", s_NewName, sizeof(s_NewName));
	ImGui::InputText("Shader Path", s_NewShaderPath, sizeof(s_NewShaderPath));
	{
		std::string droppedShaderPath;
		if (Editor::DragDrop::AcceptAssetDrop(
				Editor::DragDrop::AssetKind::Shader,
				droppedShaderPath,
				{ Editor::DragDrop::AssetKind::LuaScript })) {
			applySelectedShader(droppedShaderPath);
		}
	}
	ImGui::SameLine();
	if (ImGui::Button("Browse...")) {
		COMDLG_FILTERSPEC shaderFilter = { L"HLSL Shader Files (*.hlsl)", L"*.hlsl" };
		std::wstring initialDir;
		if (EngineCore::ResourcePath::HasProjectRoot()) {
			initialDir = Editor::FileOperations::Utf8ToWide(EngineCore::ResourcePath::ProjectShadersDir());
		}
		std::string selectedPath = OpenFileDialog(&shaderFilter, 1, initialDir.empty() ? nullptr : initialDir.c_str());
		if (!selectedPath.empty()) {
			applySelectedShader(selectedPath);
		}
	}

	if (ImGui::Button("Add and Register")) {
		if (strlen(s_NewName) > 0 && strlen(s_NewShaderPath) > 0) {
			std::string resolvedShaderPath = s_NewShaderPath;
			std::error_code ec;
			if (!std::filesystem::exists(Editor::FileOperations::PathFromUtf8(resolvedShaderPath), ec)) {
				resolvedShaderPath = EngineCore::ResourcePath::Shader(s_NewShaderPath);
			}
			if (postProcess.AddPass(s_NewName, resolvedShaderPath)) {
				// クリア
				s_NewName[0] = '\0';
				s_NewShaderPath[0] = '\0';
				if (auto* sceneMgr = EngineCore::Scene::SceneManager::GetInstance()) {
					sceneMgr->MarkDirty();
				}
			}
		}
	}
}
REGISTER_INSPECTOR(PostProcessComponent, DrawPostProcessComponent)
