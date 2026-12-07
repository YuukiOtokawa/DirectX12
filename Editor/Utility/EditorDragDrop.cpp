#include "Editor/Utility/EditorDragDrop.h"

#include <cctype>
#include <cstring>
#include <string_view>

#include "Editor/Utility/FileOperations.h"
#include "ThirdParty/ImGui/Code/imgui_internal.h"

namespace Editor::DragDrop {

    namespace {

        // Tracks the ImGui frame count when a rejection tooltip was shown so drag sources
        // can suppress their normal preview tooltip and avoid competing with the error message.
        int g_RejectionTooltipFrame = -100;

        bool EndsWithCaseInsensitive(std::string_view value, std::string_view suffix) {
            if (value.size() < suffix.size()) {
                return false;
            }
            const std::size_t offset = value.size() - suffix.size();
            for (std::size_t i = 0; i < suffix.size(); ++i) {
                const unsigned char a = static_cast<unsigned char>(value[offset + i]);
                const unsigned char b = static_cast<unsigned char>(suffix[i]);
                if (std::tolower(a) != std::tolower(b)) {
                    return false;
                }
            }
            return true;
        }

        bool ContainsKind(std::initializer_list<AssetKind> kinds, AssetKind target) {
            for (const AssetKind kind : kinds) {
                if (kind == target) {
                    return true;
                }
            }
            return false;
        }

        bool IsRejectionTooltipActive() {
            const int frame = ImGui::GetFrameCount();
            return g_RejectionTooltipFrame == frame || g_RejectionTooltipFrame == frame - 1;
        }

        std::string BuildExpectedKindsMessage(std::initializer_list<AssetKind> kinds) {
            std::string message = "Expected: ";
            bool first = true;
            for (const AssetKind kind : kinds) {
                if (!first) {
                    message += " / ";
                }
                message += AssetKindToLabel(kind);
                first = false;
            }
            return message;
        }

        bool TryReadAssetPayload(const ImGuiPayload* payload, std::string& outUtf8Path, bool& outIsDirectory) {
            if (!payload || !payload->IsDataType(kPayloadAssetPath) || !payload->Data ||
                payload->DataSize != static_cast<int>(sizeof(AssetPayload))) {
                return false;
            }

            const auto* data = static_cast<const AssetPayload*>(payload->Data);
            const void* nul = std::memchr(data->utf8Path, '\0', sizeof(data->utf8Path));
            if (!nul) {
                return false;
            }
            const std::size_t length =
                static_cast<std::size_t>(static_cast<const char*>(nul) - data->utf8Path);
            if (length == 0) {
                return false;
            }

            outUtf8Path.assign(data->utf8Path, length);
            outIsDirectory = data->isDirectory;
            return true;
        }

        bool TryReadGameObjectPayload(const ImGuiPayload* payload, std::uint64_t& outObjectId) {
            if (!payload || !payload->IsDataType(kPayloadGameObjectId) || !payload->Data ||
                payload->DataSize != static_cast<int>(sizeof(std::uint64_t))) {
                return false;
            }

            std::memcpy(&outObjectId, payload->Data, sizeof(std::uint64_t));
            return true;
        }

    } // namespace

    AssetKind ClassifyAssetPath(const std::filesystem::path& path, bool isDirectory) {
        if (isDirectory) {
            return AssetKind::Folder;
        }

        const std::string fileName = Editor::FileOperations::PathToUtf8(path.filename());
        if (fileName.empty()) {
            return AssetKind::Unknown;
        }

        if (EndsWithCaseInsensitive(fileName, ".scene.yaml")) {
            return AssetKind::Scene;
        }
        if (EndsWithCaseInsensitive(fileName, ".mat.yaml")) {
            return AssetKind::Material;
        }
        if (EndsWithCaseInsensitive(fileName, ".obj") ||
            EndsWithCaseInsensitive(fileName, ".fbx") ||
            EndsWithCaseInsensitive(fileName, ".gltf") ||
            EndsWithCaseInsensitive(fileName, ".glb") ||
            EndsWithCaseInsensitive(fileName, ".meshbin")) {
            return AssetKind::Model;
        }
        if (EndsWithCaseInsensitive(fileName, ".dds") ||
            EndsWithCaseInsensitive(fileName, ".png") ||
            EndsWithCaseInsensitive(fileName, ".jpg") ||
            EndsWithCaseInsensitive(fileName, ".jpeg") ||
            EndsWithCaseInsensitive(fileName, ".bmp") ||
            EndsWithCaseInsensitive(fileName, ".tga")) {
            return AssetKind::Texture;
        }
        if (EndsWithCaseInsensitive(fileName, ".hlsl")) {
            return AssetKind::Shader;
        }
        if (EndsWithCaseInsensitive(fileName, ".lua")) {
            return AssetKind::LuaScript;
        }

        return AssetKind::Unknown;
    }

