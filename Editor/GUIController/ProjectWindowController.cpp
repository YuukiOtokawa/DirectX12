#include "Editor/GUIController/ProjectWindowController.h"

#include <Windows.h>
#include <shellapi.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <string_view>

#include "Editor/Utility/EditorDragDrop.h"
#include "Editor/Utility/FileOperations.h"
#include "Engine/Source/Asset/MaterialAsset.h"
#include "Engine/Source/Manager/ObjectManager.h"
#include "Engine/Source/Scene/SceneManager.h"
#include "Engine/Source/Utility/Log.h"
#include "Engine/Source/Utility/ResourcePath.h"

namespace GUIController::Window {

    namespace {
        using namespace Editor::FileOperations;

        std::string ToLowerAscii(std::string value) {
            std::transform(value.begin(), value.end(), value.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return value;
        }

        bool EndsWithCaseInsensitive(std::string_view value, std::string_view suffix) {
            if (value.size() < suffix.size()) {
                return false;
            }
            const std::string tail = ToLowerAscii(std::string(value.substr(value.size() - suffix.size())));
            const std::string lowerSuffix = ToLowerAscii(std::string(suffix));
            return tail == lowerSuffix;
        }

        std::string NormalizeLowerPath(const std::filesystem::path& p) {
            if (p.empty()) {
                return {};
            }
            std::string s = ToLowerAscii(PathToUtf8(p.lexically_normal()));
            while (s.size() > 1 && s.back() == '/') {
                if (s.size() == 3 && s[1] == ':') {
                    break;
                }
                s.pop_back();
            }
            return s;
        }

        bool PathsEqualCaseInsensitive(const std::filesystem::path& a, const std::filesystem::path& b) {
            return NormalizeLowerPath(a) == NormalizeLowerPath(b);
        }

        std::filesystem::path StripTrailingSeparator(std::filesystem::path p) {
            p = p.lexically_normal();
            while (!p.empty() && p.filename().empty()) {
                const std::filesystem::path parent = p.parent_path();
                if (parent == p) {
                    break;
                }
                p = parent;
            }
            return p;
        }

        std::string NormalizeAbsoluteForPrefix(const std::filesystem::path& p) {
            if (p.empty()) {
                return {};
            }
            std::error_code ec;
            std::filesystem::path absPath = std::filesystem::absolute(p, ec);
            if (ec || absPath.empty()) {
                absPath = p;
            }
            std::string s = PathToUtf8(absPath.lexically_normal());
            while (s.size() > 1 && s.back() == '/') {
                if (s.size() == 3 && s[1] == ':') {
                    break;
                }
                s.pop_back();
            }
            return s;
        }

        bool RebaseMovedPath(const std::filesystem::path& currentPath,
                             const std::filesystem::path& oldPath,
                             const std::filesystem::path& newPath,
                             std::filesystem::path& outUpdatedPath) {
            if (currentPath.empty() || oldPath.empty() || newPath.empty()) {
                return false;
            }

            const std::string curNorm = NormalizeAbsoluteForPrefix(currentPath);
            const std::string oldNorm = NormalizeAbsoluteForPrefix(oldPath);
            const std::string curLower = ToLowerAscii(curNorm);
            const std::string oldLower = ToLowerAscii(oldNorm);

            if (curLower == oldLower) {
                outUpdatedPath = newPath;
                return true;
            }

            if (curLower.size() > oldLower.size() &&
                curLower.compare(0, oldLower.size(), oldLower) == 0) {
                if (oldLower.back() == '/') {
                    outUpdatedPath = newPath / PathFromUtf8(curNorm.substr(oldLower.size()));
                    return true;
                }
                if (curLower[oldLower.size()] == '/') {
                    outUpdatedPath = newPath / PathFromUtf8(curNorm.substr(oldLower.size() + 1));
                    return true;
                }
            }

            return false;
        }

        std::string DetectPreservedExtension(const std::string& fileName) {
            static constexpr std::string_view kExtensions[] = {
                ".scene.yaml", ".mat.yaml", ".lua", ".hlsl", ".hlsli"
            };
            for (const auto ext : kExtensions) {
                if (EndsWithCaseInsensitive(fileName, ext)) {
                    return std::string(ext);
                }
            }
            return {};
        }

        bool IsTextScriptOrShaderAsset(const std::string& fileName) {
            return EndsWithCaseInsensitive(fileName, ".lua") ||
                   EndsWithCaseInsensitive(fileName, ".hlsl") ||
                   EndsWithCaseInsensitive(fileName, ".hlsli");
        }

        std::string StripExtensionCaseInsensitive(const std::string& fileName, std::string_view ext) {
            if (EndsWithCaseInsensitive(fileName, ext)) {
                return fileName.substr(0, fileName.size() - ext.size());
            }
            return fileName;
        }

        bool WriteTextFile(const std::filesystem::path& filePath, const std::string& content, std::string* outError) {
            std::ofstream ofs(filePath, std::ios::binary | std::ios::trunc);
            if (!ofs.is_open()) {
                if (outError) {
                    *outError = "Failed to create file: " + PathToUtf8(filePath);
                }
                return false;
            }
            ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
            if (!ofs.good()) {
                if (outError) {
                    *outError = "Failed to write file: " + PathToUtf8(filePath);
                }
                return false;
            }
            return true;
        }

        void OpenWithDefaultEditor(const std::filesystem::path& filePath) {
            ShellExecuteW(nullptr, L"open", filePath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }

        void RevealInExplorer(const std::filesystem::path& targetPath, bool selectItem) {
            std::error_code ec;
            std::filesystem::path absPath = std::filesystem::absolute(targetPath, ec);
            if (ec || absPath.empty()) {
                absPath = targetPath;
            }
            absPath.make_preferred();

            if (selectItem) {
                const std::wstring params = L"/select,\"" + absPath.wstring() + L"\"";
                ShellExecuteW(nullptr, L"open", L"explorer.exe", params.c_str(), nullptr, SW_SHOWNORMAL);
            } else {
                ShellExecuteW(nullptr, L"explore", absPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
        }
    } // namespace

    void ProjectWindowController::SetCallbacks(const ProjectWindowCallbacks& callbacks) {
        m_Callbacks = callbacks;
    }

    void ProjectWindowController::Refresh() {
        m_NeedsRefresh = true;
    }

    std::filesystem::path ProjectWindowController::GetAssetsRoot() const {
        if (!EngineCore::ResourcePath::HasProjectRoot()) {
            return {};
        }
        return PathFromUtf8(EngineCore::ResourcePath::ProjectAssetsDir());
    }

    bool ProjectWindowController::IsPlaying() const {
        return m_Callbacks.isPlaying && m_Callbacks.isPlaying();
    }

    void ProjectWindowController::Update() {
        DefaultWindowController::Update();
    }

    void ProjectWindowController::SetSelectedFolder(const std::filesystem::path& folder) {
        m_SelectedFolder = folder;
        m_SelectedFolderLower = NormalizeLowerPath(folder);
    }

    void ProjectWindowController::SetSelectedItem(const std::filesystem::path& item) {
        m_SelectedItemPath = item;
        m_SelectedItemLower = NormalizeLowerPath(item);
    }

    void ProjectWindowController::BuildFolderTreeRecursive(const std::filesystem::path& dir, FolderNode& outNode, int depth) {
        outNode.fullPath = dir;
        outNode.lowerNormalizedPath = NormalizeLowerPath(dir);
        outNode.name = PathToUtf8(dir.filename());
        if (outNode.name.empty()) {
            outNode.name = "Assets";
        }
        outNode.subFolders.clear();

        static constexpr int kMaxTreeDepth = 32;
        if (depth >= kMaxTreeDepth) {
            return;
        }

        std::error_code ec;
        if (!std::filesystem::is_directory(dir, ec) || ec) {
            return;
        }

        for (const auto& entry : std::filesystem::directory_iterator(
                 dir, std::filesystem::directory_options::skip_permission_denied, ec)) {
            if (ec) {
                break;
            }
            if (entry.is_symlink(ec) || ec) {
                continue;
            }
            if (entry.is_directory(ec) && !ec) {
                FolderNode child;
                BuildFolderTreeRecursive(entry.path(), child, depth + 1);
                outNode.subFolders.push_back(std::move(child));
            }
        }

        std::sort(outNode.subFolders.begin(), outNode.subFolders.end(),
            [](const FolderNode& a, const FolderNode& b) {
                return ToLowerAscii(a.name) < ToLowerAscii(b.name);
            });
    }

    void ProjectWindowController::RescanTree() {
        const std::string prevAssetsRootLower = m_CachedAssetsRootLower;
        const std::filesystem::path assetsRoot = GetAssetsRoot();
        const std::string assetsRootLower = NormalizeLowerPath(assetsRoot);
        m_CachedAssetsRoot = assetsRoot;
        m_CachedAssetsRootLower = assetsRootLower;

        if (assetsRoot.empty()) {
            m_RootNode = FolderNode{};
            m_CurrentItems.clear();
            SetSelectedFolder({});
            SetSelectedItem({});
            m_ModalTargetPath.clear();
            m_CreateTargetFolder.clear();
            m_PendingMove = PendingMoveRequest{};
            return;
        }

        BuildFolderTreeRecursive(assetsRoot, m_RootNode);
        m_RootNode.name = "Assets";

        const bool projectChanged = (assetsRootLower != prevAssetsRootLower);
        const bool folderInsideAssets =
            (m_SelectedFolderLower == assetsRootLower) ||
            (!m_SelectedFolder.empty() && IsPathUnderDirectory(m_SelectedFolder, assetsRoot));

        std::error_code ec;
        if (projectChanged || m_SelectedFolder.empty() || !folderInsideAssets ||
            !std::filesystem::is_directory(m_SelectedFolder, ec) || ec) {
            SetSelectedFolder(assetsRoot);
        } else {
            m_SelectedFolderLower = NormalizeLowerPath(m_SelectedFolder);
        }

        if (projectChanged || (!m_SelectedItemPath.empty() && !IsPathUnderDirectory(m_SelectedItemPath, assetsRoot))) {
            SetSelectedItem({});
        }
        if (projectChanged) {
            m_ModalTargetPath.clear();
            m_CreateTargetFolder.clear();
            m_PendingMove = PendingMoveRequest{};
        }

        RescanCurrentFolder();
        m_NeedsRefresh = false;
        m_LastScanTime = std::chrono::steady_clock::now();
    }

    void ProjectWindowController::RescanCurrentFolder() {
        m_CurrentItems.clear();
        if (m_SelectedFolder.empty()) {
            return;
        }

        std::error_code ec;
        if (!std::filesystem::is_directory(m_SelectedFolder, ec) || ec) {
            return;
        }

        for (const auto& entry : std::filesystem::directory_iterator(
                 m_SelectedFolder, std::filesystem::directory_options::skip_permission_denied, ec)) {
            if (ec) {
                break;
            }
            AssetItem item;
            item.fullPath = entry.path();
            item.lowerNormalizedPath = NormalizeLowerPath(item.fullPath);
            item.name = PathToUtf8(entry.path().filename());
            item.lowerName = ToLowerAscii(item.name);
            item.isDirectory = entry.is_directory(ec);
            if (!ec) {
                m_CurrentItems.push_back(std::move(item));
            }
        }

        std::sort(m_CurrentItems.begin(), m_CurrentItems.end(),
            [](const AssetItem& a, const AssetItem& b) {
                if (a.isDirectory != b.isDirectory) {
                    return a.isDirectory > b.isDirectory;
                }
                return a.lowerName < b.lowerName;
            });
        m_LastScanTime = std::chrono::steady_clock::now();
    }

    void ProjectWindowController::Draw() {
        if (!EngineCore::ResourcePath::HasProjectRoot()) {
            m_RootNode = FolderNode{};
            m_CurrentItems.clear();
            m_SelectedFolder.clear();
            m_PendingMove = PendingMoveRequest{};
            ImGui::TextDisabled("No project open.");
            return;
        }

        const bool isFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
        const auto now = std::chrono::steady_clock::now();
        const bool periodicDue = (now - m_LastScanTime) >= std::chrono::seconds(1);

        if (m_NeedsRefresh || (isFocused && !m_WasFocused)) {
            RescanTree();
        } else if (periodicDue) {
            RescanCurrentFolder();
        }
        m_WasFocused = isFocused;

        DrawToolbar();
        ImGui::Separator();

        const bool isPlaying = IsPlaying();
        const float availWidth = ImGui::GetContentRegionAvail().x;
        const float leftWidth = (std::max)(140.0f, (std::min)(240.0f, availWidth * 0.3f));

        if (ImGui::BeginChild("##ProjectTreePane", ImVec2(leftWidth, 0.0f), true)) {
            DrawFolderTree(m_RootNode, isPlaying);
        }
        ImGui::EndChild();

        ImGui::SameLine();

        if (ImGui::BeginChild("##ProjectListPane", ImVec2(0.0f, 0.0f), true)) {
            DrawAssetList();
        }
        ImGui::EndChild();

        if (m_PendingMove.pending) {
            const PendingMoveRequest req = std::move(m_PendingMove);
            m_PendingMove = PendingMoveRequest{};
            TryMoveAsset(req.srcPath, req.dstDir, req.srcIsDir);
        }

        // F2 で選択アイテムをリネーム
        if (isFocused && !m_SelectedItemPath.empty() && !isPlaying && ImGui::IsKeyPressed(ImGuiKey_F2, false)) {
            std::error_code ec;
            if (std::filesystem::exists(m_SelectedItemPath, ec) && !ec) {
                OpenRenameModal(m_SelectedItemPath);
            }
        }

        DrawModals();
    }

    void ProjectWindowController::DrawToolbar() {
        if (ImGui::Button("Refresh")) {
            Refresh();
        }
        ImGui::SameLine();

        if (ImGui::Button("+ Create")) {
            ImGui::OpenPopup("##ProjectCreateMenu");
        }
        if (ImGui::BeginPopup("##ProjectCreateMenu")) {
            if (ImGui::MenuItem("Folder")) {
                OpenCreateModal(CreateAssetType::Folder);
            }
            if (ImGui::MenuItem("Scene (.scene.yaml)")) {
                OpenCreateModal(CreateAssetType::Scene);
            }
            if (ImGui::MenuItem("Material (.mat.yaml)")) {
                OpenCreateModal(CreateAssetType::Material);
            }
            if (ImGui::MenuItem("Lua Script (.lua)")) {
                OpenCreateModal(CreateAssetType::LuaScript);
            }
            if (ImGui::MenuItem("HLSL Shader (.hlsl)")) {
                OpenCreateModal(CreateAssetType::HlslShader);
            }
            ImGui::EndPopup();
        }

        ImGui::SameLine();
        ImGui::SetNextItemWidth(180.0f);
        ImGui::InputTextWithHint("##ProjectSearch", "Search...", m_SearchBuffer, sizeof(m_SearchBuffer));

        ImGui::SameLine();
        DrawBreadcrumbs();
    }

    void ProjectWindowController::DrawBreadcrumbs() {
        const std::filesystem::path& assetsRoot = m_CachedAssetsRoot;
        if (assetsRoot.empty()) {
            return;
        }

        const bool isPlaying = IsPlaying();

        if (ImGui::SmallButton("Assets")) {
            SetSelectedFolder(assetsRoot);
            RescanCurrentFolder();
        }
        HandleMoveDropTarget(assetsRoot, isPlaying);

        std::error_code ec;
        const std::filesystem::path rel = std::filesystem::relative(m_SelectedFolder, assetsRoot, ec);
        if (ec || rel.empty()) {
            return;
        }

        std::filesystem::path accum = assetsRoot;
        int idx = 0;
        for (const auto& part : rel) {
            const std::string partStr = PathToUtf8(part);
            if (partStr.empty() || partStr == "." || partStr == "..") {
                continue;
            }
            accum /= part;
            ImGui::SameLine();
            ImGui::TextDisabled(">");
            ImGui::SameLine();
            ImGui::PushID(idx++);
            if (ImGui::SmallButton(partStr.c_str())) {
                SetSelectedFolder(accum);
                RescanCurrentFolder();
            }
            HandleMoveDropTarget(accum, isPlaying);
            ImGui::PopID();
        }
    }

    void ProjectWindowController::DrawFolderTree(const FolderNode& node, bool isPlaying) {
        if (node.fullPath.empty()) {
            return;
        }

        const bool isAssetsRoot = (node.lowerNormalizedPath == m_CachedAssetsRootLower);

        ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
        if (node.subFolders.empty()) {
            flags |= ImGuiTreeNodeFlags_Leaf;
        }
        if (node.lowerNormalizedPath == m_SelectedFolderLower) {
            flags |= ImGuiTreeNodeFlags_Selected;
        }
        if (isAssetsRoot) {
            flags |= ImGuiTreeNodeFlags_DefaultOpen;
        }

        ImGui::PushID(node.lowerNormalizedPath.c_str());
        const bool opened = ImGui::TreeNodeEx(node.name.c_str(), flags);
        if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
            SetSelectedFolder(node.fullPath);
            RescanCurrentFolder();
        }
        if (!isAssetsRoot) {
            Editor::DragDrop::BeginAssetDragSource(node.fullPath, true);
        }
        HandleMoveDropTarget(node.fullPath, isPlaying);
        if (opened) {
            for (const auto& child : node.subFolders) {
                DrawFolderTree(child, isPlaying);
            }
            ImGui::TreePop();
        }
        ImGui::PopID();
    }

    void ProjectWindowController::DrawAssetList() {
        const std::string searchLower = ToLowerAscii(m_SearchBuffer);
        const bool isPlaying = IsPlaying();

        for (size_t i = 0; i < m_CurrentItems.size(); ++i) {
            const AssetItem& item = m_CurrentItems[i];
            if (!searchLower.empty() && item.lowerName.find(searchLower) == std::string::npos) {
                continue;
            }

            const bool isSelected = (item.lowerNormalizedPath == m_SelectedItemLower);
            const std::string label = (item.isDirectory ? "[Folder] " : "") + item.name;

            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable(label.c_str(), isSelected, ImGuiSelectableFlags_AllowDoubleClick)) {
                SetSelectedItem(item.fullPath);
                if (!item.isDirectory &&
                    Editor::DragDrop::ClassifyAssetPath(item.fullPath, false) == Editor::DragDrop::AssetKind::Material) {
                    if (auto* objectManager = EngineCore::Manager::ObjectManager::GetInstance()) {
                        objectManager->SelectObject(nullptr);
                    }
                    if (m_Callbacks.onAssetSelected) {
                        m_Callbacks.onAssetSelected(PathToUtf8(item.fullPath));
                    }
                }
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    if (item.isDirectory) {
                        SetSelectedFolder(item.fullPath);
                        SetSelectedItem({});
                        RescanCurrentFolder();
                        ImGui::PopID();
                        break;
                    } else if (EndsWithCaseInsensitive(item.name, ".scene.yaml")) {
                        if (m_Callbacks.onOpenScene) {
                            m_Callbacks.onOpenScene(PathToUtf8(item.fullPath));
                        }
                    } else if (IsTextScriptOrShaderAsset(item.name)) {
                        OpenWithDefaultEditor(item.fullPath);
                    }
                }
            }
            Editor::DragDrop::BeginAssetDragSource(item.fullPath, item.isDirectory);
            if (item.isDirectory) {
                HandleMoveDropTarget(item.fullPath, isPlaying);
            }

            const bool rescanTriggered = DrawItemContextMenu(item, isPlaying);
            ImGui::PopID();
            if (rescanTriggered) {
                break;
            }
        }

        DrawEmptyContextMenu();
    }

