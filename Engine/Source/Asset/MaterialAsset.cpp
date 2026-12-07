#include "MaterialAsset.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <utility>

#include <Windows.h>
#include <yaml-cpp/yaml.h>

#include "Engine/Source/Asset/MaterialYaml.h"
#include "Engine/Source/Render/Material.h"
#include "Engine/Source/Render/RenderManager.h"
#include "Engine/Source/Utility/Log.h"
#include "Engine/Source/Utility/ResourcePath.h"

namespace EngineCore::Asset {

    namespace {
        constexpr int kMaterialFormatVersion = 1;

        std::unordered_map<std::string, std::shared_ptr<Render::Material>> s_MaterialCache;
        std::shared_ptr<Render::Material> s_DefaultMaterial;

        std::filesystem::path PathFromUtf8(const std::string& utf8) {
            return std::filesystem::path(reinterpret_cast<const char8_t*>(utf8.c_str()));
        }

        std::string PathToUtf8(const std::filesystem::path& path) {
            const auto u8 = path.generic_u8string();
            return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
        }

        std::string StripTrailingSlash(std::string path) {
            while (path.size() > 1 && path.back() == '/') {
                if (path.size() == 3 && path[1] == ':') {
                    break;
                }
                path.pop_back();
            }
            return path;
        }

        // UTF-8 マルチバイト文字を壊さないよう ASCII の 'A'..'Z' のみ小文字化する
        std::string ToLowerAsciiOnly(std::string s) {
            for (char& ch : s) {
                if (ch >= 'A' && ch <= 'Z') {
                    ch = static_cast<char>(ch - 'A' + 'a');
                }
            }
            return s;
        }

        bool StartsWithKnownAssetRoot(const std::string& path) {
            std::string normalized = path;
            std::replace(normalized.begin(), normalized.end(), '\\', '/');
            while (normalized.rfind("./", 0) == 0) {
                normalized.erase(0, 2);
            }
            const std::string lower = ToLowerAsciiOnly(normalized);
            return lower.rfind("assets/", 0) == 0 || lower.rfind("resource/asset/", 0) == 0;
        }

        std::string NormalizeAbsolutePreservingCase(const std::filesystem::path& p) {
            std::error_code ec;
            std::filesystem::path absPath = p.is_absolute() ? p : std::filesystem::absolute(p, ec);
            if (ec) {
                absPath = p;
            }
            return StripTrailingSlash(PathToUtf8(absPath.lexically_normal()));
        }

        // 絶対パスまたは Assets 相対パスを、元の大文字小文字を保持した絶対パス（'/' 区切り）へ解決する
        std::string ResolveMaterialPath(const std::string& filePath) {
            if (filePath.empty()) {
                return "";
            }
            const std::filesystem::path inputPath = PathFromUtf8(filePath);
            if (inputPath.is_absolute()) {
                return NormalizeAbsolutePreservingCase(inputPath);
            }

            std::error_code ec;
            if (std::filesystem::exists(inputPath, ec) ||
                (!ResourcePath::HasProjectRoot() && StartsWithKnownAssetRoot(filePath))) {
                return NormalizeAbsolutePreservingCase(inputPath);
            }

            const std::string resolved = ResourcePath::Asset(filePath);
            return NormalizeAbsolutePreservingCase(PathFromUtf8(resolved));
        }

        // 解決済み絶対パスを lexically_normal + '/' 統一 + ASCII 小文字化してキャッシュキーを作る
        std::string NormalizeCacheKey(const std::string& absPath) {
            if (absPath.empty()) {
                return "";
            }
            return ToLowerAsciiOnly(StripTrailingSlash(PathToUtf8(PathFromUtf8(absPath).lexically_normal())));
        }

        bool StartsWithKnownShaderRoot(const std::string& path) {
            std::string normalized = path;
            std::replace(normalized.begin(), normalized.end(), '\\', '/');
            while (normalized.rfind("./", 0) == 0) {
                normalized.erase(0, 2);
            }
            const std::string lower = ToLowerAsciiOnly(normalized);
            return lower.rfind("engine/shader/", 0) == 0 || lower.rfind("resource/shader/", 0) == 0;
        }

        // FS 呼び出しを避けて比較用の正規化キーを生成する（相対シェーダー名のみ ResourcePath::Shader へフォールバック）
        std::string NormalizeShaderCompareKey(const std::string& shaderFilePath) {
            if (shaderFilePath.empty()) {
                return "";
            }
            const std::filesystem::path p = PathFromUtf8(shaderFilePath);
            if (p.is_absolute() || StartsWithKnownShaderRoot(shaderFilePath)) {
                return NormalizeCacheKey(NormalizeAbsolutePreservingCase(p));
            }
            const std::string resolved = ResourcePath::Shader(shaderFilePath);
            return NormalizeCacheKey(NormalizeAbsolutePreservingCase(PathFromUtf8(resolved)));
        }