    const char* AssetKindToLabel(AssetKind kind) {
        switch (kind) {
        case AssetKind::Folder:
            return "Folder";
        case AssetKind::Model:
            return "Model";
        case AssetKind::Texture:
            return "Texture";
        case AssetKind::Shader:
            return "Shader";
        case AssetKind::Material:
            return "Material";
        case AssetKind::LuaScript:
            return "Lua Script";
        case AssetKind::Scene:
            return "Scene";
        case AssetKind::Unknown:
        default:
            return "Unknown";
        }
    }

    bool BeginAssetDragSource(const std::filesystem::path& fullPath, bool isDirectory, ImGuiDragDropFlags flags) {
        const std::string utf8Path = Editor::FileOperations::PathToUtf8(fullPath);
        if (utf8Path.empty() || utf8Path.size() >= sizeof(AssetPayload::utf8Path)) {
            return false;
        }

        // Always pass SourceNoPreviewTooltip to ImGui::BeginDragDropSource so BeginTooltip/EndTooltip
        // is managed explicitly here and never mismatches ImGui's cached DragDropSourceFlags.
        if (!ImGui::BeginDragDropSource(flags | ImGuiDragDropFlags_SourceNoPreviewTooltip)) {
            return false;
        }

        AssetPayload payload{};
        payload.isDirectory = isDirectory;
        std::memcpy(payload.utf8Path, utf8Path.data(), utf8Path.size());
        payload.utf8Path[utf8Path.size()] = '\0';

        ImGui::SetDragDropPayload(kPayloadAssetPath, &payload, sizeof(payload));

        if (!(flags & ImGuiDragDropFlags_SourceNoPreviewTooltip) && !IsRejectionTooltipActive()) {
            const AssetKind kind = ClassifyAssetPath(fullPath, isDirectory);
            std::string displayName = Editor::FileOperations::PathToUtf8(fullPath.filename());
            if (displayName.empty()) {
                displayName = utf8Path;
            }
            ImGui::BeginTooltip();
            ImGui::Text("[%s] %s", AssetKindToLabel(kind), displayName.c_str());
            ImGui::EndTooltip();
        }

        ImGui::EndDragDropSource();
        return true;
    }

    bool BeginGameObjectDragSource(std::uint64_t objectId, const std::string& displayName) {
        if (objectId == 0) {
            return false;
        }

        if (!ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID |
                                        ImGuiDragDropFlags_SourceNoPreviewTooltip)) {
            return false;
        }

        ImGui::SetDragDropPayload(kPayloadGameObjectId, &objectId, sizeof(objectId));

        if (!IsRejectionTooltipActive()) {
            ImGui::BeginTooltip();
            ImGui::Text("[GameObject] %s", displayName.empty() ? "(unnamed)" : displayName.c_str());
            ImGui::EndTooltip();
        }