    void ProjectWindowController::HandleMoveDropTarget(const std::filesystem::path& dstDir, bool isPlaying) {
        if (isPlaying) {
            if (ImGui::BeginDragDropTarget()) {
                const ImGuiPayload* peek = ImGui::GetDragDropPayload();
                if (peek && peek->IsDataType(Editor::DragDrop::kPayloadAssetPath)) {
                    Editor::DragDrop::ShowRejectionTooltip("Cannot move assets while playing.");
                }
                ImGui::EndDragDropTarget();
            }
            return;
        }

        std::string srcUtf8;
        bool srcIsDir = false;
        if (Editor::DragDrop::AcceptAnyAssetDrop(srcUtf8, srcIsDir)) {
            m_PendingMove.srcPath = PathFromUtf8(srcUtf8);
            m_PendingMove.dstDir = dstDir;
            m_PendingMove.srcIsDir = srcIsDir;
            m_PendingMove.pending = true;
        }
    }

    void ProjectWindowController::UpdateOpenScenePathAfterMove(
        const std::filesystem::path& oldPath,
        const std::filesystem::path& newPath) {
        auto* sceneMgr = EngineCore::Scene::SceneManager::GetInstance();
        if (!sceneMgr) {
            return;
        }

        const std::string openSceneStr = sceneMgr->GetCurrentScenePath();
        if (openSceneStr.empty()) {
            return;
        }

        const std::filesystem::path openScenePath = PathFromUtf8(openSceneStr);
        std::filesystem::path updatedScenePath;
        if (RebaseMovedPath(openScenePath, oldPath, newPath, updatedScenePath)) {
            sceneMgr->SetCurrentScenePath(PathToUtf8(updatedScenePath));
            if (m_Callbacks.onActiveSceneChanged) {
                m_Callbacks.onActiveSceneChanged();
            }
        }
    }

