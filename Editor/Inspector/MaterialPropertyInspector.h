#pragma once
// シェーダメタデータ（HLSLのcbuffer + Unity風アノテーション）から
// マテリアルプロパティのImGui UIを描画する共有ヘルパー。
// MeshRenderer と PostProcessComponent の両方から利用する。
#include "ThirdParty/ImGui/Code/imgui.h"
#include "Material.h"
#include "ShaderMetadata.h"
#include "RenderManager.h"
#include "Engine/Source/Utility/ResourcePath.h"
#include "Editor/Inspector/AssetDropField.h"
#include "Editor/Utility/EditorDragDrop.h"
#include "Editor/Utility/FileOperations.h"
#include "Editor/Utility/FilePicker.h"

#include <string>

namespace GUIHelper {

    // meta に基づき mat の動的プロパティを編集UIとして描画する。
    // いずれかの値が変更されたら true を返す。
    inline bool DrawMaterialProperties(EngineCore::Render::Material& mat, const EngineCore::Render::ShaderMetadata* meta) {
        if (!meta) return false;

        const bool isReadOnly = mat.IsReadOnly();
        bool changed = false;
        for (auto& prop : meta->properties) {
            // ラベルは表示名優先（無ければ変数名）
            const char* label = prop.displayName.empty() ? prop.name.c_str() : prop.displayName.c_str();

            // [HDR] が付いていれば 0..1 のクランプを外す。ImGui は HDR と Float をセットで指定する必要がある。
            const ImGuiColorEditFlags colorFlags = prop.isHDR
                ? (ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_Float)
                : ImGuiColorEditFlags_None;

            // [Header(...)] が指定されていれば区切りを出す
            if (!prop.header.empty()) {
                ImGui::SeparatorText(prop.header.c_str());
            }

            if (prop.type == "float4") {
                Vector4 val = mat.GetVector(prop.name);
                float v[4] = { val.x, val.y, val.z, val.w };
                bool edited = prop.isColor
                    ? ImGui::ColorEdit4(label, v, colorFlags)
                    : ImGui::DragFloat4(label, v, 0.01f);
                if (edited) {
                    mat.SetVector(prop.name, Vector4(v[0], v[1], v[2], v[3]));
                    changed = true;
                }
            }
            else if (prop.type == "float3") {
                Vector4 val = mat.GetVector(prop.name);
                float v[3] = { val.x, val.y, val.z };
                bool edited = prop.isColor
                    ? ImGui::ColorEdit3(label, v, colorFlags)
                    : ImGui::DragFloat3(label, v, 0.01f);
                if (edited) {
                    mat.SetVector(prop.name, Vector4(v[0], v[1], v[2], 0.0f));
                    changed = true;
                }
            }
            else if (prop.type == "float2") {
                Vector4 val = mat.GetVector(prop.name);
                float v[2] = { val.x, val.y };
                if (ImGui::DragFloat2(label, v, 0.01f)) {
                    mat.SetVector(prop.name, Vector4(v[0], v[1], 0.0f, 0.0f));
                    changed = true;
                }
            }
            else if (prop.type == "float") {
                float val = mat.GetFloat(prop.name);
                // [Range(min,max)] があればスライダー、無ければドラッグ
                if (prop.hasRange) {
                    if (ImGui::SliderFloat(label, &val, prop.rangeMin, prop.rangeMax)) {
                        mat.SetFloat(prop.name, val);
                        changed = true;
                    }
                } else {
                    if (ImGui::DragFloat(label, &val, 0.01f)) {
                        mat.SetFloat(prop.name, val);
                        changed = true;
                    }
                }
            }
        }

        // --- テクスチャプロパティ（register space1）---
        auto* rm = EngineCore::Render::RenderManager::GetInstance();
        for (auto& tex : meta->textures) {
            const char* tlabel = tex.displayName.empty() ? tex.name.c_str() : tex.displayName.c_str();
            if (!tex.header.empty()) {
                ImGui::SeparatorText(tex.header.c_str());
            }

            ImGui::PushID(tex.name.c_str());

            ImGui::Text("%s", tlabel);

            const EngineCore::Render::Types::TEXTURE* cur = mat.GetTexture(tex.name);
            std::string droppedPath;
            bool dropped = false;
            if (cur && rm) {
                auto handle = rm->GetShaderResourceViewHandle(cur->SRVIndex);
                ImGui::Image((void*)handle.ptr, ImVec2(48.0f, 48.0f));
                if (!isReadOnly && Editor::DragDrop::AcceptAssetDrop(
                        Editor::DragDrop::AssetKind::Texture,
                        droppedPath,
                        { Editor::DragDrop::AssetKind::LuaScript })) {
                    dropped = true;
                }
                ImGui::SameLine();
            }

            const std::string currentPath = cur ? cur->FilePath : std::string{};
            bool selectClicked = false;
            bool clearClicked = false;
            std::string slotDroppedPath;
            if (EditorUI::DrawAssetSlot(
                    "TextureSlot",
                    currentPath,
                    "(None)",
                    Editor::DragDrop::AssetKind::Texture,
                    slotDroppedPath,
                    "Select",
                    &selectClicked,
                    &clearClicked,
                    { Editor::DragDrop::AssetKind::LuaScript }) && !isReadOnly) {
                droppedPath = slotDroppedPath;
                dropped = true;
            }

            std::string pathToLoad;
            if (!isReadOnly) {
                if (dropped) {
                    pathToLoad = droppedPath;
                } else if (selectClicked) {
                    COMDLG_FILTERSPEC texFilter[] = { { L"Texture Files", L"*.dds;*.png;*.jpg;*.jpeg;*.bmp;*.tga" } };
                    std::wstring initialDir;
                    if (EngineCore::ResourcePath::HasProjectRoot()) {
                        initialDir = Editor::FileOperations::Utf8ToWide(EngineCore::ResourcePath::ProjectAssetsDir());
                    }
                    pathToLoad = OpenFileDialog(texFilter, _countof(texFilter), initialDir.empty() ? nullptr : initialDir.c_str());
                }

                if (!pathToLoad.empty() && rm) {
                    std::shared_ptr<EngineCore::Render::Types::TEXTURE> t = rm->LoadTexture(pathToLoad.c_str());
                    if (t) {
                        mat.SetTexture(tex.name, std::move(t));
                        changed = true;
                    }
                } else if (clearClicked) {
                    mat.SetTexture(tex.name, nullptr);
                    changed = true;
                }
            }

            ImGui::PopID();
        }

        return changed;
    }

}
