#pragma once

#include <filesystem>
#include <memory>
#include <string>

#include "ThirdParty/ImGui/Code/imgui.h"
#include "Engine/Source/Asset/MaterialAsset.h"
#include "Engine/Source/Render/Material.h"
#include "Engine/Source/Render/RenderManager.h"
#include "Engine/Source/Utility/ResourcePath.h"
#include "Editor/Inspector/AssetDropField.h"
#include "Editor/Inspector/MaterialPropertyInspector.h"
#include "Editor/Utility/EditorAssetActions.h"
#include "Editor/Utility/EditorDragDrop.h"
#include "Editor/Utility/FileOperations.h"
#include "Editor/Utility/FilePicker.h"

namespace EditorUI {

    // Draws the shared Material Asset Inspector UI (header + Save/Revert, Shader + Recompile,
    // Base Color Texture, and Shader Properties). Used by both Project-selected Material Inspector
    // and the collapsible bottom section of MeshRendererDrawer.
    // Edits mark the Material dirty (never the Scene). Read-only materials are shown disabled.
    inline void DrawMaterialAssetInspector(
        const std::shared_ptr<EngineCore::Render::Material>& material,
        EngineCore::Render::RenderPassType passType = EngineCore::Render::RenderPassType::DeferredOpaque,
        EngineCore::Render::CullMode cullMode = EngineCore::Render::CullMode::Back,
        const char* idScope = "MaterialAssetInspector") {
        if (!material) {
            return;
        }

        auto* renderManager = EngineCore::Render::RenderManager::GetInstance();
        const bool isReadOnly = material->IsReadOnly();

        ImGui::PushID(idScope ? idScope : "MaterialAssetInspector");

        // --- Header ---
        if (isReadOnly) {
            ImGui::TextDisabled("(Default Material - Read Only)");
            ImGui::Separator();
        } else {
            const std::string& assetPath = material->GetAssetPath();
            std::string displayName;
            if (!assetPath.empty()) {
                displayName = Editor::FileOperations::PathToUtf8(
                    Editor::FileOperations::PathFromUtf8(assetPath).filename());
                if (displayName.empty()) {
                    displayName = assetPath;
                }
            } else {
                displayName = material->GetName().empty() ? std::string("Material") : material->GetName();
            }

            const bool isDirty = material->IsDirty();
            const std::string headerTitle = isDirty ? (displayName + "*") : displayName;
            ImGui::TextUnformatted(headerTitle.c_str());
            if (!assetPath.empty() && ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", assetPath.c_str());
            }

            ImGui::BeginDisabled(!isDirty);
            if (ImGui::Button("Save")) {
                EngineCore::Asset::SaveMaterial(material);
            }
            ImGui::SameLine();
            if (ImGui::Button("Revert")) {
                EngineCore::Asset::ReloadMaterial(material);
            }
            ImGui::EndDisabled();
            ImGui::Separator();
        }

        if (isReadOnly) {
            ImGui::BeginDisabled(true);
        }

        // --- Shader Picker ---
        ImGui::Text("Shader (HLSL)");
        const std::string currentShader = !material->GetShaderFilePath().empty()
            ? material->GetShaderFilePath()
            : material->GetShaderName();
        std::string droppedShaderPath;
        bool selectShaderClicked = false;
        const bool shaderDropped = EditorUI::DrawAssetSlot(
            "MaterialShader",
            currentShader,
            "(None)",
            Editor::DragDrop::AssetKind::Shader,
            droppedShaderPath,
            "Select Shader",
            &selectShaderClicked,
            nullptr,
            { Editor::DragDrop::AssetKind::LuaScript });

        if (!isReadOnly) {
            std::string shaderToApply;
            if (shaderDropped) {
                shaderToApply = droppedShaderPath;
            } else if (selectShaderClicked) {
                COMDLG_FILTERSPEC shaderFilter[] = { { L"HLSL Files (*.hlsl)", L"*.hlsl" }, { L"All Files", L"*.*" } };
                std::wstring initialDir;
                if (EngineCore::ResourcePath::HasProjectRoot()) {
                    initialDir = Editor::FileOperations::Utf8ToWide(EngineCore::ResourcePath::ProjectShadersDir());
                }
                shaderToApply = OpenFileDialog(
                    shaderFilter,
                    _countof(shaderFilter),
                    initialDir.empty() ? nullptr : initialDir.c_str());
            }
            // Re-selecting the same shader also triggers recompilation (hot reload).
            if (!shaderToApply.empty()) {
                Editor::AssetActions::ApplyShaderToMaterial(*material, shaderToApply, passType, cullMode);
            }
        }

        ImGui::BeginDisabled(renderManager == nullptr || material->GetShaderFilePath().empty());
        if (ImGui::Button("Recompile")) {
            if (!isReadOnly) {
                const std::string shaderFile = material->GetShaderFilePath();
                Editor::AssetActions::ApplyShaderToMaterial(*material, shaderFile, passType, cullMode);
            }
        }
        ImGui::EndDisabled();

        // --- Base Color Texture Picker ---
        ImGui::Text("Base Color Texture");
        const auto* baseColorTex = material->GetTextureBaseColor();
        std::string droppedTexPath;
        bool texDropped = false;
        if (baseColorTex && renderManager) {
            auto handle = renderManager->GetShaderResourceViewHandle(baseColorTex->SRVIndex);
            ImGui::Image((void*)handle.ptr, ImVec2(64.0f, 64.0f));
            if (!isReadOnly && Editor::DragDrop::AcceptAssetDrop(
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
                "MaterialBaseColorTexture",
                currentBaseColorPath,
                "(None)",
                Editor::DragDrop::AssetKind::Texture,
                slotDroppedTexPath,
                "Select Texture",
                &selectTexClicked,
                &clearTexClicked,
                { Editor::DragDrop::AssetKind::LuaScript }) && !isReadOnly) {
            droppedTexPath = slotDroppedTexPath;
            texDropped = true;
        }

        if (!isReadOnly) {
            std::string texPathToLoad;
            if (texDropped) {
                texPathToLoad = droppedTexPath;
            } else if (selectTexClicked) {
                COMDLG_FILTERSPEC texFilter[] = { { L"Texture Files", L"*.dds;*.png;*.jpg;*.jpeg;*.bmp;*.tga" } };
                std::wstring initialDir;
                if (EngineCore::ResourcePath::HasProjectRoot()) {
                    initialDir = Editor::FileOperations::Utf8ToWide(EngineCore::ResourcePath::ProjectAssetsDir());
                }
                texPathToLoad = OpenFileDialog(
                    texFilter,
                    _countof(texFilter),
                    initialDir.empty() ? nullptr : initialDir.c_str());
            }

            if (!texPathToLoad.empty() && renderManager) {
                std::shared_ptr<EngineCore::Render::Types::TEXTURE> tex =
                    renderManager->LoadTexture(texPathToLoad.c_str());
                if (tex) {
                    material->SetTextureBaseColor(std::move(tex));
                    material->MarkDirty();
                }
            } else if (clearTexClicked) {
                material->SetTextureBaseColor(nullptr);
                material->MarkDirty();
            }
        }

        ImGui::Separator();

        // --- Dynamic Properties UI ---
        const EngineCore::Render::ShaderMetadata* meta = nullptr;
        if (renderManager && !material->GetShaderName().empty()) {
            meta = renderManager->GetShaderMetadata(material->GetShaderName());
        }

        ImGui::Text("Shader Properties (%s)", material->GetShaderName().c_str());
        if (meta) {
            if (GUIHelper::DrawMaterialProperties(*material, meta) && !isReadOnly) {
                material->MarkDirty();
            }
        }
        if (!meta || (meta->properties.empty() && meta->textures.empty())) {
            ImGui::TextDisabled("(no properties)");
        }

        if (isReadOnly) {
            ImGui::EndDisabled();
        }

        ImGui::PopID();
    }

} // namespace EditorUI
