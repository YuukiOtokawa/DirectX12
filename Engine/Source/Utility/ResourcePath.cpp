#include "ResourcePath.h"

#include <algorithm>
#include <cctype>
#include <filesystem>

namespace EngineCore::ResourcePath {

	namespace {
		Layout s_Layout = Layout::Repository;
		std::string s_ProjectRoot;
		std::string s_EngineRoot;

		// 拡張子（最後の '.' 以降）を newExtension に置き換える。ディレクトリ名の '.' は無視する
		std::string ReplaceExtension(const std::string& path, const std::string& newExtension) {
			size_t lastSlash = path.find_last_of("\\/");
			size_t lastDot = path.find_last_of('.');
			if (lastDot == std::string::npos || (lastSlash != std::string::npos && lastDot < lastSlash))
				return path + newExtension;
			return path.substr(0, lastDot) + newExtension;
		}

		std::string NormalizeSlashes(std::string path) {
			std::replace(path.begin(), path.end(), '\\', '/');
			while (path.rfind("./", 0) == 0) {
				path.erase(0, 2);
			}
			return path;
		}

		std::string ToLowerAscii(std::string s) {
			std::transform(s.begin(), s.end(), s.begin(),
				[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return s;
		}

		bool EndsWithCaseInsensitive(const std::string& value, const std::string& suffix) {
			if (value.size() < suffix.size()) return false;
			return ToLowerAscii(value.substr(value.size() - suffix.size())) == ToLowerAscii(suffix);
		}

		std::filesystem::path PathFromUtf8(const std::string& utf8) {
			return std::filesystem::path(reinterpret_cast<const char8_t*>(utf8.c_str()));
		}

		std::string PathToUtf8(const std::filesystem::path& p) {
			const auto u8 = p.generic_u8string();
			return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
		}

		std::string NormalizeRootPath(std::string root) {
			root = NormalizeSlashes(std::move(root));
			while (root.size() > 1 && root.back() == '/') {
				if (root.size() == 3 && root[1] == ':') {
					break;
				}
				root.pop_back();
			}
			return root;
		}

		std::string JoinRoot(const std::string& root, const char* suffix) {
			if (root.empty()) {
				return suffix;
			}
			if (root.back() == '/') {
				return root + suffix;
			}
			return root + "/" + suffix;
		}

		std::string EngineAssetsBase() {
			return s_EngineRoot.empty() ? std::string("Assets\\") : JoinRoot(s_EngineRoot, "Assets/");
		}

		std::string EngineShadersBase() {
			return s_EngineRoot.empty() ? std::string("Engine/Shader/") : JoinRoot(s_EngineRoot, "Engine/Shader/");
		}

		bool TryMakeRelativeToDir(const std::filesystem::path& targetPath, const std::string& baseDirUtf8, std::string& outRelative) {
			if (baseDirUtf8.empty()) {
				return false;
			}
			std::error_code ec;
			std::filesystem::path baseCanon = std::filesystem::weakly_canonical(PathFromUtf8(baseDirUtf8), ec);
			if (ec) {
				baseCanon = PathFromUtf8(baseDirUtf8).lexically_normal();
			}
			std::filesystem::path targetCanon = std::filesystem::weakly_canonical(targetPath, ec);
			if (ec) {
				targetCanon = targetPath.lexically_normal();
			}
			const std::filesystem::path rel = std::filesystem::relative(targetCanon, baseCanon, ec);
			if (ec || rel.empty()) {
				return false;
			}
			const std::string relStr = NormalizeSlashes(PathToUtf8(rel));
			if (relStr == "." || relStr == ".." || relStr.rfind("../", 0) == 0) {
				return false;
			}
			outRelative = relStr;
			return true;
		}

		// path から、prefixes のいずれかに一致する先頭部分（大文字小文字無視）を取り除く
		std::string StripKnownPrefix(const std::string& inputPath, std::initializer_list<const char*> prefixes) {
			if (inputPath.empty()) return "";

			std::string normalized = NormalizeSlashes(inputPath);

			// 絶対パスの場合はカレントディレクトリからの相対パスに変換を試みる
			std::error_code ec;
			std::filesystem::path fsPath = PathFromUtf8(normalized);
			if (fsPath.is_absolute()) {
				std::filesystem::path cwd = std::filesystem::current_path(ec);
				if (!ec) {
					std::filesystem::path rel = std::filesystem::relative(fsPath, cwd, ec);
					if (!ec && !rel.empty()) {
						const std::string relStr = NormalizeSlashes(PathToUtf8(rel));
						if (relStr.rfind("..", 0) != 0) {
							normalized = relStr;
						}
					}
				}
			}

			const std::string lower = ToLowerAscii(normalized);
			for (const char* prefix : prefixes) {
				const std::string lowerPrefix = ToLowerAscii(prefix);
				if (lower.rfind(lowerPrefix, 0) == 0) {
					return normalized.substr(lowerPrefix.size());
				}
			}
			return normalized;
		}
	}

	void SetLayout(Layout layout) {
		s_Layout = layout;
	}

	Layout GetLayout() {
		return s_Layout;
	}

	void SetProjectRoot(const std::string& projectRoot) {
		s_ProjectRoot = NormalizeRootPath(projectRoot);
	}

	void ClearProjectRoot() {
		s_ProjectRoot.clear();
	}

	std::string GetProjectRoot() {
		return s_ProjectRoot;
	}

	bool HasProjectRoot() {
		return !s_ProjectRoot.empty();
	}

	void SetEngineRoot(const std::string& engineRoot) {
		s_EngineRoot = NormalizeRootPath(engineRoot);
	}

	std::string GetEngineRoot() {
		return s_EngineRoot;
	}

	std::string ProjectAssetsDir() {
		return s_ProjectRoot.empty() ? std::string() : JoinRoot(s_ProjectRoot, "Assets/");
	}

	std::string ProjectScenesDir() {
		return s_ProjectRoot.empty() ? std::string() : JoinRoot(s_ProjectRoot, "Assets/Scenes/");
	}

	std::string ProjectScriptsDir() {
		return s_ProjectRoot.empty() ? std::string() : JoinRoot(s_ProjectRoot, "Assets/Scripts/");
	}

	std::string ProjectShadersDir() {
		return s_ProjectRoot.empty() ? std::string() : JoinRoot(s_ProjectRoot, "Assets/Shaders/");
	}

	std::string ProjectSettingsDir() {
		return s_ProjectRoot.empty() ? std::string() : JoinRoot(s_ProjectRoot, "Settings/");
	}

	std::string Asset(const std::string& fileName) {
		if (s_Layout == Layout::Distribution) {
			return "Resource\\Asset\\" + fileName;
		}
		if (!s_ProjectRoot.empty()) {
			const std::string enginePath = EngineAssetsBase() + fileName;
			std::error_code ec;
			if (std::filesystem::exists(PathFromUtf8(enginePath), ec)) {
				return enginePath;
			}
			return ProjectAssetsDir() + fileName;
		}
		return "Assets\\" + fileName;
	}

	std::string Shader(const std::string& fileName) {
		if (s_Layout == Layout::Distribution) {
			return "Resource/Shader/" + fileName;
		}
		if (!s_ProjectRoot.empty()) {
			const std::string enginePath = EngineShadersBase() + fileName;
			std::error_code ec;
			if (std::filesystem::exists(PathFromUtf8(enginePath), ec)) {
				return enginePath;
			}
			return ProjectShadersDir() + fileName;
		}
		return "Engine/Shader/" + fileName;
	}

	std::string Script(const std::string& fileName) {
		if (s_Layout == Layout::Distribution) {
			return "Resource\\Script\\" + fileName;
		}
		if (!s_ProjectRoot.empty()) {
			return ProjectScriptsDir() + fileName;
		}
		return "Assets\\Scripts\\" + fileName;
	}

	std::string Scene(const std::string& fileName) {
		if (s_Layout == Layout::Distribution) {
			return "Resource\\Asset\\Scenes\\" + fileName;
		}
		if (!s_ProjectRoot.empty()) {
			return ProjectScenesDir() + fileName;
		}
		return "Assets\\Scenes\\" + fileName;
	}

	std::string ToRelativeAssetPath(const std::string& path) {
		if (path.empty()) return "";
		const std::string normalized = NormalizeSlashes(path);
		const std::filesystem::path fsPath = PathFromUtf8(normalized);
		if (fsPath.is_absolute()) {
			std::string rel;
			if (!s_ProjectRoot.empty() && TryMakeRelativeToDir(fsPath, ProjectAssetsDir(), rel)) {
				return rel;
			}
			if (TryMakeRelativeToDir(fsPath, EngineAssetsBase(), rel)) {
				return rel;
			}
		}
		return StripKnownPrefix(path, { "Assets/", "Resource/Asset/" });
	}

	std::string ToRelativeShaderPath(const std::string& path) {
		if (path.empty()) return "";
		const std::string normalized = NormalizeSlashes(path);
		const std::filesystem::path fsPath = PathFromUtf8(normalized);
		if (fsPath.is_absolute()) {
			std::string rel;
			if (!s_ProjectRoot.empty() && TryMakeRelativeToDir(fsPath, ProjectShadersDir(), rel)) {
				return rel;
			}
			if (TryMakeRelativeToDir(fsPath, EngineShadersBase(), rel)) {
				return rel;
			}
		}
		return StripKnownPrefix(path, { "Engine/Shader/", "Resource/Shader/" });
	}

	std::string ResolveScenePath(const std::string& sceneNameOrPath) {
		if (sceneNameOrPath.empty()) return "";

		std::error_code ec;
		// そのまま存在するファイルパスならそれを使う（エディタのファイルダイアログ等）
		if (std::filesystem::is_regular_file(PathFromUtf8(sceneNameOrPath), ec)) {
			return sceneNameOrPath;
		}

		// Assets/Scenes/ 基準で解決する
		std::string name = NormalizeSlashes(sceneNameOrPath);
		const std::string lower = ToLowerAscii(name);
		if (lower.rfind("assets/scenes/", 0) == 0) {
			name = name.substr(std::string("assets/scenes/").size());
		} else if (lower.rfind("resource/asset/scenes/", 0) == 0) {
			name = name.substr(std::string("resource/asset/scenes/").size());
		}

		if (EndsWithCaseInsensitive(name, ".scene.yaml") || EndsWithCaseInsensitive(name, ".yaml") || EndsWithCaseInsensitive(name, ".yml")) {
			return Scene(name);
		}
		return Scene(name + ".scene.yaml");
	}

	bool IsPathUnderDirectory(const std::filesystem::path& target, const std::filesystem::path& baseDir) {
		std::error_code ec;
		const std::filesystem::path baseCanon = std::filesystem::weakly_canonical(baseDir, ec);
		if (ec) return false;
		const std::filesystem::path resolvedCanon = std::filesystem::weakly_canonical(target, ec);
		if (ec) return false;

		const std::filesystem::path rel = std::filesystem::relative(resolvedCanon, baseCanon, ec);
		if (ec || rel.empty()) return false;
		const std::string relStr = NormalizeSlashes(PathToUtf8(rel));
		if (relStr == "." || relStr == ".." || relStr.rfind("../", 0) == 0) {
			return false;
		}
		return true;
	}

	std::string ResolveScenePathInScenesDir(const std::string& sceneName) {
		if (sceneName.empty()) return "";

		std::string name = NormalizeSlashes(sceneName);
		// 絶対パス・ドライブ指定・先頭スラッシュは禁止
		if (PathFromUtf8(name).is_absolute() || name.find(':') != std::string::npos) {
			return "";
		}

		const std::string lower = ToLowerAscii(name);
		if (lower.rfind("assets/scenes/", 0) == 0) {
			name = name.substr(std::string("assets/scenes/").size());
		} else if (lower.rfind("resource/asset/scenes/", 0) == 0) {
			name = name.substr(std::string("resource/asset/scenes/").size());
		}

		const std::string candidate = (EndsWithCaseInsensitive(name, ".scene.yaml") || EndsWithCaseInsensitive(name, ".yaml") || EndsWithCaseInsensitive(name, ".yml"))
			? Scene(name)
			: Scene(name + ".scene.yaml");

		if (!IsPathUnderDirectory(PathFromUtf8(candidate), PathFromUtf8(Scene("")))) {
			return "";
		}
		return candidate;
	}

	std::string ExtractSceneName(const std::string& filePath) {
		if (filePath.empty()) return "";
		std::string normalized = NormalizeSlashes(filePath);
		const size_t slash = normalized.find_last_of('/');
		std::string fileName = (slash == std::string::npos) ? normalized : normalized.substr(slash + 1);
		if (EndsWithCaseInsensitive(fileName, ".scene.yaml")) {
			fileName.resize(fileName.size() - std::string(".scene.yaml").size());
		} else if (EndsWithCaseInsensitive(fileName, ".yaml")) {
			fileName.resize(fileName.size() - std::string(".yaml").size());
		} else if (EndsWithCaseInsensitive(fileName, ".yml")) {
			fileName.resize(fileName.size() - std::string(".yml").size());
		}
		return fileName;
	}

	std::string CompiledShader(const std::string& shaderFile, const std::string& entryPoint) {
		return ReplaceExtension(shaderFile, "." + entryPoint + ".cso");
	}

	std::string ShaderMetadataFile(const std::string& shaderFile) {
		return ReplaceExtension(shaderFile, ".shadermeta");
	}

	std::string MeshBin(const std::string& modelFile) {
		return ReplaceExtension(modelFile, ".meshbin");
	}
}
