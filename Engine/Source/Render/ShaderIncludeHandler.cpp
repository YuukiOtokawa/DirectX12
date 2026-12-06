#include "ShaderIncludeHandler.h"

#include "Engine/Source/Utility/ResourcePath.h"

#include <fstream>

namespace EngineCore::Render {

	namespace {
		std::filesystem::path PathFromUtf8(const std::string& utf8) {
			return std::filesystem::path(reinterpret_cast<const char8_t*>(utf8.c_str()));
		}

		std::filesystem::path EngineShadersDirPath() {
			const std::string engineRoot = ResourcePath::GetEngineRoot();
			if (engineRoot.empty()) {
				return PathFromUtf8("Engine/Shader/");
			}
			if (engineRoot.back() == '/') {
				return PathFromUtf8(engineRoot + "Engine/Shader/");
			}
			return PathFromUtf8(engineRoot + "/Engine/Shader/");
		}
	}

	std::filesystem::path ResolveShaderIncludePath(
		const std::filesystem::path& currentDir,
		const std::string& includeName)
	{
		if (includeName.empty()) {
			return {};
		}

		const std::filesystem::path rel = PathFromUtf8(includeName);
		std::error_code ec;

		// 1. 現在のシェーダーファイルの親ディレクトリ
		if (!currentDir.empty()) {
			const std::filesystem::path cand = currentDir / rel;
			if (std::filesystem::is_regular_file(cand, ec)) {
				return cand;
			}
		}

		// 2. <ProjectRoot>/Assets/Shaders/（プロジェクト設定時）
		if (ResourcePath::HasProjectRoot()) {
			const std::filesystem::path cand = PathFromUtf8(ResourcePath::ProjectShadersDir()) / rel;
			if (std::filesystem::is_regular_file(cand, ec)) {
				return cand;
			}
		}

		// 3. <EngineRoot>/Engine/Shader/（エンジン標準ヘッダ）
		{
			const std::filesystem::path cand = EngineShadersDirPath() / rel;
			if (std::filesystem::is_regular_file(cand, ec)) {
				return cand;
			}
		}

		return {};
	}

	ShaderIncludeHandler::ShaderIncludeHandler(std::filesystem::path topLevelParentDir)
		: m_TopLevelParentDir(std::move(topLevelParentDir))
	{
	}

	ShaderIncludeHandler::~ShaderIncludeHandler() {
		for (const auto& [ptr, dir] : m_DataToDir) {
			delete[] static_cast<const char*>(ptr);
		}
		m_DataToDir.clear();
	}

	HRESULT __stdcall ShaderIncludeHandler::Open(
		D3D_INCLUDE_TYPE /*IncludeType*/,
		LPCSTR pFileName,
		LPCVOID pParentData,
		LPCVOID* ppData,
		UINT* pBytes)
	{
		if (!pFileName || !ppData || !pBytes) {
			return E_INVALIDARG;
		}
		*ppData = nullptr;
		*pBytes = 0;

		std::filesystem::path currentDir = m_TopLevelParentDir;
		if (pParentData != nullptr) {
			const auto it = m_DataToDir.find(pParentData);
			if (it != m_DataToDir.end()) {
				currentDir = it->second;
			}
		}

		const std::filesystem::path resolved = ResolveShaderIncludePath(currentDir, pFileName);
		if (resolved.empty()) {
			return E_FAIL;
		}

		std::ifstream ifs(resolved, std::ios::binary | std::ios::ate);
		if (!ifs.is_open()) {
			return E_FAIL;
		}

		const std::streampos endPos = ifs.tellg();
		if (endPos < 0) {
			return E_FAIL;
		}
		const size_t size = static_cast<size_t>(endPos);
		ifs.seekg(0, std::ios::beg);

		char* buffer = new char[size];
		if (size > 0 && !ifs.read(buffer, static_cast<std::streamsize>(size))) {
			delete[] buffer;
			return E_FAIL;
		}

		m_DataToDir.emplace(buffer, resolved.parent_path());
		*ppData = buffer;
		*pBytes = static_cast<UINT>(size);
		return S_OK;
	}

	HRESULT __stdcall ShaderIncludeHandler::Close(LPCVOID pData) {
		if (pData != nullptr) {
			m_DataToDir.erase(pData);
			delete[] static_cast<const char*>(pData);
		}
		return S_OK;
	}

}