    bool ProjectWindowController::TryMoveAsset(
        const std::filesystem::path& srcPath,
        const std::filesystem::path& dstDir,
        bool srcIsDir) {
        if (IsPlaying()) {
            return false;
        }

        const std::filesystem::path assetsRoot = StripTrailingSeparator(GetAssetsRoot());
        const std::filesystem::path src = StripTrailingSeparator(srcPath);
        const std::filesystem::path dst = StripTrailingSeparator(dstDir);
        if (assetsRoot.empty() || src.empty() || dst.empty() || src.filename().empty()) {
            return false;
        }

        const bool srcInAssets = IsPathUnderDirectory(src, assetsRoot);
        const bool dstInAssets = PathsEqualCaseInsensitive(dst, assetsRoot) || IsPathUnderDirectory(dst, assetsRoot);
        if (!srcInAssets || !dstInAssets) {
            EngineCore::Log::Write(EngineCore::Log::Level::Warning,
                                   "Move source and destination must stay inside Assets directory.");
            return false;
        }

        std::error_code ec;
        if (!std::filesystem::exists(src, ec) || ec) {
            return false;
        }
        if (!std::filesystem::is_directory(dst, ec) || ec) {
            return false;
        }

        if (PathsEqualCaseInsensitive(src.parent_path(), dst)) {
            return false;
        }

        const bool isDirectory = srcIsDir || (std::filesystem::is_directory(src, ec) && !ec);
        if (isDirectory && (PathsEqualCaseInsensitive(src, dst) || IsPathUnderDirectory(dst, src))) {
            EngineCore::Log::Write(EngineCore::Log::Level::Warning,
                                   "Cannot move folder into itself or its subfolder: " + PathToUtf8(src));
            return false;
        }

        const std::filesystem::path dstPath = dst / src.filename();
        if (!IsPathUnderDirectory(dstPath, assetsRoot)) {
            EngineCore::Log::Write(EngineCore::Log::Level::Warning,
                                   "Move destination must stay inside Assets directory.");
            return false;
        }

        ec.clear();
        if (std::filesystem::exists(dstPath, ec)) {
            EngineCore::Log::Write(EngineCore::Log::Level::Warning,
                                   "Cannot move asset because an item with the same name already exists: " +
                                       PathToUtf8(dstPath));
            return false;
        }
        if (ec) {
            EngineCore::Log::Write(EngineCore::Log::Level::Warning,
                                   "Failed to check destination path '" + PathToUtf8(dstPath) + "': " + ec.message());
            return false;
        }

        std::filesystem::rename(src, dstPath, ec);
        if (ec) {
            EngineCore::Log::Write(EngineCore::Log::Level::Warning,
                                   "Failed to move asset '" + PathToUtf8(src) + "' to '" + PathToUtf8(dstPath) +
                                       "': " + ec.message());
            return false;
        }

        const std::string srcUtf8 = PathToUtf8(src);
        const std::string dstUtf8 = PathToUtf8(dstPath);
        EngineCore::Asset::NotifyMaterialMoved(srcUtf8, dstUtf8);
        if (m_Callbacks.onAssetMoved) {
            m_Callbacks.onAssetMoved(srcUtf8, dstUtf8);
        }
        UpdateOpenScenePathAfterMove(src, dstPath);

        std::filesystem::path updatedFolder;
        if (RebaseMovedPath(m_SelectedFolder, src, dstPath, updatedFolder)) {
            SetSelectedFolder(updatedFolder);
        }
        std::filesystem::path updatedItem;
        if (RebaseMovedPath(m_SelectedItemPath, src, dstPath, updatedItem)) {
            SetSelectedItem(updatedItem);
        }

        Refresh();
        return true;
    }