        std::string ExtractMaterialName(const std::string& filePath) {
            if (filePath.empty()) {
                return "";
            }
            const std::string normalized = PathToUtf8(PathFromUtf8(filePath));
            const size_t slash = normalized.find_last_of('/');
            std::string fileName = (slash == std::string::npos) ? normalized : normalized.substr(slash + 1);
            const std::string lower = ToLowerAsciiOnly(fileName);
            constexpr const char* kMatYaml = ".mat.yaml";
            constexpr size_t kMatYamlLen = 9;
            if (lower.size() > kMatYamlLen && lower.compare(lower.size() - kMatYamlLen, kMatYamlLen, kMatYaml) == 0) {
                fileName.resize(fileName.size() - kMatYamlLen);
            } else if (lower.size() > 5 && lower.compare(lower.size() - 5, 5, ".yaml") == 0) {
                fileName.resize(fileName.size() - 5);
            }
            return fileName;
        }

        bool ParseMaterialYamlFile(const std::string& absPath, YAML::Node& outRoot) {
            std::ifstream ifs(PathFromUtf8(absPath), std::ios::in | std::ios::binary);
            if (!ifs.is_open()) {
                Log::Write(Log::Level::Warning, "[Material] Failed to open material file: " + absPath);
                return false;
            }
            std::ostringstream oss;
            oss << ifs.rdbuf();
            const std::string content = oss.str();

            try {
                outRoot = YAML::Load(content);
            } catch (const YAML::Exception& e) {
                Log::Write(Log::Level::Warning, "[Material] Failed to parse material YAML '" + absPath + "': " + e.what());
                return false;
            }

            if (!outRoot || !outRoot.IsMap()) {
                Log::Write(Log::Level::Warning, "[Material] Material YAML root must be a map: " + absPath);
                return false;
            }
            return true;
        }

        bool WriteTextFile(const std::string& filePath, const std::string& content, std::string* outError) {
            std::error_code ec;
            const std::filesystem::path targetPath = PathFromUtf8(filePath);
            if (targetPath.has_parent_path()) {
                std::filesystem::create_directories(targetPath.parent_path(), ec);
            }
            const std::filesystem::path tempPath = PathFromUtf8(filePath + ".tmp");
            {
                std::ofstream ofs(tempPath, std::ios::out | std::ios::binary | std::ios::trunc);
                if (!ofs.is_open()) {
                    if (outError) {
                        *outError = "Failed to open temporary material file for write: " + filePath;
                    }
                    return false;
                }
                ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
                ofs.flush();
                if (!ofs.good()) {
                    if (outError) {
                        *outError = "Failed while writing material file: " + filePath;
                    }
                    ofs.close();
                    std::filesystem::remove(tempPath, ec);
                    return false;
                }
            }

            if (!MoveFileExW(tempPath.c_str(), targetPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                if (outError) {
                    *outError = "Failed to replace material file: " + filePath;
                }
                std::filesystem::remove(tempPath, ec);
                return false;
            }
            return true;
        }

        std::string SerializeMaterialToYaml(const Render::Material& material) {
            YAML::Emitter out;
            out << YAML::BeginMap;
            out << YAML::Key << "version" << YAML::Value << kMaterialFormatVersion;
            if (!material.GetShaderFilePath().empty()) {
                out << YAML::Key << "shader" << YAML::Value << ResourcePath::ToRelativeShaderPath(material.GetShaderFilePath());
            }
            if (const auto* baseTex = material.GetTextureBaseColor(); baseTex && !baseTex->FilePath.empty()) {
                out << YAML::Key << "baseColorTexture" << YAML::Value << ResourcePath::ToRelativeAssetPath(baseTex->FilePath);
            }
            MaterialYaml::EmitMaterialPropertiesAndTextures(out, material);
            out << YAML::EndMap;

            std::string result = out.c_str();
            if (!result.empty() && result.back() != '\n') {
                result.push_back('\n');
            }
            return result;
        }

        void ApplyParsedYamlToMaterial(const YAML::Node& root, Render::Material& mat) {
            mat.ClearTextures();
            mat.ResetProperties();

            std::string shaderRel = "Geometry.hlsl";
            if (const YAML::Node shaderNode = root["shader"]; shaderNode && shaderNode.IsScalar()) {
                const std::string parsed = shaderNode.as<std::string>();
                if (!parsed.empty()) {
                    shaderRel = parsed;
                }
            }
            mat.SetShaderFile(MaterialYaml::ResolveShaderForLoad(shaderRel));

            if (const YAML::Node baseTexNode = root["baseColorTexture"]; baseTexNode && baseTexNode.IsScalar()) {
                const std::string texRel = baseTexNode.as<std::string>();
                if (auto* renderManager = Render::RenderManager::GetInstance(); renderManager && !texRel.empty()) {
                    if (auto loaded = renderManager->LoadTexture(MaterialYaml::ResolveAssetForLoad(texRel).c_str())) {
                        mat.SetTextureBaseColor(std::move(loaded));
                    }
                }
            }

            MaterialYaml::ReadMaterialPropertiesAndTextures(root, mat, false);
            mat.ClearDirty();
        }
    }

