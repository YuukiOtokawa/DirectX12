#include "Material.h"
#include "RenderManager.h"
#include "Engine/Source/Utility/Log.h"
#include "Engine/Source/Utility/ResourcePath.h"
#include <filesystem>
#include <cstring>

namespace EngineCore::Render {

    namespace {
        // シェーダー未設定・メタデータ未登録なら nullptr
        const ShaderMetadata* FindMetadata(const std::string& shaderName) {
            if (shaderName.empty()) return nullptr;
            auto renderManager = RenderManager::GetInstance();
            return renderManager ? renderManager->GetShaderMetadata(shaderName) : nullptr;
        }

        bool IsVectorType(const std::string& type) {
            return type == "float2" || type == "float3" || type == "float4";
        }

        // 名前と型の分類（float / ベクトル）が合うプロパティ。無ければ nullptr
        const ShaderProperty* FindProperty(const std::vector<ShaderProperty>& properties, const std::string& name, bool vector) {
            for (auto& prop : properties) {
                if (prop.name != name) continue;
                if (vector ? IsVectorType(prop.type) : prop.type == "float") return &prop;
            }
            return nullptr;
        }

        // バッファに収まっているか（メタデータとバッファの大きさがずれていても範囲外に書かない）
        bool Fits(const ShaderProperty& prop, const std::vector<uint8_t>& buffer) {
            return prop.offset + prop.size <= buffer.size();
        }
    }

    Material::Material()
        : Material(std::string()) {}

    Material::Material(const std::string& name)
        : m_Name(name)
    {
        // シェーダー名が空の状態は作らない。RenderManager はコンポーネントより先に作られている
        // （無いときはメタデータが読めず、プロパティバッファは空のままになる）
        SetShaderFile(EngineCore::ResourcePath::Shader("Geometry.hlsl"));
    }

    Material::~Material() {}

    void Material::SetShader(const std::string& shaderName) {
        // 引き継ぎ用に、今のバッファとそのレイアウトを控える（RenderManager のメタデータは差し替わっている場合がある）
        const std::vector<uint8_t> oldBuffer = std::move(m_PropertyBuffer);
        const std::vector<ShaderProperty> oldProperties = std::move(m_Properties);
        m_PropertyBuffer.clear();
        m_Properties.clear();

        m_ShaderName = shaderName;
        const ShaderMetadata* meta = FindMetadata(shaderName);
        if (!meta) {
            Log::Write(Log::Level::Warning, "Shader metadata of '" + shaderName + "' is not loaded; material has no properties");
            return;
        }

        // 大きさ0（b3 が無い）は「マテリアルの値なし」で正常。上限を超えるときだけ、描かれないことをここで1回記録する
        if (meta->totalSize != 0 && !RenderManager::IsValidConstantSize(meta->totalSize)) {
            Log::Write(Log::Level::Error, "Material constant buffer of shader '" + shaderName + "' is " + std::to_string(meta->totalSize) +
                " bytes (must be 1.." + std::to_string(ConstantBufferRing::SLOT_SIZE) + "); objects using it are not drawn");
        }

        m_Properties = meta->properties;
        m_PropertyBuffer.assign(meta->totalSize, 0);
        for (auto& prop : m_Properties) {
            if (!Fits(prop, m_PropertyBuffer)) continue;
            uint8_t* dst = m_PropertyBuffer.data() + prop.offset;

            // 前のレイアウトに同じ名前・同じ型があれば値を引き継ぐ
            const ShaderProperty* old = nullptr;
            for (auto& p : oldProperties) {
                if (p.name == prop.name && p.type == prop.type) { old = &p; break; }
            }
            if (old && Fits(*old, oldBuffer)) {
                memcpy(dst, oldBuffer.data() + old->offset, prop.size);
                continue;
            }

            // [Default] の値（float は x、float2/float3 は先頭の成分だけ）
            memcpy(dst, &prop.defaultValue, prop.size);
        }

        // ブロックは「テクスチャが実際に割り当て済みのとき」または「既にブロックを確保済みのとき」に反映する（遅延確保）。
        // シーン初期化時の SetShader では未割当なので確保しない
        // （この時点ではダミーテクスチャが未生成で、確保すると不正ディスクリプタになる）。
        if (!meta->textures.empty()) {
            if (!m_Textures.empty()) {
                EnsureTextureBlock();
            }
            if (m_TextureBlock) {
                ApplyTextureSlots();
            }
        }
    }

    void Material::SetShaderFile(const std::string& path) {
        m_ShaderFilePath = path;
        // PSOより先にマテリアルを構成するので、メタデータだけ先に読んでおく
        auto renderManager = RenderManager::GetInstance();
        if (renderManager) {
            renderManager->EnsureShaderMetadata(path);
        }
        SetShader(std::filesystem::path(path).stem().string());
    }

    void Material::ClearTextures() {
        auto rm = RenderManager::GetInstance();
        if (m_TextureBaseColor) {
            if (rm) {
                rm->DeferReleaseTexture(m_TextureBaseColor);
            }
            m_TextureBaseColor.reset();
        }
        for (auto& [name, tex] : m_Textures) {
            if (tex && rm) {
                rm->DeferReleaseTexture(tex);
            }
        }
        m_Textures.clear();
        if (m_TextureBlock) {
            ApplyTextureSlots();
        }
    }

