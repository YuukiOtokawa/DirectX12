#pragma once

#include <memory>
#include <string>
#include <vector>

#include "Engine/Public/EngineAPI.h"

namespace EngineCore::Render {
    class Material;
}

// マテリアルアセット（.mat.yaml）の読み込み・共有キャッシュ・保存・リロード管理
namespace EngineCore::Asset {

    // .mat.yaml を読み込み共有キャッシュに登録して返す（絶対パス・Assets 相対パス両対応）。
    // 前提: RenderManager 初期化後に呼ぶこと（未初期化時・ファイル不在・構文エラー時は警告を出して nullptr を返しキャッシュ登録しない）。
    ENGINE_API std::shared_ptr<Render::Material> LoadMaterial(const std::string& filePath);

    // キャッシュ済みマテリアルを m_AssetPath へ保存し dirty をクリアする
    ENGINE_API bool SaveMaterial(const std::shared_ptr<Render::Material>& material);

    // 指定パスへマテリアル内容を .mat.yaml として書き出す（新規作成テンプレート出力にも使用）
    ENGINE_API bool SaveMaterialToFile(const std::string& filePath, const Render::Material& material);

    // ディスクの .mat.yaml から同一 Material インスタンスをインプレースで完全再読み込みする。
    // ファイル不在・パース失敗時は既存メモリ状態を一切変更せず false を返す。
    ENGINE_API bool ReloadMaterial(const std::shared_ptr<Render::Material>& material);

    // シェーダーホットリロード時に、同一シェーダーを参照中のキャッシュ済みマテリアルを再同期する
    // （値は名前・型一致で引き継ぎ、dirty 状態は変更しない）
    ENGINE_API void RefreshMaterialsUsingShader(const std::string& shaderFilePath);

    // 組み込みデフォルトマテリアル（Geometry.hlsl / ReadOnly / AssetPath 空）を遅延生成して返す。
    // 前提: RenderManager 初期化後に呼ぶこと（未初期化時は警告を出して nullptr を返しキャッシュ登録しない）。
    ENGINE_API std::shared_ptr<Render::Material> GetDefaultMaterial();

    // 未保存変更のあるキャッシュ済みマテリアル一覧と有無
    ENGINE_API std::vector<std::shared_ptr<Render::Material>> GetDirtyMaterials();
    ENGINE_API bool HasDirtyMaterials();

    // 単体ファイルおよびフォルダの移動・リネームをキャッシュと AssetPath へ反映する
    ENGINE_API void NotifyMaterialMoved(const std::string& oldPath, const std::string& newPath);

    // 単体ファイルおよびフォルダ配下の削除をキャッシュから除去する
    ENGINE_API void NotifyMaterialDeleted(const std::string& path);

    // キャッシュおよび組み込みデフォルトマテリアルを解放する（RenderManager 破棄前に呼ぶこと）
    ENGINE_API void ClearMaterialCache();

}
