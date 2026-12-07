#include "MaterialYaml.h"

#include <filesystem>
#include <utility>

#include "Engine/Source/Render/Material.h"
#include "Engine/Source/Render/RenderManager.h"
#include "Engine/Source/Render/ShaderMetadata.h"
#include "Engine/Source/Utility/Log.h"
#include "Engine/Source/Utility/ResourcePath.h"

namespace EngineCore::Asset::MaterialYaml {

    namespace {
        std::filesystem::path PathFromUtf8(const std::string& utf8) {
            return std::filesystem::path(reinterpret_cast<const char8_t*>(utf8.c_str()));
        }
    }

    void EmitVector2(YAML::Emitter& out, const Vector2& v) {
        out << YAML::Flow << YAML::BeginSeq << v.x << v.y << YAML::EndSeq;
    }

    void EmitVector3(YAML::Emitter& out, const Vector3& v) {
        out << YAML::Flow << YAML::BeginSeq << v.x << v.y << v.z << YAML::EndSeq;
    }

    void EmitVector4(YAML::Emitter& out, const Vector4& v) {
        out << YAML::Flow << YAML::BeginSeq << v.x << v.y << v.z << v.w << YAML::EndSeq;
    }

    bool ReadVector3(const YAML::Node& node, Vector3& out) {
        if (!node || !node.IsSequence() || node.size() < 3) {
            return false;
        }
        out.x = node[0].as<float>();
        out.y = node[1].as<float>();
        out.z = node[2].as<float>();
        return true;
    }

    bool ReadVector4(const YAML::Node& node, Vector4& out) {
        if (!node || !node.IsSequence() || node.size() < 2) {
            return false;
        }
        out.x = node[0].as<float>();
        out.y = node[1].as<float>();
        out.z = (node.size() >= 3) ? node[2].as<float>() : 0.0f;
        out.w = (node.size() >= 4) ? node[3].as<float>() : 0.0f;
        return true;
    }

    std::string ResolveAssetForLoad(const std::string& storedPath) {
        if (storedPath.empty()) {
            return "";
        }
        if (PathFromUtf8(storedPath).is_absolute()) {
            return storedPath;
        }
        return ResourcePath::Asset(storedPath);
    }

    std::string ResolveShaderForLoad(const std::string& storedPath) {
        if (storedPath.empty()) {
            return "";
        }
        if (PathFromUtf8(storedPath).is_absolute()) {
            return storedPath;
        }
        return ResourcePath::Shader(storedPath);
    }

    void EmitMaterialPropertiesAndTextures(YAML::Emitter& out, const Render::Material& mat) {
        auto* renderManager = Render::RenderManager::GetInstance();
        const Render::ShaderMetadata* meta = (renderManager && !mat.GetShaderName().empty())
            ? renderManager->GetShaderMetadata(mat.GetShaderName())
            : nullptr;

        // 値はマテリアル自身のレイアウトで書く（バッファと必ず一致する）
        if (const auto& properties = mat.GetProperties(); !properties.empty()) {
            out << YAML::Key << "properties" << YAML::Value << YAML::BeginMap;
            for (const auto& prop : properties) {
                out << YAML::Key << prop.name << YAML::Value;
                if (prop.type == "float") {
                    out << mat.GetFloat(prop.name);
                } else if (prop.type == "float2") {
                    const Vector4 v = mat.GetVector(prop.name);
                    EmitVector2(out, Vector2(v.x, v.y));
                } else if (prop.type == "float3") {
                    const Vector4 v = mat.GetVector(prop.name);
                    EmitVector3(out, Vector3(v.x, v.y, v.z));
                } else {
                    EmitVector4(out, mat.GetVector(prop.name));
                }
            }
            out << YAML::EndMap;
        }

        if (meta && !meta->textures.empty()) {
            bool hasAnyTexture = false;
            for (const auto& tex : meta->textures) {
                const auto* t = mat.GetTexture(tex.name);
                if (t && !t->FilePath.empty()) {
                    hasAnyTexture = true;
                    break;
                }
            }
            if (hasAnyTexture) {
                out << YAML::Key << "textures" << YAML::Value << YAML::BeginMap;
                for (const auto& tex : meta->textures) {
                    const auto* t = mat.GetTexture(tex.name);
                    if (t && !t->FilePath.empty()) {
                        out << YAML::Key << tex.name << YAML::Value << ResourcePath::ToRelativeAssetPath(t->FilePath);
                    }
                }
                out << YAML::EndMap;
            }
        }
    }

    void ReadMaterialPropertiesAndTextures(const YAML::Node& node, Render::Material& mat, bool allowLegacyKeys) {
        if (!node || !node.IsMap()) {
            return;
        }

        auto* renderManager = Render::RenderManager::GetInstance();
        const Render::ShaderMetadata* meta = (renderManager && !mat.GetShaderName().empty())
            ? renderManager->GetShaderMetadata(mat.GetShaderName())
            : nullptr;

        // シェーダーに無い名前は読まない（Unlit に保存されていた標準の値など）。次に保存すると消える
        auto readProperty = [&mat](const Render::ShaderProperty& prop, const YAML::Node& valNode) {
            try {
                if (prop.type == "float") {
                    mat.SetFloat(prop.name, valNode.as<float>());
                } else {
                    Vector4 v;
                    if (ReadVector4(valNode, v)) {
                        mat.SetVector(prop.name, v);
                    }
                }
            } catch (const YAML::Exception&) {
                Log::Write(Log::Level::Warning, "[Material] Invalid material property value for '" + prop.name + "'");
            }
        };

        if (const YAML::Node propsNode = node["properties"]; propsNode && propsNode.IsMap()) {
            for (const auto& prop : mat.GetProperties()) {
                if (const YAML::Node valNode = propsNode[prop.name]) {
                    readProperty(prop, valNode);
                }
            }
        } else if (allowLegacyKeys) {
            // 旧形式（メタデータが無いときに個別キーで保存していたもの）。標準の名前に読み替える
            static const std::pair<const char*, const char*> kLegacyKeys[] = {
                { "baseColor", "BaseColor" },
                { "emissionColor", "EmissionColor" },
                { "metallic", "Metallic" },
                { "specular", "Specular" },
                { "roughness", "Roughness" },
                { "normalWeight", "NormalWeight" },
            };
            for (const auto& [key, name] : kLegacyKeys) {
                const YAML::Node valNode = node[key];
                if (!valNode) {
                    continue;
                }
                for (const auto& prop : mat.GetProperties()) {
                    if (prop.name == name) {
                        readProperty(prop, valNode);
                        break;
                    }
                }
            }
        }

        if (const YAML::Node texsNode = node["textures"]; meta && texsNode && texsNode.IsMap() && renderManager) {
            for (const auto& tex : meta->textures) {
                const YAML::Node pathNode = texsNode[tex.name];
                if (!pathNode || !pathNode.IsScalar()) {
                    continue;
                }
                const std::string stored = pathNode.as<std::string>();
                if (stored.empty()) {
                    continue;
                }
                const std::string resolved = ResolveAssetForLoad(stored);
                if (auto loaded = renderManager->LoadTexture(resolved.c_str())) {
                    mat.SetTexture(tex.name, std::move(loaded));
                }
            }
        }
    }

}