    void Material::ResetProperties() {
        m_PropertyBuffer.clear();
        m_Properties.clear();
    }

    void Material::SetTextureBaseColor(std::shared_ptr<EngineCore::Render::Types::TEXTURE> texture) {
        // 同じフレームで記録済みの描画や前のフレームが使っているので、即解放せず遅延解放へ回す（SetTexture と同じ）
        auto rm = RenderManager::GetInstance();
        if (m_TextureBaseColor && m_TextureBaseColor != texture && rm) {
            rm->DeferReleaseTexture(m_TextureBaseColor);
        }
        m_TextureBaseColor = std::move(texture);
    }

    const EngineCore::Render::Types::TEXTURE* Material::GetTextureBaseColor() const {
        return m_TextureBaseColor.get();
    }

    void Material::EnsureTextureBlock() {
        if (m_TextureBlock) return;
        auto rm = RenderManager::GetInstance();
        if (!rm) return;
        unsigned int base = rm->AllocateMaterialTextureBlock();
        // 枯渇時はブロックを持たず、既定ブロックで描かれる（ログは RenderManager 側で記録済み）
        if (base == EngineCore::Render::Types::INVALID_DESCRIPTOR_INDEX) return;
        m_TextureBlock = std::shared_ptr<unsigned int>(new unsigned int(base), [](unsigned int* p) {
            if (auto rm = RenderManager::GetInstance()) rm->FreeMaterialTextureBlock(*p);
            delete p;
        });
    }

    void Material::ApplyTextureSlots() {
        auto rm = RenderManager::GetInstance();
        if (!rm || !m_TextureBlock || m_ShaderName.empty()) return;
        const ShaderMetadata* meta = rm->GetShaderMetadata(m_ShaderName);
        if (!meta) return;
        for (auto& t : meta->textures) {
            auto it = m_Textures.find(t.name);
            ID3D12Resource* res = (it != m_Textures.end() && it->second) ? it->second->Resource.Get() : nullptr;
            rm->SetMaterialBlockSlot(*m_TextureBlock, t.registerIndex, res); // nullptrはダミーで埋まる
        }
    }

    void Material::SetTexture(const std::string& name, std::shared_ptr<EngineCore::Render::Types::TEXTURE> texture) {
        auto rm = RenderManager::GetInstance();
        // 既存テクスチャを置き換える場合、GPU使用中の可能性があるため即解放せず遅延解放へ回す
        auto existing = m_Textures.find(name);
        if (existing != m_Textures.end() && existing->second && existing->second != texture && rm) {
            rm->DeferReleaseTexture(existing->second);
        }
        m_Textures[name] = texture;
        if (!rm || m_ShaderName.empty()) return;
        const ShaderMetadata* meta = rm->GetShaderMetadata(m_ShaderName);
        if (!meta) return;
        for (auto& t : meta->textures) {
            if (t.name == name) {
                EnsureTextureBlock();
                if (!m_TextureBlock) break; // ブロックの枯渇
                rm->SetMaterialBlockSlot(*m_TextureBlock, t.registerIndex, texture ? texture->Resource.Get() : nullptr);
                break;
            }
        }
    }

    const EngineCore::Render::Types::TEXTURE* Material::GetTexture(const std::string& name) const {
        auto it = m_Textures.find(name);
        return (it != m_Textures.end()) ? it->second.get() : nullptr;
    }

    void Material::SetFloat(const std::string& name, float value) {
        const ShaderProperty* prop = FindProperty(m_Properties, name, false);
        if (!prop || !Fits(*prop, m_PropertyBuffer)) return;
        memcpy(m_PropertyBuffer.data() + prop->offset, &value, sizeof(float));
    }

    float Material::GetFloat(const std::string& name) const {
        const ShaderProperty* prop = FindProperty(m_Properties, name, false);
        if (!prop || !Fits(*prop, m_PropertyBuffer)) return 0.0f;
        float value = 0.0f;
        memcpy(&value, m_PropertyBuffer.data() + prop->offset, sizeof(float));
        return value;
    }

    void Material::SetVector(const std::string& name, const Vector4& value) {
        const ShaderProperty* prop = FindProperty(m_Properties, name, true);
        if (!prop || !Fits(*prop, m_PropertyBuffer)) return;
        // prop.size 分だけ書き込む（float2/float3 は未使用成分を切り捨て）
        memcpy(m_PropertyBuffer.data() + prop->offset, &value, prop->size);
    }

    Vector4 Material::GetVector(const std::string& name) const {
        const ShaderProperty* prop = FindProperty(m_Properties, name, true);
        if (!prop || !Fits(*prop, m_PropertyBuffer)) return Vector4(0, 0, 0, 0);
        Vector4 value(0, 0, 0, 0);
        memcpy(&value, m_PropertyBuffer.data() + prop->offset, prop->size);
        return value;
    }
}
