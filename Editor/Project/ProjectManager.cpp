#include "Editor/Project/ProjectManager.h"

#include <Windows.h>
#include <KnownFolders.h>
#include <ShlObj.h>

#include <algorithm>
#include <cctype>
#include <ctime>
#include <fstream>
#include <sstream>
#include <string_view>

#include <yaml-cpp/yaml.h>

#include "Editor/Utility/FileOperations.h"
#include "Engine/Source/Utility/ResourcePath.h"

namespace Editor {

    namespace {
        void SetError(std::string* outError, const std::string& message) {
            if (outError) {
                *outError = message;
            }
        }

        std::string ToLowerAscii(std::string value) {
            std::transform(value.begin(), value.end(), value.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return value;
        }

        std::string StripTrailingSlashes(std::string path) {
            while (path.size() > 1 && (path.back() == '/' || path.back() == '\\')) {
                // "C:/" のドライブ末尾は残す
                if (path.size() == 3 && path[1] == ':') {
                    break;
                }
                path.pop_back();
            }
            return path;
        }

        std::string EscapeJsonString(std::string_view input) {
            std::string out;
            out.reserve(input.size());
            for (const unsigned char ch : input) {
                switch (ch) {
                case '\"': out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\b': out += "\\b"; break;
                case '\f': out += "\\f"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:
                    if (ch < 0x20) {
                        char buf[8]{};
                        snprintf(buf, sizeof(buf), "\\u%04x", ch);
                        out += buf;
                    } else {
                        out.push_back(static_cast<char>(ch));
                    }
                    break;
                }
            }
            return out;
        }

        std::string GetCurrentIso8601Timestamp() {
            const std::time_t now = std::time(nullptr);
            std::tm localTm{};
            localtime_s(&localTm, &now);
            char buffer[32]{};
            std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%S", &localTm);
            return std::string(buffer);
        }

        bool WriteTextFileUtf8(const std::filesystem::path& filePath, const std::string& content, std::string* outError) {
            std::filesystem::path tmpPath = filePath;
            tmpPath += L".tmp";

            {
                std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
                if (!ofs.is_open()) {
                    SetError(outError, "Failed to open temporary file for writing: " + FileOperations::PathToUtf8(tmpPath));
                    return false;
                }
                ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
                ofs.flush();
                if (!ofs.good()) {
                    ofs.close();
                    std::error_code rmEc;
                    std::filesystem::remove(tmpPath, rmEc);
                    SetError(outError, "Failed to write file: " + FileOperations::PathToUtf8(filePath));
                    return false;
                }
            }

            std::error_code ec;
            std::filesystem::rename(tmpPath, filePath, ec);
            if (ec) {
                std::error_code rmEc;
                std::filesystem::remove(tmpPath, rmEc);
                SetError(outError, "Failed to replace target file: " + FileOperations::PathToUtf8(filePath));
                return false;
            }
            return true;
        }

        std::string BuildLuarcJson(const std::string& engineRootUtf8) {
            std::filesystem::path scriptTypesPath = FileOperations::PathFromUtf8(engineRootUtf8) / "Engine" / "ScriptTypes";
            std::error_code ec;
            const std::filesystem::path canonical = std::filesystem::weakly_canonical(scriptTypesPath, ec);
            if (!ec && !canonical.empty()) {
                scriptTypesPath = canonical;
            }
            const std::string scriptTypesUtf8 = StripTrailingSlashes(FileOperations::PathToUtf8(scriptTypesPath));

            std::ostringstream oss;
            oss << "{\n"
                << "  \"$schema\": \"https://raw.githubusercontent.com/LuaLS/vscode-lua/master/setting/schema.json\",\n"
                << "  \"runtime.version\": \"Lua 5.4\",\n"
                << "  \"runtime.builtin\": {\n"
                << "    \"io\": \"disable\",\n"
                << "    \"os\": \"disable\",\n"
                << "    \"package\": \"disable\",\n"
                << "    \"debug\": \"disable\"\n"
                << "  },\n"
                << "  \"workspace.library\": [\n"
                << "    \"" << EscapeJsonString(scriptTypesUtf8) << "\"\n"
                << "  ],\n"
                << "  \"workspace.checkThirdParty\": false\n"
                << "}\n";
            return oss.str();
        }
    } // namespace

