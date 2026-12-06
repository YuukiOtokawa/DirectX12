#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace Editor {

    struct ProjectConfig {
        int schemaVersion = 1;
        std::string name;
        std::string startupScene = "Main.scene.yaml";
    };

    struct RecentProjectEntry {
        std::string name;
        std::string path;       // 正規化済み絶対パス（'/' 区切り）
        std::string lastOpened; // ISO-8601 文字列
    };

    class ProjectManager {
    public:
        static constexpr int kCurrentSchemaVersion = 1;
        static constexpr size_t kMaxRecentProjects = 20;
        static constexpr const char* kProjectConfigFileName = "project.asteroid.yaml";

        // エンジンルート（exe 位置から Engine/Shader を上方探索、未発見時は current_path）
        static std::string ResolveEngineRoot();

        // パスヘルパー
        static std::filesystem::path GetProjectConfigFilePath(const std::filesystem::path& projectRoot);
        static std::filesystem::path GetRecentProjectsFilePath();
        static std::string NormalizeProjectPath(const std::filesystem::path& projectRoot);

        // プロジェクト作成（フォルダ構成・project.asteroid.yaml・.luarc.json・Main.scene.yaml を生成）
        static bool CreateProject(
            const std::filesystem::path& parentDir,
            const std::string& projectName,
            std::filesystem::path* outProjectRoot,
            std::string* outError = nullptr);

        // project.asteroid.yaml 読み書き（yaml-cpp + try-catch 保護）
        static bool LoadProjectConfig(
            const std::filesystem::path& projectRoot,
            ProjectConfig& outConfig,
            std::string* outError = nullptr);
        static bool SaveProjectConfig(
            const std::filesystem::path& projectRoot,
            const ProjectConfig& config,
            std::string* outError = nullptr);

        // %APPDATA%\AsteroidEngine\recent_projects.yaml 管理（UTF-8・最大20件・重複統合・新しい順）
        static std::vector<RecentProjectEntry> LoadRecentProjects(std::string* outError = nullptr);
        static bool SaveRecentProjects(const std::vector<RecentProjectEntry>& entries, std::string* outError = nullptr);
        static bool RecordRecentProject(
            const std::string& name,
            const std::filesystem::path& projectRoot,
            std::string* outError = nullptr);
        static bool RemoveRecentProject(
            const std::filesystem::path& projectRoot,
            std::string* outError = nullptr);

        // 現在のアクティブプロジェクト状態
        void SetCurrentProject(const std::filesystem::path& projectRoot, const ProjectConfig& config);
        void ClearCurrentProject();
        bool IsProjectOpen() const;
        const std::filesystem::path& GetCurrentProjectRoot() const;
        std::string GetCurrentProjectRootUtf8() const;
        const ProjectConfig& GetCurrentProjectConfig() const;
        bool UpdateCurrentProjectConfig(const ProjectConfig& config, std::string* outError = nullptr);

    private:
        bool m_IsProjectOpen = false;
        std::filesystem::path m_CurrentProjectRoot;
        ProjectConfig m_CurrentProjectConfig;
    };

} // namespace Editor
