#include "InspectorRegistry.h"

#include "ThirdParty/ImGui/Code/imgui.h"
#include "Engine/Source/Component/Polygon/MeshRenderer.h"
#include "Engine/Source/Render/RenderManager.h"
#include "Engine/Source/Scene/SceneManager.h"
#include "Engine/Source/Utility/ResourcePath.h"
#include "Editor/Inspector/AssetDropField.h"
#include "Editor/Utility/EditorAssetActions.h"
#include "Editor/Utility/EditorDragDrop.h"
#include "Editor/Utility/FileOperations.h"
#include "Editor/Utility/FilePicker.h"
#include "MaterialPropertyInspector.h"

#include <string>
#include <vector>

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
	const std::string currentShader = !material.GetShaderFilePath().empty()
		? material.GetShaderFilePath()
		: material.GetShaderName();
	std::string droppedShaderPath;
	bool selectShaderClicked = false;
	const bool shaderDropped = EditorUI::DrawAssetSlot(
		"MeshRendererShader",
		currentShader,
		"(None)",
		Editor::DragDrop::AssetKind::Shader,
		droppedShaderPath,
		"Select Shader",
		&selectShaderClicked,
		nullptr,
		{ Editor::DragDrop::AssetKind::LuaScript });

	std::string shaderToApply;
	if (shaderDropped) {
		shaderToApply = droppedShaderPath;
	} else if (selectShaderClicked) {
		COMDLG_FILTERSPEC shaderFilter[] = { { L"HLSL Files (*.hlsl)", L"*.hlsl" }, { L"All Files", L"*.*" } };
		std::wstring initialDir;
		if (EngineCore::ResourcePath::HasProjectRoot()) {
			initialDir = Editor::FileOperations::Utf8ToWide(EngineCore::ResourcePath::ProjectShadersDir());
		}
		shaderToApply = OpenFileDialog(shaderFilter, _countof(shaderFilter), initialDir.empty() ? nullptr : initialDir.c_str());
	}
	// 同じファイルを選び直したときも再コンパイルされる（ホットリロード）
	if (!shaderToApply.empty() && Editor::AssetActions::ApplyShaderToMaterial(material, shaderToApply)) {
		markDirty();
	}

	ImGui::BeginDisabled(renderManager == nullptr);
	if (ImGui::Button("Recompile")) {
		const std::string shaderFile = material.GetShaderFilePath();
		if (Editor::AssetActions::ApplyShaderToMaterial(material, shaderFile)) {
			markDirty();
		}
	}
	ImGui::EndDisabled();

	// --- Texture Picker ---
	ImGui::Text("Base Color Texture");
	const auto* baseColorTex = material.GetTextureBaseColor();
	std::string droppedTexPath;
	bool texDropped = false;
	if (baseColorTex && renderManager) {
		auto handle = renderManager->GetShaderResourceViewHandle(baseColorTex->SRVIndex);
		ImGui::Image((void*)handle.ptr, ImVec2(64.0f, 64.0f));
		if (Editor::DragDrop::AcceptAssetDrop(
				Editor::DragDrop::AssetKind::Texture,
				droppedTexPath,
				{ Editor::DragDrop::AssetKind::LuaScript })) {
			texDropped = true;
		}
		ImGui::SameLine();
	}

	const std::string currentBaseColorPath = baseColorTex ? baseColorTex->FilePath : std::string{};
	bool selectTexClicked = false;
	bool clearTexClicked = false;
	std::string slotDroppedTexPath;
	if (EditorUI::DrawAssetSlot(
			"MeshRendererBaseColorTexture",
			currentBaseColorPath,
			"(None)",
			Editor::DragDrop::AssetKind::Texture,
			slotDroppedTexPath,
			"Select Texture",
			&selectTexClicked,
			&clearTexClicked,
			{ Editor::DragDrop::AssetKind::LuaScript })) {
		droppedTexPath = slotDroppedTexPath;
		texDropped = true;
	}

	std::string texPathToLoad;
	if (texDropped) {
		texPathToLoad = droppedTexPath;
	} else if (selectTexClicked) {
		COMDLG_FILTERSPEC texFilter[] = { { L"Texture Files", L"*.dds;*.png;*.jpg;*.jpeg;*.bmp;*.tga" } };
		std::wstring initialDir;
		if (EngineCore::ResourcePath::HasProjectRoot()) {
			initialDir = Editor::FileOperations::Utf8ToWide(EngineCore::ResourcePath::ProjectAssetsDir());
		}
		texPathToLoad = OpenFileDialog(texFilter, _countof(texFilter), initialDir.empty() ? nullptr : initialDir.c_str());
	}

	if (!texPathToLoad.empty() && renderManager) {
		std::shared_ptr<EngineCore::Render::Types::TEXTURE> tex = renderManager->LoadTexture(texPathToLoad.c_str());
		if (tex) {
			material.SetTextureBaseColor(std::move(tex));
			markDirty();
		}
	} else if (clearTexClicked) {
		material.SetTextureBaseColor(nullptr);
		markDirty();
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
