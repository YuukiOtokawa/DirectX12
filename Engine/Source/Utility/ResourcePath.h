#pragma once

#include <filesystem>
#include <string>

#include "Engine/Public/EngineAPI.h"

// アセット・シェーダーの参照先ディレクトリ
// Repository  : リポジトリ内のフォルダを直接参照（エディタ用。Assets\ / Engine/Shader/）
// Distribution: 実行フォルダ直下の Resource フォルダを参照（製品用。Resource\Asset\ / Resource/Shader/）
//
// どちらを使うかは exe が起動時に決める（Engine::Initialize の引数）。
// EngineCore.lib はエディタと製品の両方の exe で共有するので、_DEBUG などのマクロでは切り替えられない。
//
// Distribution の Resource フォルダは、ビルド時にツール exe が生成する（Player.vcxproj の配布ターゲット）。
//   シェーダー: ShaderCompiler.exe が .hlsl から .cso とメタデータを作る
//   アセット  : AssetImporter.exe が .obj / .fbx を .meshbin に変換し、テクスチャはそのままコピーする
namespace EngineCore::ResourcePath {

	enum class Layout {
		Repository,
		Distribution,
	};

	ENGINE_API void SetLayout(Layout layout);
	ENGINE_API Layout GetLayout();

	// プロジェクトルート設定（UTF-8 パス、末尾スラッシュは正規化）
	ENGINE_API void SetProjectRoot(const std::string& projectRoot);
	ENGINE_API void ClearProjectRoot();
	ENGINE_API std::string GetProjectRoot();
	ENGINE_API bool HasProjectRoot();

	// エンジン標準ルート（exe 位置から Engine/Shader を上方探索して決定）
	ENGINE_API void SetEngineRoot(const std::string& engineRoot);
	ENGINE_API std::string GetEngineRoot();

	// プロジェクト固有のディレクトリ取得（プロジェクト未選択時は空文字）
	ENGINE_API std::string ProjectAssetsDir();   // <ProjectRoot>/Assets/
	ENGINE_API std::string ProjectScenesDir();   // <ProjectRoot>/Assets/Scenes/
	ENGINE_API std::string ProjectScriptsDir();  // <ProjectRoot>/Assets/Scripts/
	ENGINE_API std::string ProjectShadersDir();  // <ProjectRoot>/Assets/Shaders/
	ENGINE_API std::string ProjectSettingsDir(); // <ProjectRoot>/Settings/

	// 参照先ディレクトリを前に付けたパスを返す
	ENGINE_API std::string Asset(const std::string& fileName);
	ENGINE_API std::string Shader(const std::string& fileName);
	// Lua スクリプトのフォルダ（ScriptSystem::LoadScripts とホットリロードが使う）。Repository: Assets\Scripts\、Distribution: Resource\Script\
	// 製品（Player）はこのフォルダを読まず、exe に埋め込んだパックから読む（スクリプト機能の Phase 5）。Distribution の値は今は使われない
	ENGINE_API std::string Script(const std::string& fileName);
	// シーンファイル（.scene.yaml）のフォルダ。Repository: Assets\Scenes\、Distribution: Resource\Asset\Scenes\
	// AssetImporter が Assets\Scenes をそのまま Resource\Asset\Scenes にコピーするため、製品でも同じ相対パスで読める
	ENGINE_API std::string Scene(const std::string& fileName);

	// 任意のパスを Assets/ または Engine/Shader/ 基準の相対パス（'/' 区切り）に正規化する（シーン保存用）
	ENGINE_API std::string ToRelativeAssetPath(const std::string& path);
	ENGINE_API std::string ToRelativeShaderPath(const std::string& path);
	// シーン名（"Stage1", "Stages/Stage1", "Stage1.scene.yaml" など）または既存ファイルパスを実際のパスに解決する
	ENGINE_API std::string ResolveScenePath(const std::string& sceneNameOrPath);
	// スクリプト用：シーンフォルダ配下のシーン名のみを許可して解決する（".." 等で外に出る場合は空文字を返す）
	ENGINE_API std::string ResolveScenePathInScenesDir(const std::string& sceneName);
	// target が baseDir 配下にあるか検証する（".." トラバーサル防止）
	ENGINE_API bool IsPathUnderDirectory(const std::filesystem::path& target, const std::filesystem::path& baseDir);
	// シーンファイルのパスからシーン名（".scene.yaml" や ".yaml" を除いた名前）を取り出す
	ENGINE_API std::string ExtractSceneName(const std::string& filePath);

	// ツール exe が出力するファイルのパス。元ファイルのパスの拡張子を置き換えて作る
	// 例: "Resource/Shader/Bloom.hlsl" と "pixBlurH" → "Resource/Shader/Bloom.pixBlurH.cso"
	ENGINE_API std::string CompiledShader(const std::string& shaderFile, const std::string& entryPoint);
	// 例: "Resource/Shader/Bloom.hlsl" → "Resource/Shader/Bloom.shadermeta"
	ENGINE_API std::string ShaderMetadataFile(const std::string& shaderFile);
	// 例: "Resource\Asset\sky.obj" → "Resource\Asset\sky.meshbin"
	ENGINE_API std::string MeshBin(const std::string& modelFile);
}