    std::shared_ptr<Render::Material> LoadMaterial(const std::string& filePath) {
        if (filePath.empty()) {
            return nullptr;
        }
        // 前提: RenderManager 初期化後に呼ぶ。未初期化だとメタデータが空のままキャッシュ固定されるため拒否する
        if (!Render::RenderManager::GetInstance()) {
            Log::Write(Log::Level::Warning, "[Material] LoadMaterial called before RenderManager is initialized: " + filePath);
            return nullptr;
        }

        const std::string absPath = ResolveMaterialPath(filePath);
        if (absPath.empty()) {
            return nullptr;
        }

        const std::string key = NormalizeCacheKey(absPath);
        if (auto it = s_MaterialCache.find(key); it != s_MaterialCache.end() && it->second) {
            return it->second;
        }

        YAML::Node root;
        if (!ParseMaterialYamlFile(absPath, root)) {
            return nullptr;
        }

        auto material = std::make_shared<Render::Material>();
        material->SetName(ExtractMaterialName(absPath));
        material->SetAssetPath(absPath);
        material->SetReadOnly(false);
        ApplyParsedYamlToMaterial(root, *material);

        s_MaterialCache[key] = material;
        return material;
    }

    bool SaveMaterialToFile(const std::string& filePath, const Render::Material& material) {
        if (filePath.empty()) {
            Log::Write(Log::Level::Warning, "[Material] SaveMaterialToFile: filePath is empty.");
            return false;
        }

        const std::string yamlText = SerializeMaterialToYaml(material);
        std::string error;
        if (!WriteTextFile(filePath, yamlText, &error)) {
            Log::Write(Log::Level::Error, "[Material] " + error);
            return false;
        }
        return true;
    }

    bool SaveMaterial(const std::shared_ptr<Render::Material>& material) {
        if (!material) {
            Log::Write(Log::Level::Warning, "[Material] SaveMaterial: material is null.");
            return false;
        }
        if (material->IsReadOnly()) {
            Log::Write(Log::Level::Warning, "[Material] Cannot save read-only material.");
            return false;
        }
        if (material->GetAssetPath().empty()) {
            Log::Write(Log::Level::Warning, "[Material] Cannot save material without an asset path.");
            return false;
        }

        if (!SaveMaterialToFile(material->GetAssetPath(), *material)) {
            return false;
        }

        material->ClearDirty();
        Log::Write(Log::Level::Info, "[Material] Saved material: " + material->GetAssetPath());
        return true;
    }

    bool ReloadMaterial(const std::shared_ptr<Render::Material>& material) {
        if (!material) {
            return false;
        }
        if (material->IsReadOnly() || material->GetAssetPath().empty()) {
            Log::Write(Log::Level::Warning, "[Material] Cannot reload non-asset or read-only material.");
            return false;
        }

        // 先にファイルを読み込みパースする。失敗時は既存メモリ状態を一切変更しない
        YAML::Node root;
        if (!ParseMaterialYamlFile(material->GetAssetPath(), root)) {
            return false;
        }

        ApplyParsedYamlToMaterial(root, *material);
        Log::Write(Log::Level::Info, "[Material] Reloaded material: " + material->GetAssetPath());
        return true;
    }

    void RefreshMaterialsUsingShader(const std::string& shaderFilePath) {
        if (shaderFilePath.empty()) {
            return;
        }
        const std::string targetKey = NormalizeShaderCompareKey(shaderFilePath);
        if (targetKey.empty()) {
            return;
        }

        auto matchesShader = [&](const std::string& matShaderPath) {
            if (matShaderPath == shaderFilePath) {
                return true;
            }
            return NormalizeShaderCompareKey(matShaderPath) == targetKey;
        };

        for (auto& [key, mat] : s_MaterialCache) {
            if (!mat || mat->GetShaderFilePath().empty()) {
                continue;
            }
            if (matchesShader(mat->GetShaderFilePath())) {
                mat->SetShaderFile(mat->GetShaderFilePath());
            }
        }

        if (s_DefaultMaterial && !s_DefaultMaterial->GetShaderFilePath().empty()) {
            if (matchesShader(s_DefaultMaterial->GetShaderFilePath())) {
                s_DefaultMaterial->SetShaderFile(s_DefaultMaterial->GetShaderFilePath());
            }
        }
    }