    std::string ProjectManager::ResolveEngineRoot() {
        std::wstring buffer(4096, L'\0');
        const DWORD len = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        std::error_code ec;

        if (len > 0 && len < buffer.size()) {
            const std::filesystem::path exePath(buffer.substr(0, len));
            std::filesystem::path current = exePath.parent_path();
            while (!current.empty()) {
                if (std::filesystem::is_directory(current / L"Engine" / L"Shader", ec)) {
                    return StripTrailingSlashes(FileOperations::PathToUtf8(current));
                }
                const std::filesystem::path parent = current.parent_path();
                if (parent == current) {
                    break;
                }
                current = parent;
            }
        }

        const std::filesystem::path cwd = std::filesystem::current_path(ec);
        if (!ec && !cwd.empty()) {
            return StripTrailingSlashes(FileOperations::PathToUtf8(cwd));
        }
        return ".";
    }

    std::filesystem::path ProjectManager::GetProjectConfigFilePath(const std::filesystem::path& projectRoot) {
        return projectRoot / kProjectConfigFileName;
    }

    std::filesystem::path ProjectManager::GetRecentProjectsFilePath() {
        PWSTR appDataPath = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appDataPath)) && appDataPath) {
            std::filesystem::path result(appDataPath);
            CoTaskMemFree(appDataPath);
            return result / L"AsteroidEngine" / L"recent_projects.yaml";
        }
        if (appDataPath) {
            CoTaskMemFree(appDataPath);
        }
        return std::filesystem::path("AsteroidEngine") / "recent_projects.yaml";
    }

    std::string ProjectManager::NormalizeProjectPath(const std::filesystem::path& projectRoot) {
        std::error_code ec;
        std::filesystem::path normalized = std::filesystem::weakly_canonical(projectRoot, ec);
        if (ec || normalized.empty()) {
            normalized = std::filesystem::absolute(projectRoot, ec);
            if (ec || normalized.empty()) {
                normalized = projectRoot;
            }
        }
        return StripTrailingSlashes(FileOperations::PathToUtf8(normalized));
    }

    bool ProjectManager::CreateProject(
        const std::filesystem::path& parentDir,
        const std::string& projectName,
        std::filesystem::path* outProjectRoot,
        std::string* outError)
    {
        if (!FileOperations::ValidateFileName(projectName, outError)) {
            return false;
        }

        if (parentDir.empty()) {
            SetError(outError, "Parent directory cannot be empty.");
            return false;
        }

        std::error_code ec;
        if (!std::filesystem::is_directory(parentDir, ec) || ec) {
            SetError(outError, "Parent directory does not exist: " + FileOperations::PathToUtf8(parentDir));
            return false;
        }

        const std::filesystem::path projectRoot = parentDir / FileOperations::PathFromUtf8(projectName);
        const bool existedBefore = std::filesystem::exists(projectRoot, ec);
        if (ec) {
            SetError(outError, "Failed to inspect target directory.");
            return false;
        }
        if (existedBefore) {
            if (!std::filesystem::is_directory(projectRoot, ec) || ec) {
                SetError(outError, "A file with the same name already exists at the target location.");
                return false;
            }
            if (!std::filesystem::is_empty(projectRoot, ec) || ec) {
                SetError(outError, "Target project directory already exists and is not empty.");
                return false;
            }
        }

        auto rollbackCreated = [&projectRoot, existedBefore]() {
            std::error_code rbEc;
            if (!existedBefore) {
                std::filesystem::remove_all(projectRoot, rbEc);
            } else {
                std::filesystem::remove_all(projectRoot / "Assets", rbEc);
                std::filesystem::remove_all(projectRoot / "Settings", rbEc);
                std::filesystem::remove(GetProjectConfigFilePath(projectRoot), rbEc);
                std::filesystem::remove(projectRoot / ".luarc.json", rbEc);
            }
        };

        // プロジェクト標準フォルダ構成を生成
        const std::filesystem::path dirsToCreate[] = {
            projectRoot,
            projectRoot / "Assets" / "Scenes",
            projectRoot / "Assets" / "Scripts",
            projectRoot / "Assets" / "Shaders",
            projectRoot / "Assets" / "Models",
            projectRoot / "Assets" / "Textures",
            projectRoot / "Settings"
        };

        for (const auto& dir : dirsToCreate) {
            std::filesystem::create_directories(dir, ec);
            if (ec) {
                rollbackCreated();
                SetError(outError, "Failed to create directory: " + FileOperations::PathToUtf8(dir));
                return false;
            }
        }

        ProjectConfig config;
        config.schemaVersion = kCurrentSchemaVersion;
        config.name = projectName;
        config.startupScene = "Main.scene.yaml";
        if (!SaveProjectConfig(projectRoot, config, outError)) {
            rollbackCreated();
            return false;
        }

        std::string engineRoot = EngineCore::ResourcePath::GetEngineRoot();
        if (engineRoot.empty()) {
            engineRoot = ResolveEngineRoot();
        }
        if (!WriteTextFileUtf8(projectRoot / ".luarc.json", BuildLuarcJson(engineRoot), outError)) {
            rollbackCreated();
            return false;
        }

        if (!WriteTextFileUtf8(
                projectRoot / "Assets" / "Scenes" / "Main.scene.yaml",
                FileOperations::BuildDefaultSceneYaml("Main"),
                outError)) {
            rollbackCreated();
            return false;
        }

        if (outProjectRoot) {
            const std::filesystem::path canonical = std::filesystem::weakly_canonical(projectRoot, ec);
            *outProjectRoot = (!ec && !canonical.empty()) ? canonical : projectRoot;
        }
        return true;
    }

    bool ProjectManager::LoadProjectConfig(
        const std::filesystem::path& projectRoot,
        ProjectConfig& outConfig,
        std::string* outError)
    {
        const std::filesystem::path configPath = GetProjectConfigFilePath(projectRoot);
        std::error_code ec;
        if (!std::filesystem::is_regular_file(configPath, ec) || ec) {
            SetError(outError, "Project config file not found: " + FileOperations::PathToUtf8(configPath));
            return false;
        }

        try {
            std::ifstream ifs(configPath, std::ios::binary);
            if (!ifs.is_open()) {
                SetError(outError, "Failed to open project config file: " + FileOperations::PathToUtf8(configPath));
                return false;
            }

            const YAML::Node root = YAML::Load(ifs);
            if (!root || !root.IsMap()) {
                SetError(outError, "Invalid project config YAML (root must be a map).");
                return false;
            }

            ProjectConfig loaded;
            if (root["schemaVersion"] && root["schemaVersion"].IsScalar()) {
                loaded.schemaVersion = root["schemaVersion"].as<int>();
            }
            if (root["name"] && root["name"].IsScalar()) {
                loaded.name = root["name"].as<std::string>();
            }
            if (loaded.name.empty()) {
                loaded.name = FileOperations::PathToUtf8(projectRoot.filename());
            }
            if (root["startupScene"] && root["startupScene"].IsScalar()) {
                loaded.startupScene = root["startupScene"].as<std::string>();
            }
            if (loaded.startupScene.empty()) {
                loaded.startupScene = "Main.scene.yaml";
            }

            outConfig = std::move(loaded);
            return true;
        } catch (const YAML::Exception& e) {
            SetError(outError, std::string("YAML error while reading project config: ") + e.what());
            return false;
        } catch (const std::exception& e) {
            SetError(outError, std::string("Error while reading project config: ") + e.what());
            return false;
        }
    }

    bool ProjectManager::SaveProjectConfig(
        const std::filesystem::path& projectRoot,
        const ProjectConfig& config,
        std::string* outError)
    {
        try {
            YAML::Emitter out;
            out << YAML::BeginMap;
            out << YAML::Key << "schemaVersion" << YAML::Value << (config.schemaVersion > 0 ? config.schemaVersion : kCurrentSchemaVersion);
            out << YAML::Key << "name" << YAML::Value << config.name;
            out << YAML::Key << "startupScene" << YAML::Value << (config.startupScene.empty() ? std::string("Main.scene.yaml") : config.startupScene);
            out << YAML::EndMap;

            std::string yamlText = out.c_str();
            yamlText.push_back('\n');
            return WriteTextFileUtf8(GetProjectConfigFilePath(projectRoot), yamlText, outError);
        } catch (const YAML::Exception& e) {
            SetError(outError, std::string("YAML error while writing project config: ") + e.what());
            return false;
        } catch (const std::exception& e) {
            SetError(outError, std::string("Error while writing project config: ") + e.what());
            return false;
        }
    }

    std::vector<RecentProjectEntry> ProjectManager::LoadRecentProjects(std::string* outError) {
        std::vector<RecentProjectEntry> entries;
        const std::filesystem::path recentPath = GetRecentProjectsFilePath();

        std::error_code ec;
        if (!std::filesystem::is_regular_file(recentPath, ec) || ec) {
            return entries;
        }

        try {
            std::ifstream ifs(recentPath, std::ios::binary);
            if (!ifs.is_open()) {
                SetError(outError, "Failed to open recent projects file.");
                return entries;
            }

            const YAML::Node root = YAML::Load(ifs);
            if (!root || !root.IsMap()) {
                SetError(outError, "Invalid recent projects YAML (root must be a map).");
                return entries;
            }

            const YAML::Node projectsNode = root["projects"];
            if (!projectsNode || !projectsNode.IsSequence()) {
                return entries;
            }

            for (const auto& item : projectsNode) {
                if (!item.IsMap()) {
                    continue;
                }
                RecentProjectEntry entry;
                if (item["name"] && item["name"].IsScalar()) {
                    entry.name = item["name"].as<std::string>();
                }
                if (item["path"] && item["path"].IsScalar()) {
                    entry.path = StripTrailingSlashes(item["path"].as<std::string>());
                }
                if (item["lastOpened"] && item["lastOpened"].IsScalar()) {
                    entry.lastOpened = item["lastOpened"].as<std::string>();
                }
                if (!entry.path.empty()) {
                    entries.push_back(std::move(entry));
                }
                if (entries.size() >= kMaxRecentProjects) {
                    break;
                }
            }
        } catch (const YAML::Exception& e) {
            SetError(outError, std::string("YAML error while reading recent projects: ") + e.what());
        } catch (const std::exception& e) {
            SetError(outError, std::string("Error while reading recent projects: ") + e.what());
        }

        return entries;
    }

    bool ProjectManager::SaveRecentProjects(const std::vector<RecentProjectEntry>& entries, std::string* outError) {
        const std::filesystem::path recentPath = GetRecentProjectsFilePath();
        std::error_code ec;
        if (recentPath.has_parent_path()) {
            std::filesystem::create_directories(recentPath.parent_path(), ec);
            if (ec) {
                SetError(outError, "Failed to create recent projects directory.");
                return false;
            }
        }

        try {
            YAML::Emitter out;
            out << YAML::BeginMap;
            out << YAML::Key << "schemaVersion" << YAML::Value << kCurrentSchemaVersion;
            out << YAML::Key << "projects" << YAML::Value << YAML::BeginSeq;

            const size_t count = (std::min)(entries.size(), kMaxRecentProjects);
            for (size_t i = 0; i < count; ++i) {
                out << YAML::BeginMap;
                out << YAML::Key << "name" << YAML::Value << entries[i].name;
                out << YAML::Key << "path" << YAML::Value << entries[i].path;
                out << YAML::Key << "lastOpened" << YAML::Value << entries[i].lastOpened;
                out << YAML::EndMap;
            }

            out << YAML::EndSeq;
            out << YAML::EndMap;

            std::string yamlText = out.c_str();
            yamlText.push_back('\n');
            return WriteTextFileUtf8(recentPath, yamlText, outError);
        } catch (const YAML::Exception& e) {
            SetError(outError, std::string("YAML error while writing recent projects: ") + e.what());
            return false;
        } catch (const std::exception& e) {
            SetError(outError, std::string("Error while writing recent projects: ") + e.what());
            return false;
        }
    }

    bool ProjectManager::RecordRecentProject(
        const std::string& name,
        const std::filesystem::path& projectRoot,
        std::string* outError)
    {
        const std::string normalizedPath = NormalizeProjectPath(projectRoot);
        if (normalizedPath.empty()) {
            SetError(outError, "Project path cannot be empty.");
            return false;
        }

        std::vector<RecentProjectEntry> entries = LoadRecentProjects();
        const std::string lowerTarget = ToLowerAscii(normalizedPath);

        entries.erase(
            std::remove_if(entries.begin(), entries.end(),
                [&lowerTarget](const RecentProjectEntry& e) {
                    return ToLowerAscii(StripTrailingSlashes(e.path)) == lowerTarget;
                }),
            entries.end());

        RecentProjectEntry newEntry;
        newEntry.name = name.empty() ? FileOperations::PathToUtf8(projectRoot.filename()) : name;
        newEntry.path = normalizedPath;
        newEntry.lastOpened = GetCurrentIso8601Timestamp();

        entries.insert(entries.begin(), std::move(newEntry));
        if (entries.size() > kMaxRecentProjects) {
            entries.resize(kMaxRecentProjects);
        }

        return SaveRecentProjects(entries, outError);
    }

    bool ProjectManager::RemoveRecentProject(const std::filesystem::path& projectRoot, std::string* outError) {
        const std::string normalizedPath = NormalizeProjectPath(projectRoot);
        const std::string lowerTarget = ToLowerAscii(normalizedPath);

        std::vector<RecentProjectEntry> entries = LoadRecentProjects();
        entries.erase(
            std::remove_if(entries.begin(), entries.end(),
                [&lowerTarget](const RecentProjectEntry& e) {
                    return ToLowerAscii(StripTrailingSlashes(e.path)) == lowerTarget;
                }),
            entries.end());

        return SaveRecentProjects(entries, outError);
    }

    void ProjectManager::SetCurrentProject(const std::filesystem::path& projectRoot, const ProjectConfig& config) {
        std::error_code ec;
        const std::filesystem::path canonical = std::filesystem::weakly_canonical(projectRoot, ec);
        m_CurrentProjectRoot = (!ec && !canonical.empty()) ? canonical : projectRoot;
        m_CurrentProjectConfig = config;
        m_IsProjectOpen = true;
    }

    void ProjectManager::ClearCurrentProject() {
        m_IsProjectOpen = false;
        m_CurrentProjectRoot.clear();
        m_CurrentProjectConfig = ProjectConfig{};
    }

    bool ProjectManager::IsProjectOpen() const {
        return m_IsProjectOpen;
    }

    const std::filesystem::path& ProjectManager::GetCurrentProjectRoot() const {
        return m_CurrentProjectRoot;
    }

    std::string ProjectManager::GetCurrentProjectRootUtf8() const {
        if (!m_IsProjectOpen) {
            return "";
        }
        return StripTrailingSlashes(FileOperations::PathToUtf8(m_CurrentProjectRoot));
    }

    const ProjectConfig& ProjectManager::GetCurrentProjectConfig() const {
        return m_CurrentProjectConfig;
    }

    bool ProjectManager::UpdateCurrentProjectConfig(const ProjectConfig& config, std::string* outError) {
        if (!m_IsProjectOpen) {
            SetError(outError, "No project is currently open.");
            return false;
        }
        if (!SaveProjectConfig(m_CurrentProjectRoot, config, outError)) {
            return false;
        }
        m_CurrentProjectConfig = config;
        return true;
    }

} // namespace Editor
