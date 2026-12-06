#include "InspectorRegistry.h"

#include "ThirdParty/ImGui/Code/imgui.h"
#include "Engine/Source/Component/Polygon/MeshRenderer.h"
#include "Engine/Source/Render/RenderManager.h"
#include "Engine/Source/Scene/SceneManager.h"
#include "Engine/Source/Utility/ResourcePath.h"
#include "Editor/Utility/FileOperations.h"
#include "Editor/Utility/FilePicker.h"
#include "MaterialPropertyInspector.h"

#include <vector>

// 設定中のシェーダーをコンパイルし直す。失敗したときはログに出て、前の PSO と値のまま描き続ける
static void RecompileShader(EngineCore::Render::Material& material, EngineCore::Render::RenderManager& renderManager) {
	const std::string& shaderFile = material.GetShaderFilePath();
	if (!renderManager.ReloadPipeline(shaderFile, material.GetRenderPassType(), material.GetCullMode())) {
		return;
	}
	// 新しいメタデータで構成し直す。名前と型が同じ値は SetShader が引き継ぐ（cbuffer の並びが変わっていてもよい）
	material.SetShaderFile(shaderFile);
}

static void DrawMeshRenderer(EngineCore::General::Component& component) {
	auto& meshRenderer = static_cast<EngineCore::General::MeshRenderer&>(component);
	auto& material = meshRenderer.GetMaterial();
	auto renderManager = EngineCore::Render::RenderManager::GetInstance();

	auto* sceneMgr = EngineCore::Scene::SceneManager::GetInstance();
	auto markDirty = [sceneMgr]() {
		if (sceneMgr) {
			sceneMgr->MarkDirty();
		}
	};

	bool castShadows = meshRenderer.GetCastShadows();
	if (ImGui::Checkbox("Cast Shadows", &castShadows)) {
		meshRenderer.SetCastShadows(castShadows);
		markDirty();
	}

	// --- Render Pass Picker ---
	ImGui::Text("Render Pass");
	ImGui::SameLine();
	int currentPassType = static_cast<int>(material.GetRenderPassType());
	const char* passTypeNames[] = { "Deferred Opaque", "Forward Opaque", "Forward Transparent" };
	if (ImGui::Combo("##RenderPass", &currentPassType, passTypeNames, _countof(passTypeNames))) {
		// PSOは描画時にシェーダー×パス種別で引き直されるので、ここでは種別を変えるだけ
		material.SetRenderPassType(static_cast<EngineCore::Render::RenderPassType>(currentPassType));
		markDirty();
	}

	// --- Cull Mode Picker ---
	ImGui::Text("Cull Mode");
	ImGui::SameLine();
	int currentCullMode = static_cast<int>(material.GetCullMode());
	const char* cullModeNames[] = { "None", "Front", "Back" }; // CullMode の並び順と一致させる
	if (ImGui::Combo("##CullMode", &currentCullMode, cullModeNames, _countof(cullModeNames))) {
		// PSOは描画時にシェーダー×パス種別×CullModeで引き直されるので、ここでは値を変えるだけ
		material.SetCullMode(static_cast<EngineCore::Render::CullMode>(currentCullMode));
		markDirty();
	}

	// --- Shader Picker ---
	ImGui::Text("Shader (HLSL)");
	ImGui::SameLine();
	if (ImGui::Button("Select Shader")) {
		COMDLG_FILTERSPEC shaderFilter[] = { { L"HLSL Files (*.hlsl)", L"*.hlsl" }, { L"All Files", L"*.*" } };
		std::wstring initialDir;
		if (EngineCore::ResourcePath::HasProjectRoot()) {
			initialDir = Editor::FileOperations::Utf8ToWide(EngineCore::ResourcePath::ProjectShadersDir());
		}
		std::string path = OpenFileDialog(shaderFilter, _countof(shaderFilter), initialDir.empty() ? nullptr : initialDir.c_str());
		// 同じファイルを選び直したときも再コンパイルされる（ホットリロード）
		if (!path.empty() && renderManager &&
			renderManager->ReloadPipeline(path, material.GetRenderPassType(), material.GetCullMode())) {
			material.SetShaderFile(path);
			markDirty();
		}
	}
	ImGui::SameLine();
	ImGui::BeginDisabled(renderManager == nullptr);
	if (ImGui::Button("Recompile") && renderManager) {
		RecompileShader(material, *renderManager);
	}
	ImGui::EndDisabled();

	// --- Texture Picker ---
	ImGui::Text("Base Color Texture");
	if (material.GetTextureBaseColor() && renderManager) {
		auto handle = renderManager->GetShaderResourceViewHandle(material.GetTextureBaseColor()->SRVIndex);
		ImGui::Image((void*)handle.ptr, ImVec2(64.0f, 64.0f));
		ImGui::SameLine();
	}
	if (ImGui::Button("Select Texture")) {
		COMDLG_FILTERSPEC texFilter[] = { { L"Texture Files", L"*.dds;*.png;*.jpg;*.jpeg;*.bmp;*.tga" } };
		std::wstring initialDir;
		if (EngineCore::ResourcePath::HasProjectRoot()) {
			initialDir = Editor::FileOperations::Utf8ToWide(EngineCore::ResourcePath::ProjectAssetsDir());
		}
		std::string path = OpenFileDialog(texFilter, _countof(texFilter), initialDir.empty() ? nullptr : initialDir.c_str());
		if (!path.empty() && renderManager) {
			std::shared_ptr<EngineCore::Render::Types::TEXTURE> tex = renderManager->LoadTexture(path.c_str());
			if (tex) {
				material.SetTextureBaseColor(std::move(tex));
				markDirty();
			}
		}
	}

	ImGui::Separator();

	// --- Dynamic Properties UI ---
	const EngineCore::Render::ShaderMetadata* meta = nullptr;
	if (renderManager && !material.GetShaderName().empty()) {
		meta = renderManager->GetShaderMetadata(material.GetShaderName());
	}

	ImGui::Text("Shader Properties (%s)", material.GetShaderName().c_str());
	if (meta) {
		if (GUIHelper::DrawMaterialProperties(material, meta)) {
			markDirty();
		}
	}
	if (!meta || (meta->properties.empty() && meta->textures.empty())) {
		// b3 も space1 のテクスチャも宣言していないシェーダー（Unlit など）
		ImGui::TextDisabled("(no properties)");
	}
}
REGISTER_INSPECTOR(MeshRenderer, DrawMeshRenderer)
