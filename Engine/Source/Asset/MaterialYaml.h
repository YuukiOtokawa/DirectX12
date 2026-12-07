#pragma once

// EngineCore 内部用ヘッダ（yaml-cpp を含むため外部モジュールからはインクルードしないこと）

#include <string>

#include <yaml-cpp/yaml.h>

#include "Engine/Source/Utility/VectorClass.h"

namespace EngineCore::Render {
    class Material;
}

namespace EngineCore::Asset::MaterialYaml {

    void EmitVector2(YAML::Emitter& out, const Vector2& v);
    void EmitVector3(YAML::Emitter& out, const Vector3& v);
    void EmitVector4(YAML::Emitter& out, const Vector4& v);

    bool ReadVector3(const YAML::Node& node, Vector3& out);
    bool ReadVector4(const YAML::Node& node, Vector4& out);

    // 相対パスを既存の ResourcePath::Asset / ResourcePath::Shader で解決する
    std::string ResolveAssetForLoad(const std::string& storedPath);
    std::string ResolveShaderForLoad(const std::string& storedPath);

    // マテリアルの properties（b3）および textures（space1）を YAML マップのキー/値として出力する
    void EmitMaterialPropertiesAndTextures(YAML::Emitter& out, const Render::Material& mat);

    // YAML マップからマテリアルの properties（b3）および textures（space1）を読み込む
    // allowLegacyKeys = true のときは properties 未定義時に旧個別キー（baseColor 等）へフォールバックする
    void ReadMaterialPropertiesAndTextures(const YAML::Node& node, Render::Material& mat, bool allowLegacyKeys = false);

}
