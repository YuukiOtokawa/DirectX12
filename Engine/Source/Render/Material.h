#pragma once
#include "Engine/Source/Utility/VectorClass.h"
#include <string>
#include <vector>
#include <memory>
#include <unordered_map>
#include "Engine/Public/EngineAPI.h"

namespace EngineCore::Render {

    enum class RenderPassType {
        DeferredOpaque,      // G-Buffer pass
        ForwardOpaque,       // Forward pass, opaque (depth write on)
        ForwardTransparent,  // Forward pass, transparent (depth write off, blend on)
        PostProcess          // Post-process pass (depth test/write off, blend off)
    };

    // ラスタライザのカリング。PSO の設定なので、シェーダー×パス種別×CullMode ごとに PSO が作られる
    enum class CullMode {
        None,   // 両面を描く
        Front,  // 表面を捨てて裏面だけ描く（ボリュームの中にカメラが入る場合など）
        Back    // 裏面を捨てる（既定）
    };

    namespace Types {
        struct TEXTURE;
    }

    // シェーダー定数バッファ用およびファイルIO用のPOD構造体
    struct MaterialConstant
    {
        Vector4     BaseColor = {1, 1, 1, 1};
        Vector4     EmissionColor = {0, 0, 0, 1};
        float       Metallic;
        float       Specular;
        float       Roughness;
        float       NormalWeight; // HLSL 側とのアライメント統一用
    };

    class ENGINE_API Material
    {
    private:
        std::string m_Name;
        std::string m_ShaderName;
        std::string m_ShaderFilePath;
        RenderPassType m_RenderPassType;
        CullMode m_CullMode = CullMode::Back;

        // 互換用メンバ（同期される）
        Vector4     m_BaseColor;
        Vector4     m_EmissionColor;
        float       m_Metallic;
        float       m_Specular;
        float       m_Roughness;
        float       m_NormalWeight;

        // 動的プロパティバッファ
        std::vector<uint8_t> m_PropertyBuffer;
        std::shared_ptr<EngineCore::Render::Types::TEXTURE> m_TextureBaseColor;

        // 動的テクスチャ（register space1）
        std::unordered_map<std::string, std::shared_ptr<EngineCore::Render::Types::TEXTURE>> m_Textures;
        std::shared_ptr<unsigned int> m_TextureBlock; // RAII: デリータでブロック解放

        void EnsureTextureBlock();   // 遅延でブロック確保
        void ApplyTextureSlots();    // メタデータに従い全スロットを反映

    public:
        Material();
        Material(const std::string& name);
        Material(const MaterialConstant& constantData);
        ~Material();

        const std::string& GetName() const { return m_Name; }
        void SetName(const std::string& name) { m_Name = name; }

        const Vector4& GetBaseColor() const { return m_BaseColor; }
        void SetBaseColor(const Vector4& color);

        const Vector4& GetEmissionColor() const { return m_EmissionColor; }
        void SetEmissionColor(const Vector4& color);

        float GetMetallic() const { return m_Metallic; }
        void SetMetallic(float metallic);

        float GetSpecular() const { return m_Specular; }
        void SetSpecular(float specular);

        float GetRoughness() const { return m_Roughness; }
        void SetRoughness(float roughness);

        float GetNormalWeight() const { return m_NormalWeight; }
        void SetNormalWeight(float weight);

        // 新規追加 API
        RenderPassType GetRenderPassType() const { return m_RenderPassType; }
        void SetRenderPassType(RenderPassType type) { m_RenderPassType = type; }

        // PSO は描画時に引き直されるので、変えるだけでよい
        CullMode GetCullMode() const { return m_CullMode; }
        void SetCullMode(CullMode mode) { m_CullMode = mode; }

        void SetShader(const std::string& shaderName);
        const std::string& GetShaderName() const { return m_ShaderName; }
        
        // パスを設定し、ファイル名(拡張子なし)をシェーダー名として SetShader する
        void SetShaderFile(const std::string& path);
        const std::string& GetShaderFilePath() const { return m_ShaderFilePath; }

        const void* GetBufferData() const { return m_PropertyBuffer.data(); }
        size_t GetBufferSize() const { return m_PropertyBuffer.size(); }

        void SetTextureBaseColor(std::shared_ptr<EngineCore::Render::Types::TEXTURE> texture);
        const EngineCore::Render::Types::TEXTURE* GetTextureBaseColor() const;

        // 動的テクスチャ（register space1）
        void SetTexture(const std::string& name, std::shared_ptr<EngineCore::Render::Types::TEXTURE> texture);
        const EngineCore::Render::Types::TEXTURE* GetTexture(const std::string& name) const;
        bool HasTextureBlock() const { return m_TextureBlock != nullptr; }
        unsigned int GetTextureBlock() const { return m_TextureBlock ? *m_TextureBlock : 0; }

        void SetFloat(const std::string& name, float value);
        float GetFloat(const std::string& name) const;
        void SetVector(const std::string& name, const Vector4& value);
        Vector4 GetVector(const std::string& name) const;

        void UpdateBufferFromLegacyMembers();
        void UpdateLegacyMembersFromBuffer();

        // 定数バッファ用の構造体に変換
        MaterialConstant GetConstantData() const;
        void SetFromConstant(const MaterialConstant& data);
    };
}
