#pragma once

#include "Editor/Project/ProjectManager.h"

#include <Windows.h>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace Editor {

    class ProjectHubView {
    public:
        using OpenProjectCallback = std::function<void(const std::filesystem::path& projectRoot)>;

        void RefreshRecentProjects();
        void ShowError(const std::string& message);
        void Draw(HWND ownerWindow, const OpenProjectCallback& onOpenProject);

    private:
        struct RecentEntryView {
            RecentProjectEntry entry;
            bool exists = false;
        };

        void DrawSidebar(HWND ownerWindow, const OpenProjectCallback& onOpenProject);
        void DrawRecentProjectsTable(const OpenProjectCallback& onOpenProject);
        void DrawNewProjectModal(HWND ownerWindow, const OpenProjectCallback& onOpenProject);
        void DrawMissingProjectModal();
        void DrawErrorModal();

        void InitializeDefaultLocation();

        std::vector<RecentEntryView> m_RecentEntries;
        bool m_HasLoadedRecent = false;

        // New Project modal state
        bool m_OpenNewProjectPopup = false;
        char m_NewProjectName[256] = "MyGame";
        char m_NewProjectLocation[512] = {};
        bool m_LocationInitialized = false;
        std::string m_NewProjectError;

        // Missing Project modal state
        bool m_OpenMissingPopup = false;
        std::string m_MissingProjectPath;

        // Generic Error modal state
        bool m_OpenErrorPopup = false;
        std::string m_ErrorMessage;
    };

} // namespace Editor