        ImGui::EndDragDropSource();
        return true;
    }

    bool AcceptAssetDrop(AssetKind expectedKind, std::string& outUtf8Path,
                         std::initializer_list<AssetKind> ignoreKinds) {
        if (!ImGui::BeginDragDropTarget()) {
            return false;
        }

        bool accepted = false;
        const ImGuiPayload* peek = ImGui::GetDragDropPayload();
        if (peek) {
            std::string peekPath;
            bool peekIsDir = false;
            if (TryReadAssetPayload(peek, peekPath, peekIsDir)) {
                const AssetKind actualKind =
                    ClassifyAssetPath(Editor::FileOperations::PathFromUtf8(peekPath), peekIsDir);
                if (actualKind == expectedKind) {
                    if (const ImGuiPayload* delivered = ImGui::AcceptDragDropPayload(kPayloadAssetPath)) {
                        bool deliveredIsDir = false;
                        if (TryReadAssetPayload(delivered, outUtf8Path, deliveredIsDir)) {
                            accepted = true;
                        }
                    }
                } else if (!ContainsKind(ignoreKinds, actualKind)) {
                    const std::string message = std::string("Expected: ") + AssetKindToLabel(expectedKind);
                    ShowRejectionTooltip(message.c_str());
                }
            } else if (peek->IsDataType(kPayloadGameObjectId)) {
                const std::string message = std::string("Expected: ") + AssetKindToLabel(expectedKind);
                ShowRejectionTooltip(message.c_str());
            }
        }

        ImGui::EndDragDropTarget();
        return accepted;
    }

    bool AcceptAssetDropAny(std::initializer_list<AssetKind> acceptedKinds,
                            std::string& outUtf8Path, AssetKind& outMatchedKind,
                            std::initializer_list<AssetKind> ignoreKinds) {
        if (!ImGui::BeginDragDropTarget()) {
            return false;
        }

        bool accepted = false;
        const ImGuiPayload* peek = ImGui::GetDragDropPayload();
        if (peek) {
            std::string peekPath;
            bool peekIsDir = false;
            if (TryReadAssetPayload(peek, peekPath, peekIsDir)) {
                const AssetKind actualKind =
                    ClassifyAssetPath(Editor::FileOperations::PathFromUtf8(peekPath), peekIsDir);
                if (ContainsKind(acceptedKinds, actualKind)) {
                    if (const ImGuiPayload* delivered = ImGui::AcceptDragDropPayload(kPayloadAssetPath)) {
                        bool deliveredIsDir = false;
                        if (TryReadAssetPayload(delivered, outUtf8Path, deliveredIsDir)) {
                            outMatchedKind = actualKind;
                            accepted = true;
                        }
                    }
                } else if (!ContainsKind(ignoreKinds, actualKind) && acceptedKinds.size() > 0) {
                    const std::string message = BuildExpectedKindsMessage(acceptedKinds);
                    ShowRejectionTooltip(message.c_str());
                }
            }
        }

        ImGui::EndDragDropTarget();
        return accepted;
    }

    bool AcceptAnyAssetDrop(std::string& outUtf8Path, bool& outIsDirectory) {
        if (!ImGui::BeginDragDropTarget()) {
            return false;
        }

        bool accepted = false;
        const ImGuiPayload* peek = ImGui::GetDragDropPayload();
        std::string peekPath;
        bool peekIsDir = false;
        if (TryReadAssetPayload(peek, peekPath, peekIsDir)) {
            if (const ImGuiPayload* delivered = ImGui::AcceptDragDropPayload(kPayloadAssetPath)) {
                if (TryReadAssetPayload(delivered, outUtf8Path, outIsDirectory)) {
                    accepted = true;
                }
            }
        }

        ImGui::EndDragDropTarget();
        return accepted;
    }

    bool AcceptGameObjectDrop(std::uint64_t& outObjectId,
                              std::initializer_list<AssetKind> ignoreAssetKinds) {
        if (!ImGui::BeginDragDropTarget()) {
            return false;
        }

        bool accepted = false;
        const ImGuiPayload* peek = ImGui::GetDragDropPayload();
        if (peek) {
            std::uint64_t peekId = 0;
            if (TryReadGameObjectPayload(peek, peekId)) {
                if (const ImGuiPayload* delivered = ImGui::AcceptDragDropPayload(kPayloadGameObjectId)) {
                    if (TryReadGameObjectPayload(delivered, outObjectId)) {
                        accepted = true;
                    }
                }
            } else {
                std::string peekPath;
                bool peekIsDir = false;
                if (TryReadAssetPayload(peek, peekPath, peekIsDir)) {
                    const AssetKind actualKind =
                        ClassifyAssetPath(Editor::FileOperations::PathFromUtf8(peekPath), peekIsDir);
                    if (!ContainsKind(ignoreAssetKinds, actualKind)) {
                        ShowRejectionTooltip("Expected: GameObject");
                    }
                }
            }
        }

        ImGui::EndDragDropTarget();
        return accepted;
    }

    void ShowRejectionTooltip(const char* message) {
        if (!message || message[0] == '\0') {
            return;
        }
        const int frame = ImGui::GetFrameCount();
        if (g_RejectionTooltipFrame == frame) {
            return;
        }
        g_RejectionTooltipFrame = frame;
        ImGui::BeginTooltip();
        ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "%s", message);
        ImGui::EndTooltip();
    }

    bool AcceptWindowAssetDropAny(std::initializer_list<AssetKind> acceptedKinds,
                                  std::string& outUtf8Path, AssetKind& outMatchedKind) {
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        if (!window || window->SkipItems) {
            return false;
        }

        if (!ImGui::BeginDragDropTargetCustom(window->ContentRegionRect, window->ID)) {
            return false;
        }

        bool accepted = false;
        const ImGuiPayload* peek = ImGui::GetDragDropPayload();
        std::string peekPath;
        bool peekIsDir = false;
        if (TryReadAssetPayload(peek, peekPath, peekIsDir)) {
            const AssetKind actualKind =
                ClassifyAssetPath(Editor::FileOperations::PathFromUtf8(peekPath), peekIsDir);
            if (ContainsKind(acceptedKinds, actualKind)) {
                if (const ImGuiPayload* delivered = ImGui::AcceptDragDropPayload(kPayloadAssetPath)) {
                    bool deliveredIsDir = false;
                    if (TryReadAssetPayload(delivered, outUtf8Path, deliveredIsDir)) {
                        outMatchedKind = actualKind;
                        accepted = true;
                    }
                }
            }
        }

        ImGui::EndDragDropTarget();
        return accepted;
    }

} // namespace Editor::DragDrop
