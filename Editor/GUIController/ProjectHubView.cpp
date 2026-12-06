#include "ProjectHubView.h"

#include "Editor/Utility/FileOperations.h"
#include "Editor/Utility/FilePicker.h"
#include "ThirdParty/ImGui/Code/imgui.h"

#include <ShlObj.h>
#include <cstdio>
#include <cstring>

namespace Editor {

    void ProjectHubView::RefreshRecentProjects() {
        const auto entries = ProjectManager::LoadRecentProjects();
        m_RecentEntries.clear();
        m_RecentEntries.reserve(entries.size());

        std::error_code ec;
        for (const auto& entry : entries) {
            RecentEntryView view;
            view.entry = entry;
            const std::filesystem::path rootPath = FileOperations::PathFromUtf8(entry.path);
            const std::filesystem::path configPath = ProjectManager::GetProjectConfigFilePath(rootPath);
            view.exists = std::filesystem::is_directory(rootPath, ec) &&
                          std::filesystem::is_regular_file(configPath, ec);
            m_RecentEntries.push_back(std::move(view));
        }
        m_HasLoadedRecent = true;
    }

    void ProjectHubView::ShowError(const std::string& message) {
        m_ErrorMessage = message;
        m_OpenErrorPopup = true;
    }

    void ProjectHubView::InitializeDefaultLocation() {
        if (m_LocationInitialized) {
            return;
        }
        m_LocationInitialized = true;

        std::filesystem::path defaultDir;
        PWSTR docsPath = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &docsPath)) && docsPath) {
            defaultDir = std::filesystem::path(docsPath) / "AsteroidProjects";
            CoTaskMemFree(docsPath);
        } else {
            std::error_code ec;
            defaultDir = std::filesystem::current_path(ec);
        }

        const std::string utf8 = FileOperations::PathToUtf8(defaultDir);
        std::snprintf(m_NewProjectLocation, sizeof(m_NewProjectLocation), "%s", utf8.c_str());
    }

    void ProjectHubView::Draw(HWND ownerWindow, const OpenProjectCallback& onOpenProject) {
        if (!m_HasLoadedRecent) {
            RefreshRecentProjects();
        }

        ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->WorkPos);
        ImGui::SetNextWindowSize(viewport->WorkSize);
        ImGui::SetNextWindowViewport(viewport->ID);

        constexpr ImGuiWindowFlags kHubWindowFlags =
            ImGuiWindowFlags_NoTitleBar |
            ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoBringToFrontOnFocus |
            ImGuiWindowFlags_NoNavFocus |
            ImGuiWindowFlags_NoDocking;

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16.0f, 16.0f));
        ImGui::Begin("Project Hub", nullptr, kHubWindowFlags);
        ImGui::PopStyleVar();

        constexpr float kSidebarWidth = 220.0f;
        ImGui::BeginChild("HubSidebar", ImVec2(kSidebarWidth, 0.0f), true);
        DrawSidebar(ownerWindow, onOpenProject);
        ImGui::EndChild();

        ImGui::SameLine();

        ImGui::BeginChild("HubMainArea", ImVec2(0.0f, 0.0f), true);
        DrawRecentProjectsTable(onOpenProject);
        ImGui::EndChild();

        DrawNewProjectModal(ownerWindow, onOpenProject);
        DrawMissingProjectModal();
        DrawErrorModal();

        ImGui::End();
    }

    void ProjectHubView::DrawSidebar(HWND ownerWindow, const OpenProjectCallback& onOpenProject) {
        ImGui::TextUnformatted("Asteroid Engine");
        ImGui::TextDisabled("Project Hub");
        ImGui::Separator();
        ImGui::Spacing();

        ImGui::Selectable("Projects", true);
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        const float buttonWidth = ImGui::GetContentRegionAvail().x;
        if (ImGui::Button("New Project", ImVec2(buttonWidth, 32.0f))) {
            InitializeDefaultLocation();
            std::snprintf(m_NewProjectName, sizeof(m_NewProjectName), "%s", "MyGame");
            m_NewProjectError.clear();
            m_OpenNewProjectPopup = true;
        }

        ImGui::Spacing();
        if (ImGui::Button("Open Existing...", ImVec2(buttonWidth, 32.0f))) {
            const std::string selectedDir = OpenFolderDialog(nullptr, ownerWindow);
            if (!selectedDir.empty()) {
                const std::filesystem::path rootPath = FileOperations::PathFromUtf8(selectedDir);
                const std::filesystem::path configPath = ProjectManager::GetProjectConfigFilePath(rootPath);
                std::error_code ec;
                if (!std::filesystem::is_regular_file(configPath, ec)) {
                    ShowError("No valid Asteroid project found (missing project.asteroid.yaml) in:\n" + selectedDir);
                } else if (onOpenProject) {
                    onOpenProject(rootPath);
                }
            }
        }
    }

    void ProjectHubView::DrawRecentProjectsTable(const OpenProjectCallback& onOpenProject) {
        ImGui::TextUnformatted("Recent Projects");
        ImGui::SameLine();
        if (ImGui::SmallButton("Refresh")) {
            RefreshRecentProjects();
        }
        ImGui::Separator();
        ImGui::Spacing();

        if (m_RecentEntries.empty()) {
            ImGui::TextDisabled("No recent projects. Create a new project or open an existing one.");
            return;
        }

        constexpr ImGuiTableFlags kTableFlags =
            ImGuiTableFlags_BordersInnerH |
            ImGuiTableFlags_RowBg |
            ImGuiTableFlags_Resizable |
            ImGuiTableFlags_ScrollY;

        if (ImGui::BeginTable("RecentProjectsTable", 4, kTableFlags)) {
            ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 0.25f);
            ImGui::TableSetupColumn("Path", ImGuiTableColumnFlags_WidthStretch, 0.40f);
            ImGui::TableSetupColumn("Last Opened", ImGuiTableColumnFlags_WidthStretch, 0.20f);
            ImGui::TableSetupColumn("Actions", ImGuiTableColumnFlags_WidthFixed, 130.0f);
            ImGui::TableHeadersRow();

            std::string pathToRemove;
            std::filesystem::path pathToOpen;
            bool requestOpen = false;
            std::string missingPathToPrompt;

            for (size_t i = 0; i < m_RecentEntries.size(); ++i) {
                const auto& item = m_RecentEntries[i];
                ImGui::PushID(static_cast<int>(i));
                ImGui::TableNextRow();

                ImGui::TableSetColumnIndex(0);
                const std::string displayName = item.exists
                    ? item.entry.name
                    : (item.entry.name + " (Missing)");

                if (!item.exists) {
                    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                }

                // SpanAllColumns only for double-click detection on first column
                ImGui::Selectable(
                    displayName.c_str(),
                    false,
                    ImGuiSelectableFlags_AllowDoubleClick);
                if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    if (item.exists) {
                        pathToOpen = FileOperations::PathFromUtf8(item.entry.path);
                        requestOpen = true;
                    } else {
                        missingPathToPrompt = item.entry.path;
                    }
                }

                ImGui::TableSetColumnIndex(1);
                ImGui::TextUnformatted(item.entry.path.c_str());

                ImGui::TableSetColumnIndex(2);
                ImGui::TextUnformatted(item.entry.lastOpened.c_str());

                if (!item.exists) {
                    ImGui::PopStyleColor();
                }

                ImGui::TableSetColumnIndex(3);
                if (ImGui::SmallButton("Open")) {
                    if (item.exists) {
                        pathToOpen = FileOperations::PathFromUtf8(item.entry.path);
                        requestOpen = true;
                    } else {
                        missingPathToPrompt = item.entry.path;
                    }
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Remove")) {
                    pathToRemove = item.entry.path;
                }

                ImGui::PopID();
            }

            ImGui::EndTable();

            if (!pathToRemove.empty()) {
                ProjectManager::RemoveRecentProject(FileOperations::PathFromUtf8(pathToRemove));
                RefreshRecentProjects();
            } else if (!missingPathToPrompt.empty()) {
                m_MissingProjectPath = missingPathToPrompt;
                m_OpenMissingPopup = true;
            } else if (requestOpen && onOpenProject) {
                onOpenProject(pathToOpen);
            }
        }
    }

    void ProjectHubView::DrawNewProjectModal(HWND ownerWindow, const OpenProjectCallback& onOpenProject) {
        if (m_OpenNewProjectPopup) {
            ImGui::OpenPopup("New Project");
            m_OpenNewProjectPopup = false;
        }

        ImVec2 center = ImGui::GetMainViewport()->GetCenter();
        ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(520.0f, 0.0f), ImGuiCond_Appearing);

        if (!ImGui::BeginPopupModal("New Project", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            return;
        }

        ImGui::TextUnformatted("Project Name");
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputText("##NewProjectName", m_NewProjectName, sizeof(m_NewProjectName));

        ImGui::Spacing();
        ImGui::TextUnformatted("Location");
        const float browseWidth = 90.0f;
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - browseWidth - ImGui::GetStyle().ItemSpacing.x);
        ImGui::InputText("##NewProjectLocation", m_NewProjectLocation, sizeof(m_NewProjectLocation));
        ImGui::SameLine();
        if (ImGui::Button("Browse...", ImVec2(browseWidth, 0.0f))) {
            const std::string chosen = OpenFolderDialog(
                FileOperations::Utf8ToWide(m_NewProjectLocation).c_str(),
                ownerWindow);
            if (!chosen.empty()) {
                std::snprintf(m_NewProjectLocation, sizeof(m_NewProjectLocation), "%s", chosen.c_str());
            }
        }

        // Validate inputs
        std::string validationError;
        const std::string projectNameStr(m_NewProjectName);
        const std::string locationStr(m_NewProjectLocation);

        if (!FileOperations::ValidateFileName(projectNameStr, &validationError)) {
            // validationError populated
        } else if (locationStr.empty()) {
            validationError = "Location cannot be empty.";
        }

        const std::filesystem::path locationPath = FileOperations::PathFromUtf8(locationStr);
        const std::filesystem::path targetPath = locationPath / FileOperations::PathFromUtf8(projectNameStr);
        const std::string targetUtf8 = FileOperations::PathToUtf8(targetPath);

        if (validationError.empty()) {
            std::error_code ec;
            if (std::filesystem::exists(targetPath, ec)) {
                if (!std::filesystem::is_directory(targetPath, ec)) {
                    validationError = "A file with this name already exists at the target location.";
                } else if (!std::filesystem::is_empty(targetPath, ec)) {
                    validationError = "Target directory already exists and is not empty.";
                }
            }
        }

        ImGui::Spacing();
        ImGui::TextDisabled("Project Path: %s", targetUtf8.c_str());

        if (!validationError.empty()) {
            ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "%s", validationError.c_str());
        } else if (!m_NewProjectError.empty()) {
            ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "%s", m_NewProjectError.c_str());
        }

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        const bool canCreate = validationError.empty();
        ImGui::BeginDisabled(!canCreate);
        if (ImGui::Button("Create", ImVec2(120.0f, 0.0f))) {
            std::filesystem::path createdRoot;
            std::string createError;
            if (ProjectManager::CreateProject(locationPath, projectNameStr, &createdRoot, &createError)) {
                m_NewProjectError.clear();
                ImGui::CloseCurrentPopup();
                if (onOpenProject) {
                    onOpenProject(createdRoot);
                }
            } else {
                m_NewProjectError = createError.empty() ? "Failed to create project." : createError;
            }
        }
        ImGui::EndDisabled();

        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(120.0f, 0.0f))) {
            m_NewProjectError.clear();
            ImGui::CloseCurrentPopup();
        }

        ImGui::EndPopup();
    }

    void ProjectHubView::DrawMissingProjectModal() {
        if (m_OpenMissingPopup) {
            ImGui::OpenPopup("Project Not Found");
            m_OpenMissingPopup = false;
        }

        ImVec2 center = ImGui::GetMainViewport()->GetCenter();
        ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));

        if (!ImGui::BeginPopupModal("Project Not Found", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            return;
        }

        ImGui::TextUnformatted("The project folder or project.asteroid.yaml could not be found:");
        ImGui::Spacing();
        ImGui::TextDisabled("%s", m_MissingProjectPath.c_str());
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        if (ImGui::Button("Remove from List", ImVec2(150.0f, 0.0f))) {
            ProjectManager::RemoveRecentProject(FileOperations::PathFromUtf8(m_MissingProjectPath));
            RefreshRecentProjects();
            m_MissingProjectPath.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(120.0f, 0.0f))) {
            m_MissingProjectPath.clear();
            ImGui::CloseCurrentPopup();
        }

        ImGui::EndPopup();
    }

    void ProjectHubView::DrawErrorModal() {
        if (m_OpenErrorPopup) {
            ImGui::OpenPopup("Project Error");
            m_OpenErrorPopup = false;
        }

        ImVec2 center = ImGui::GetMainViewport()->GetCenter();
        ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));

        if (!ImGui::BeginPopupModal("Project Error", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            return;
        }

        ImGui::TextWrapped("%s", m_ErrorMessage.c_str());
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        if (ImGui::Button("OK", ImVec2(120.0f, 0.0f))) {
            m_ErrorMessage.clear();
            ImGui::CloseCurrentPopup();
        }

        ImGui::EndPopup();
    }

} // namespace Editor
