#include "ResourcePath.h"

#include <algorithm>
#include <cctype>
#include <filesystem>

namespace EngineCore::ResourcePath {

	namespace {
		Layout s_Layout = Layout::Repository;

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

		// path から、prefixes のいずれかに一致する先頭部分（大文字小文字無視）を取り除く
		std::string StripKnownPrefix(const std::string& inputPath, std::initializer_list<const char*> prefixes) {
			if (inputPath.empty()) return "";

			std::string normalized = NormalizeSlashes(inputPath);

			// 絶対パスの場合はカレントディレクトリからの相対パスに変換を試みる
			std::error_code ec;
			std::filesystem::path fsPath(normalized);
			if (fsPath.is_absolute()) {
				std::filesystem::path cwd = std::filesystem::current_path(ec);
				if (!ec) {
					std::filesystem::path rel = std::filesystem::relative(fsPath, cwd, ec);
					if (!ec && !rel.empty()) {
						const std::string relStr = NormalizeSlashes(rel.generic_string());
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

	std::string Asset(const std::string& fileName) {
		return (s_Layout == Layout::Repository ? "Assets\\" : "Resource\\Asset\\") + fileName;
	}

	std::string Shader(const std::string& fileName) {
		return (s_Layout == Layout::Repository ? "Engine/Shader/" : "Resource/Shader/") + fileName;
	}

	std::string Script(const std::string& fileName) {
		return (s_Layout == Layout::Repository ? "Assets\\Scripts\\" : "Resource\\Script\\") + fileName;
	}

	std::string Scene(const std::string& fileName) {
		return (s_Layout == Layout::Repository ? "Assets\\Scenes\\" : "Resource\\Asset\\Scenes\\") + fileName;
	}

	std::string ToRelativeAssetPath(const std::string& path) {
		return StripKnownPrefix(path, { "Assets/", "Resource/Asset/" });
	}

	std::string ToRelativeShaderPath(const std::string& path) {
		return StripKnownPrefix(path, { "Engine/Shader/", "Resource/Shader/" });
	}

	std::string ResolveScenePath(const std::string& sceneNameOrPath) {
		if (sceneNameOrPath.empty()) return "";

		std::error_code ec;
		// そのまま存在するファイルパスならそれを使う（エディタのファイルダイアログ等）
		if (std::filesystem::is_regular_file(std::filesystem::path(sceneNameOrPath), ec)) {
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
