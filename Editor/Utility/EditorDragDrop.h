#pragma once

#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <string>

#include "ThirdParty/ImGui/Code/imgui.h"

namespace Editor::DragDrop {

    inline constexpr const char* kPayloadAssetPath = "EDITOR_ASSET_PATH";
    inline constexpr const char* kPayloadGameObjectId = "EDITOR_GAMEOBJECT_ID";

    // Fixed-size payload for kPayloadAssetPath (stores isDirectory to avoid per-frame filesystem queries).
    struct AssetPayload {
        bool isDirectory = false;
        char utf8Path[1024] = {}; // Null-terminated UTF-8 full path; drag is skipped if exceeded.
    };

    enum class AssetKind {
        Unknown,
        Folder,
        Model,     // .obj, .fbx, .gltf, .glb, .meshbin
        Texture,   // .dds, .png, .jpg, .jpeg, .bmp, .tga
        Shader,    // .hlsl
        Material,  // .mat.yaml
        LuaScript, // .lua
        Scene      // .scene.yaml
    };

    // Returns Folder when isDirectory is true; otherwise matches filename suffixes case-insensitively
    // (including compound suffixes such as ".scene.yaml").
    AssetKind ClassifyAssetPath(const std::filesystem::path& path, bool isDirectory = false);
    const char* AssetKindToLabel(AssetKind kind);

    // Drag source helpers
    bool BeginAssetDragSource(const std::filesystem::path& fullPath, bool isDirectory,
                              ImGuiDragDropFlags flags = ImGuiDragDropFlags_SourceAllowNullID);
    bool BeginGameObjectDragSource(std::uint64_t objectId, const std::string& displayName);

    // Drop target helpers for the immediately preceding item (uses BeginDragDropTarget).
    // Pre-checks ImGui::GetDragDropPayload() and only calls AcceptDragDropPayload() when acceptable
    // so rejected payloads do not draw the default target highlight.
    bool AcceptAssetDrop(AssetKind expectedKind, std::string& outUtf8Path,
                         std::initializer_list<AssetKind> ignoreKinds = {});
    bool AcceptAssetDropAny(std::initializer_list<AssetKind> acceptedKinds,
                            std::string& outUtf8Path, AssetKind& outMatchedKind,
                            std::initializer_list<AssetKind> ignoreKinds = {});
    // Accepts any asset kind (including Folder / Unknown / Scene) for operations like Project asset moves.
    bool AcceptAnyAssetDrop(std::string& outUtf8Path, bool& outIsDirectory);
    bool AcceptGameObjectDrop(std::uint64_t& outObjectId,
                              std::initializer_list<AssetKind> ignoreAssetKinds = {});

    // Displays a red rejection tooltip once per frame and suppresses the drag source's preview tooltip.
    void ShowRejectionTooltip(const char* message);

    // Whole-window drop target helper (uses ImGui::BeginDragDropTargetCustom internally).
    bool AcceptWindowAssetDropAny(std::initializer_list<AssetKind> acceptedKinds,
                                  std::string& outUtf8Path, AssetKind& outMatchedKind);

} // namespace Editor::DragDrop
