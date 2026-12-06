#pragma once

#include <d3dcommon.h>
#include <filesystem>
#include <string>
#include <unordered_map>

namespace EngineCore::Render {

	// シェーダーの #include を探索する共通ヘルパ
	// 探索順: (1) 現在のファイルの親ディレクトリ -> (2) <ProjectRoot>/Assets/Shaders/ -> (3) <EngineRoot>/Engine/Shader/
	std::filesystem::path ResolveShaderIncludePath(
		const std::filesystem::path& currentDir,
		const std::string& includeName);

	// プロジェクト固有シェーダーからエンジン標準ヘッダ（Common.hlsli 等）を #include するための ID3DInclude 実装
	class ShaderIncludeHandler final : public ID3DInclude {
		std::filesystem::path m_TopLevelParentDir;
		std::unordered_map<LPCVOID, std::filesystem::path> m_DataToDir;

	public:
		explicit ShaderIncludeHandler(std::filesystem::path topLevelParentDir);
		~ShaderIncludeHandler();

		ShaderIncludeHandler(const ShaderIncludeHandler&) = delete;
		ShaderIncludeHandler& operator=(const ShaderIncludeHandler&) = delete;

		HRESULT __stdcall Open(
			D3D_INCLUDE_TYPE IncludeType,
			LPCSTR pFileName,
			LPCVOID pParentData,
			LPCVOID* ppData,
			UINT* pBytes) override;

		HRESULT __stdcall Close(LPCVOID pData) override;
	};

}