    bool ProjectWindowController::DrawItemContextMenu(const AssetItem& item, bool isPlaying) {
        if (!ImGui::BeginPopupContextItem("##ItemContext")) {
            return false;
        }

        const bool isDirectory = item.isDirectory;
        const std::string itemName = item.name;
        const std::filesystem::path itemPath = item.fullPath;
        bool rescanTriggered = false;

        if (isDirectory) {
            if (ImGui::MenuItem("Open")) {
                SetSelectedFolder(itemPath);
                SetSelectedItem({});
                m_NeedsRefresh = true;
                rescanTriggered = true;
            }
        } else if (EndsWithCaseInsensitive(itemName, ".scene.yaml")) {
            if (ImGui::MenuItem("Open Scene")) {
                if (m_Callbacks.onOpenScene) {
                    m_Callbacks.onOpenScene(PathToUtf8(itemPath));
                }
            }
            const std::filesystem::path scenesDir = PathFromUtf8(EngineCore::ResourcePath::ProjectScenesDir());
            if (IsPathUnderDirectory(itemPath, scenesDir)) {
                if (ImGui::MenuItem("Set as Startup Scene")) {
                    std::error_code ec;
                    const std::filesystem::path rel = std::filesystem::relative(itemPath, scenesDir, ec);
                    if (!ec && !rel.empty() && m_Callbacks.onSetStartupScene) {
                        m_Callbacks.onSetStartupScene(PathToUtf8(rel));
                    }
                }
            }
        } else if (IsTextScriptOrShaderAsset(itemName)) {
            if (ImGui::MenuItem("Open in External Editor")) {
                OpenWithDefaultEditor(itemPath);
            }
        }

        ImGui::Separator();

        if (ImGui::BeginMenu("Create")) {
            const std::filesystem::path createTarget = isDirectory ? itemPath : m_SelectedFolder;
            if (ImGui::MenuItem("Folder")) {
                OpenCreateModal(CreateAssetType::Folder, createTarget);
            }
            if (ImGui::MenuItem("Scene (.scene.yaml)")) {
                OpenCreateModal(CreateAssetType::Scene, createTarget);
            }
            if (ImGui::MenuItem("Material (.mat.yaml)")) {
                OpenCreateModal(CreateAssetType::Material, createTarget);
            }
            if (ImGui::MenuItem("Lua Script (.lua)")) {
                OpenCreateModal(CreateAssetType::LuaScript, createTarget);
            }
            if (ImGui::MenuItem("HLSL Shader (.hlsl)")) {
                OpenCreateModal(CreateAssetType::HlslShader, createTarget);
            }
            ImGui::EndMenu();
        }

        ImGui::Separator();

        ImGui::BeginDisabled(isPlaying);
        if (ImGui::MenuItem("Rename", "F2")) {
            OpenRenameModal(itemPath);
        }
        if (ImGui::MenuItem("Delete")) {
            OpenDeleteModal(itemPath);
        }
        ImGui::EndDisabled();
        if (isPlaying && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("Cannot rename or delete assets while playing.");
        }

        ImGui::Separator();
        if (ImGui::MenuItem("Show in Explorer")) {
            RevealInExplorer(itemPath, true);
        }

        ImGui::EndPopup();
        return rescanTriggered;
    }