    std::shared_ptr<Render::Material> GetDefaultMaterial() {
        // 前提: RenderManager 初期化後に呼ぶ。未初期化だとメタデータが空のまま固定されるため拒否する
        if (!Render::RenderManager::GetInstance()) {
            Log::Write(Log::Level::Warning, "[Material] GetDefaultMaterial called before RenderManager is initialized.");
            return nullptr;
        }
        if (!s_DefaultMaterial) {
            auto mat = std::make_shared<Render::Material>("Default");
            mat->SetAssetPath("");
            mat->SetReadOnly(true);
            mat->ClearDirty();
            s_DefaultMaterial = std::move(mat);
        }
        return s_DefaultMaterial;
    }

    std::vector<std::shared_ptr<Render::Material>> GetDirtyMaterials() {
        std::vector<std::shared_ptr<Render::Material>> dirty;
        for (const auto& [key, mat] : s_MaterialCache) {
            if (mat && !mat->IsReadOnly() && mat->IsDirty()) {
                dirty.push_back(mat);
            }
        }
        return dirty;
    }

    bool HasDirtyMaterials() {
        for (const auto& [key, mat] : s_MaterialCache) {
            if (mat && !mat->IsReadOnly() && mat->IsDirty()) {
                return true;
            }
        }
        return false;
    }

    void NotifyMaterialMoved(const std::string& oldPath, const std::string& newPath) {
        const std::string oldAbs = ResolveMaterialPath(oldPath);
        const std::string newAbs = ResolveMaterialPath(newPath);
        if (oldAbs.empty() || newAbs.empty()) {
            return;
        }

        const std::string oldKey = NormalizeCacheKey(oldAbs);
        const std::string newKey = NormalizeCacheKey(newAbs);
        const std::string oldDirPrefix = (oldKey.back() == '/') ? oldKey : (oldKey + '/');

        struct MovedEntry {
            std::string oldCacheKey;
            std::string newCacheKey;
            std::string updatedAssetPath;
            std::shared_ptr<Render::Material> material;
        };

        std::vector<MovedEntry> moved;
        for (const auto& [key, mat] : s_MaterialCache) {
            if (!mat) {
                continue;
            }
            if (key == oldKey) {
                moved.push_back(MovedEntry{ key, newKey, newAbs, mat });
            } else if (key.size() > oldDirPrefix.size() && key.compare(0, oldDirPrefix.size(), oldDirPrefix) == 0) {
                // ASCII 小文字化はバイト長を変えないため、元の AssetPath から相対部分の大小文字を保持して切り出せる
                const std::string matAbs = NormalizeAbsolutePreservingCase(PathFromUtf8(mat->GetAssetPath()));
                if (matAbs.size() > oldDirPrefix.size()) {
                    const std::string relSuffix = matAbs.substr(oldDirPrefix.size());
                    const std::string updatedAbs = (newAbs.back() == '/') ? (newAbs + relSuffix) : (newAbs + "/" + relSuffix);
                    moved.push_back(MovedEntry{ key, NormalizeCacheKey(updatedAbs), updatedAbs, mat });
                }
            }
        }

        for (const auto& entry : moved) {
            s_MaterialCache.erase(entry.oldCacheKey);
        }
        for (const auto& entry : moved) {
            entry.material->SetAssetPath(entry.updatedAssetPath);
            entry.material->SetName(ExtractMaterialName(entry.updatedAssetPath));
            s_MaterialCache[entry.newCacheKey] = entry.material;
        }
    }

    void NotifyMaterialDeleted(const std::string& path) {
        const std::string absPath = ResolveMaterialPath(path);
        if (absPath.empty()) {
            return;
        }

        const std::string targetKey = NormalizeCacheKey(absPath);
        const std::string dirPrefix = (targetKey.back() == '/') ? targetKey : (targetKey + '/');

        for (auto it = s_MaterialCache.begin(); it != s_MaterialCache.end();) {
            const std::string& key = it->first;
            if (key == targetKey || (key.size() > dirPrefix.size() && key.compare(0, dirPrefix.size(), dirPrefix) == 0)) {
                it = s_MaterialCache.erase(it);
            } else {
                ++it;
            }
        }
    }

    void ClearMaterialCache() {
        s_MaterialCache.clear();
        s_DefaultMaterial.reset();
    }

}
