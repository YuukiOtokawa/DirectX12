#pragma once

#include "Editor/GUIController/DefaultWindowController.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace GUIController::Window {

    struct ProjectWindowCallbacks {
        std::function<void(const std::string& scenePath)> onOpenScene;
        std::function<void(const std::string& relativeToScenesDir)> onSetStartupScene;
        std::function<void()> onActiveSceneChanged;
        std::function<void(const std::string& assetPath)> onAssetSelected;
        std::function<void(const std::string& oldPath, const std::string& newPath)> onAssetMoved;
        std::function<void(const std::string& path)> onAssetDeleted;
        std::function<bool()> isPlaying;
    };

    class ProjectWindowController : public DefaultWindowController {
    public:
        ProjectWindowController() {
            m_WindowName = "Project";
        }

        void Update() override;
        void Draw() override;

        void SetCallbacks(const ProjectWindowCallbacks& callbacks);
        void Refresh();

    private:
        enum class CreateAssetType {
            None,
            Folder,
            Scene,
            Material,
            LuaScript,
            HlslShader
        };

        struct FolderNode {
            std::string name;
            std::filesystem::path fullPath;
            std::string lowerNormalizedPath;
            std::vector<FolderNode> subFolders;
        };

        struct AssetItem {
            std::string name;
            std::string lowerName;
            std::filesystem::path fullPath;
            std::string lowerNormalizedPath;
            bool isDirectory = false;
        };

        struct PendingMoveRequest {
            std::filesystem::path srcPath;
            std::filesystem::path dstDir;
            bool srcIsDir = false;
            bool pending = false;
        };

        void RescanTree();
        void RescanCurrentFolder();
        void BuildFolderTreeRecursive(const std::filesystem::path& dir, FolderNode& outNode, int depth = 0);

        void DrawToolbar();
        void DrawBreadcrumbs();
        void DrawFolderTree(const FolderNode& node, bool isPlaying);
        void DrawAssetList();
        void HandleMoveDropTarget(const std::filesystem::path& dstDir, bool isPlaying);
        bool TryMoveAsset(const std::filesystem::path& srcPath, const std::filesystem::path& dstDir, bool srcIsDir);
        void UpdateOpenScenePathAfterMove(const std::filesystem::path& oldPath, const std::filesystem::path& newPath);
        bool DrawItemContextMenu(const AssetItem& item, bool isPlaying);
        void DrawEmptyContextMenu();
        void DrawModals();

        void OpenCreateModal(CreateAssetType type, const std::filesystem::path& targetDir = {});
        void OpenRenameModal(const std::filesystem::path& targetPath);
        void OpenDeleteModal(const std::filesystem::path& targetPath);
        void SetSelectedFolder(const std::filesystem::path& folder);
        void SetSelectedItem(const std::filesystem::path& item);

        std::filesystem::path GetAssetsRoot() const;
        bool IsPlaying() const;

        ProjectWindowCallbacks m_Callbacks;

        FolderNode m_RootNode;
        std::vector<AssetItem> m_CurrentItems;
        std::filesystem::path m_CachedAssetsRoot;
        std::string m_CachedAssetsRootLower;
        std::filesystem::path m_SelectedFolder;
        std::string m_SelectedFolderLower;
        std::filesystem::path m_SelectedItemPath;
        std::string m_SelectedItemLower;

        char m_SearchBuffer[256] = {};
        bool m_NeedsRefresh = true;
        bool m_WasFocused = false;
        std::chrono::steady_clock::time_point m_LastScanTime{};

        // モーダル状態
        CreateAssetType m_PendingCreateType = CreateAssetType::None;
        std::filesystem::path m_CreateTargetFolder;
        std::string m_RenameExtension;
        bool m_OpenCreatePopup = false;
        bool m_OpenRenamePopup = false;
        bool m_OpenDeletePopup = false;
        char m_ModalInputBuf[256] = {};
        std::filesystem::path m_ModalTargetPath;
        std::string m_ModalError;
        PendingMoveRequest m_PendingMove;
    };

} // namespace GUIController::Window