    void ProjectWindowController::DrawEmptyContextMenu() {
        if (!ImGui::BeginPopupContextWindow("##EmptyContext", ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
            return;
        }

        if (ImGui::BeginMenu("Create")) {
            if (ImGui::MenuItem("Folder")) {
                OpenCreateModal(CreateAssetType::Folder);
            }
            if (ImGui::MenuItem("Scene (.scene.yaml)")) {
                OpenCreateModal(CreateAssetType::Scene);
            }
            if (ImGui::MenuItem("Material (.mat.yaml)")) {
                OpenCreateModal(CreateAssetType::Material);
            }
            if (ImGui::MenuItem("Lua Script (.lua)")) {
                OpenCreateModal(CreateAssetType::LuaScript);
            }
            if (ImGui::MenuItem("HLSL Shader (.hlsl)")) {
                OpenCreateModal(CreateAssetType::HlslShader);
            }
            ImGui::EndMenu();
        }

        if (ImGui::MenuItem("Show in Explorer")) {
            RevealInExplorer(m_SelectedFolder, false);
        }
        if (ImGui::MenuItem("Refresh")) {
            Refresh();
        }

        ImGui::EndPopup();
    }

    void ProjectWindowController::OpenCreateModal(CreateAssetType type, const std::filesystem::path& targetDir) {
        m_PendingCreateType = type;
        m_CreateTargetFolder = targetDir.empty() ? m_SelectedFolder : targetDir;
        m_ModalError.clear();
        std::string defaultName = "NewItem";
        switch (type) {
        case CreateAssetType::Folder: defaultName = "NewFolder"; break;
        case CreateAssetType::Scene: defaultName = "NewScene"; break;
        case CreateAssetType::Material: defaultName = "NewMaterial"; break;
        case CreateAssetType::LuaScript: defaultName = "NewScript"; break;
        case CreateAssetType::HlslShader: defaultName = "NewShader"; break;
        default: break;
        }
        snprintf(m_ModalInputBuf, sizeof(m_ModalInputBuf), "%s", defaultName.c_str());
        m_OpenCreatePopup = true;
    }

    void ProjectWindowController::OpenRenameModal(const std::filesystem::path& targetPath) {
        m_ModalTargetPath = targetPath;
        m_ModalError.clear();
        const std::string currentName = PathToUtf8(targetPath.filename());
        std::error_code ec;
        if (!std::filesystem::is_directory(targetPath, ec)) {
            m_RenameExtension = DetectPreservedExtension(currentName);
        } else {
            m_RenameExtension.clear();
        }
        const std::string initialInput = m_RenameExtension.empty()
            ? currentName
            : StripExtensionCaseInsensitive(currentName, m_RenameExtension);
        snprintf(m_ModalInputBuf, sizeof(m_ModalInputBuf), "%s", initialInput.c_str());
        m_OpenRenamePopup = true;
    }

    void ProjectWindowController::OpenDeleteModal(const std::filesystem::path& targetPath) {
        m_ModalTargetPath = targetPath;
        m_ModalError.clear();
        m_OpenDeletePopup = true;
    }

    void ProjectWindowController::DrawModals() {
        const std::filesystem::path assetsRoot = GetAssetsRoot();

        // --- Create Modal ---
        if (m_OpenCreatePopup) {
            ImGui::OpenPopup("Create Asset");
            m_OpenCreatePopup = false;
        }
        if (ImGui::BeginPopupModal("Create Asset", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            const char* typeLabel = "Item";
            switch (m_PendingCreateType) {
            case CreateAssetType::Folder: typeLabel = "Folder Name"; break;
            case CreateAssetType::Scene: typeLabel = "Scene Name"; break;
            case CreateAssetType::Material: typeLabel = "Material Name"; break;
            case CreateAssetType::LuaScript: typeLabel = "Script Name"; break;
            case CreateAssetType::HlslShader: typeLabel = "Shader Name"; break;
            default: break;
            }

            ImGui::Text("%s:", typeLabel);
            ImGui::InputText("##CreateName", m_ModalInputBuf, sizeof(m_ModalInputBuf));

            std::string rawInput = m_ModalInputBuf;
            std::string stem = rawInput;
            std::string finalName = rawInput;
            if (m_PendingCreateType == CreateAssetType::Scene) {
                stem = StripExtensionCaseInsensitive(rawInput, ".scene.yaml");
                stem = StripExtensionCaseInsensitive(stem, ".yaml");
                finalName = stem + ".scene.yaml";
            } else if (m_PendingCreateType == CreateAssetType::Material) {
                stem = StripExtensionCaseInsensitive(rawInput, ".mat.yaml");
                stem = StripExtensionCaseInsensitive(stem, ".yaml");
                finalName = stem + ".mat.yaml";
            } else if (m_PendingCreateType == CreateAssetType::LuaScript) {
                stem = StripExtensionCaseInsensitive(rawInput, ".lua");
                finalName = stem + ".lua";
            } else if (m_PendingCreateType == CreateAssetType::HlslShader) {
                stem = StripExtensionCaseInsensitive(rawInput, ".hlsl");
                finalName = stem + ".hlsl";
            }

            std::string validationError;
            bool isValid = ValidateFileName(stem, &validationError) && ValidateFileName(finalName, &validationError);
            const std::filesystem::path createBaseDir = m_CreateTargetFolder.empty() ? m_SelectedFolder : m_CreateTargetFolder;
            const std::filesystem::path targetPath = createBaseDir / PathFromUtf8(finalName);

            if (isValid && !IsPathUnderDirectory(targetPath, assetsRoot)) {
                isValid = false;
                validationError = "Target path must stay inside Assets directory.";
            }
            if (isValid) {
                std::error_code ec;
                if (std::filesystem::exists(targetPath, ec)) {
                    isValid = false;
                    validationError = "An item with this name already exists.";
                }
            }

            if (m_PendingCreateType == CreateAssetType::LuaScript && isValid) {
                ImGui::TextDisabled("Lua Class: %s", SanitizeLuaIdentifier(stem).c_str());
            } else if (m_PendingCreateType != CreateAssetType::Folder && isValid) {
                ImGui::TextDisabled("File: %s", finalName.c_str());
            }

            if (!isValid && !validationError.empty()) {
                ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "%s", validationError.c_str());
            }
            if (!m_ModalError.empty()) {
                ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "%s", m_ModalError.c_str());
            }

            ImGui::BeginDisabled(!isValid);
            if (ImGui::Button("Create", ImVec2(100.0f, 0.0f))) {
                bool ok = false;
                std::string err;
                if (m_PendingCreateType == CreateAssetType::Folder) {
                    std::error_code ec;
                    ok = std::filesystem::create_directory(targetPath, ec) && !ec;
                    if (!ok) {
                        err = "Failed to create folder.";
                    }
                } else if (m_PendingCreateType == CreateAssetType::Scene) {
                    ok = WriteTextFile(targetPath, BuildDefaultSceneYaml(stem), &err);
                } else if (m_PendingCreateType == CreateAssetType::Material) {
                    ok = WriteTextFile(targetPath, "version: 1\nshader: Geometry.hlsl\n", &err);
                } else if (m_PendingCreateType == CreateAssetType::LuaScript) {
                    ok = WriteTextFile(targetPath, BuildLuaScriptTemplate(stem), &err);
                } else if (m_PendingCreateType == CreateAssetType::HlslShader) {
                    ok = WriteTextFile(targetPath, BuildHlslShaderTemplate(), &err);
                }

                if (ok) {
                    SetSelectedItem(targetPath);
                    if (m_PendingCreateType == CreateAssetType::Material) {
                        if (auto* objectManager = EngineCore::Manager::ObjectManager::GetInstance()) {
                            objectManager->SelectObject(nullptr);
                        }
                        if (m_Callbacks.onAssetSelected) {
                            m_Callbacks.onAssetSelected(PathToUtf8(targetPath));
                        }
                    }
                    Refresh();
                    ImGui::CloseCurrentPopup();
                } else {
                    m_ModalError = err;
                }
            }
            ImGui::EndDisabled();

            ImGui::SameLine();
            if (ImGui::Button("Cancel", ImVec2(100.0f, 0.0f))) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }

        // --- Rename Modal ---
        if (m_OpenRenamePopup) {
            ImGui::OpenPopup("Rename Asset");
            m_OpenRenamePopup = false;
        }
        if (ImGui::BeginPopupModal("Rename Asset", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text("New Name:");
            ImGui::InputText("##RenameName", m_ModalInputBuf, sizeof(m_ModalInputBuf));

            const std::string rawNewName = m_ModalInputBuf;
            const std::string stem = m_RenameExtension.empty()
                ? rawNewName
                : StripExtensionCaseInsensitive(rawNewName, m_RenameExtension);
            const std::string newName = m_RenameExtension.empty()
                ? rawNewName
                : (stem + m_RenameExtension);
            const std::filesystem::path newPath = m_ModalTargetPath.parent_path() / PathFromUtf8(newName);

            std::string validationError;
            bool isValid = ValidateFileName(stem, &validationError) && ValidateFileName(newName, &validationError);
            if (!m_RenameExtension.empty() && isValid) {
                ImGui::TextDisabled("File: %s", newName.c_str());
            }
            if (isValid && (!IsPathUnderDirectory(m_ModalTargetPath, assetsRoot) || !IsPathUnderDirectory(newPath, assetsRoot))) {
                isValid = false;
                validationError = "Target path must stay inside Assets directory.";
            }
            if (isValid) {
                const std::string oldLower = ToLowerAscii(PathToUtf8(m_ModalTargetPath.filename()));
                const std::string newLower = ToLowerAscii(newName);
                std::error_code ec;
                if (oldLower != newLower && std::filesystem::exists(newPath, ec)) {
                    isValid = false;
                    validationError = "An item with this name already exists.";
                }
            }

            if (!isValid && !validationError.empty()) {
                ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "%s", validationError.c_str());
            }
            if (!m_ModalError.empty()) {
                ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "%s", m_ModalError.c_str());
            }

            ImGui::BeginDisabled(!isValid);
            if (ImGui::Button("Rename", ImVec2(100.0f, 0.0f))) {
                std::error_code ec;
                std::filesystem::rename(m_ModalTargetPath, newPath, ec);
                if (!ec) {
                    const std::string oldUtf8 = PathToUtf8(m_ModalTargetPath);
                    const std::string newUtf8 = PathToUtf8(newPath);
                    EngineCore::Asset::NotifyMaterialMoved(oldUtf8, newUtf8);
                    if (m_Callbacks.onAssetMoved) {
                        m_Callbacks.onAssetMoved(oldUtf8, newUtf8);
                    }
                    UpdateOpenScenePathAfterMove(m_ModalTargetPath, newPath);
                    std::filesystem::path updatedFolder;
                    if (RebaseMovedPath(m_SelectedFolder, m_ModalTargetPath, newPath, updatedFolder)) {
                        SetSelectedFolder(updatedFolder);
                    }
                    SetSelectedItem(newPath);
                    Refresh();
                    ImGui::CloseCurrentPopup();
                } else {
                    m_ModalError = "Failed to rename: " + ec.message();
                }
            }
            ImGui::EndDisabled();

            ImGui::SameLine();
            if (ImGui::Button("Cancel", ImVec2(100.0f, 0.0f))) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }

        // --- Delete Confirmation Modal ---
        if (m_OpenDeletePopup) {
            ImGui::OpenPopup("Delete Asset");
            m_OpenDeletePopup = false;
        }
        if (ImGui::BeginPopupModal("Delete Asset", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            const std::string targetName = PathToUtf8(m_ModalTargetPath.filename());
            ImGui::Text("Move '%s' to the Recycle Bin?", targetName.c_str());

            if (!m_ModalError.empty()) {
                ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "%s", m_ModalError.c_str());
            }

            if (ImGui::Button("Delete", ImVec2(100.0f, 0.0f))) {
                if (!IsPathUnderDirectory(m_ModalTargetPath, assetsRoot)) {
                    m_ModalError = "Target path must stay inside Assets directory.";
                } else {
                    auto* sceneMgr = EngineCore::Scene::SceneManager::GetInstance();
                    const std::string openSceneStr = sceneMgr ? sceneMgr->GetCurrentScenePath() : "";
                    const std::filesystem::path openScenePath = openSceneStr.empty() ? std::filesystem::path{} : PathFromUtf8(openSceneStr);
                    const bool affectsOpenScene = !openScenePath.empty() &&
                        (PathsEqualCaseInsensitive(openScenePath, m_ModalTargetPath) || IsPathUnderDirectory(openScenePath, m_ModalTargetPath));

                    std::string err;
                    if (MoveToRecycleBin(m_ModalTargetPath, &err)) {
                        const std::string deletedUtf8 = PathToUtf8(m_ModalTargetPath);
                        EngineCore::Asset::NotifyMaterialDeleted(deletedUtf8);
                        if (m_Callbacks.onAssetDeleted) {
                            m_Callbacks.onAssetDeleted(deletedUtf8);
                        }
                        if (affectsOpenScene && sceneMgr) {
                            sceneMgr->SetCurrentScenePath("");
                            sceneMgr->MarkDirty();
                            if (m_Callbacks.onActiveSceneChanged) {
                                m_Callbacks.onActiveSceneChanged();
                            }
                        }
                        if (PathsEqualCaseInsensitive(m_SelectedFolder, m_ModalTargetPath) ||
                            IsPathUnderDirectory(m_SelectedFolder, m_ModalTargetPath)) {
                            SetSelectedFolder(assetsRoot);
                        }
                        if (PathsEqualCaseInsensitive(m_SelectedItemPath, m_ModalTargetPath) ||
                            IsPathUnderDirectory(m_SelectedItemPath, m_ModalTargetPath)) {
                            SetSelectedItem({});
                        }
                        Refresh();
                        ImGui::CloseCurrentPopup();
                    } else {
                        m_ModalError = err;
                    }
                }
            }

            ImGui::SameLine();
            if (ImGui::Button("Cancel", ImVec2(100.0f, 0.0f))) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }

} // namespace GUIController::Window
