#pragma once
#include "Engine/Source/Utility/VectorClass.h"
#include <string>
#include <vector>
#include <memory>
#include <unordered_map>
#include "Engine/Public/EngineAPI.h"
#include "ShaderMetadata.h"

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

    // マテリアルの値はシェーダーの b3 cbuffer の宣言で決まる（エンジンは固定の構造体を持たない）。
    // 値はシェーダーメタデータのレイアウトに従ってプロパティバッファに置き、名前で読み書きする。
    // 標準のPBRの値（BaseColor など）は Engine/Shader/StandardMaterial.hlsli を参照
    class ENGINE_API Material
    {
    private:
        std::string m_Name;
        std::string m_ShaderName;
        std::string m_ShaderFilePath;
        // 元の大文字小文字を保持した絶対パス。非アセット（組み込みデフォルトやポストプロセス用）は空文字
        std::string m_AssetPath;
        bool m_IsReadOnly = false;
        bool m_IsDirty = false;

        // b3 に送るプロパティバッファと、それを作ったときのレイアウト。b3 の無いシェーダーでは両方空。
        // RenderManager のメタデータは PSO を作るたびに読み直されて差し替わるので、
        // バッファと必ず一致するようにレイアウトを自分で持つ
        std::vector<uint8_t> m_PropertyBuffer;
        std::vector<ShaderProperty> m_Properties;
        std::shared_ptr<EngineCore::Render::Types::TEXTURE> m_TextureBaseColor;

        // 動的テクスチャ（register space1）
        std::unordered_map<std::string, std::shared_ptr<EngineCore::Render::Types::TEXTURE>> m_Textures;
        std::shared_ptr<unsigned int> m_TextureBlock; // RAII: デリータでブロック解放

        void EnsureTextureBlock();   // 遅延でブロック確保
        void ApplyTextureSlots();    // メタデータに従い全スロットを反映

    public:
        // 既定のシェーダーは Geometry.hlsl
        Material();
        Material(const std::string& name);
        ~Material();

        const std::string& GetName() const { return m_Name; }
        void SetName(const std::string& name) { m_Name = name; }

        const std::string& GetAssetPath() const { return m_AssetPath; }
        void SetAssetPath(const std::string& path) { m_AssetPath = path; }

        bool IsReadOnly() const { return m_IsReadOnly; }
        void SetReadOnly(bool readOnly) { m_IsReadOnly = readOnly; }

        bool IsDirty() const { return m_IsDirty; }
        void MarkDirty() {
            if (!m_IsReadOnly) {
                m_IsDirty = true;
            }
        }
        void ClearDirty() { m_IsDirty = false; }

        // プロパティバッファを新しいシェーダーのレイアウトで作り直す。
        // 前のレイアウトと名前・型が同じプロパティは値を引き継ぎ、それ以外は [Default] の値になる
        // （同じシェーダーを選び直したときも、cbuffer の並びが変わっていれば正しく引き継ぐ）
        void SetShader(const std::string& shaderName);
        const std::string& GetShaderName() const { return m_ShaderName; }

        // パスを設定し、ファイル名(拡張子なし)をシェーダー名として SetShader する
        void SetShaderFile(const std::string& path);
        const std::string& GetShaderFilePath() const { return m_ShaderFilePath; }

        // ベースカラーおよび動的テクスチャをすべて遅延解放してクリアし、確保済みブロックのスロットをダミーに戻す
        void ClearTextures();
        // プロパティバッファとレイアウトを空にする（直後に SetShaderFile を呼ぶと旧値を引き継がず [Default] で再初期化される）
        void ResetProperties();

        const void* GetBufferData() const { return m_PropertyBuffer.data(); }
        size_t GetBufferSize() const { return m_PropertyBuffer.size(); }
        // バッファのレイアウト（SetShader した時点のシェーダーメタデータの properties）
        const std::vector<ShaderProperty>& GetProperties() const { return m_Properties; }

        void SetTextureBaseColor(std::shared_ptr<EngineCore::Render::Types::TEXTURE> texture);
        const EngineCore::Render::Types::TEXTURE* GetTextureBaseColor() const;

        // 動的テクスチャ（register space1）
        void SetTexture(const std::string& name, std::shared_ptr<EngineCore::Render::Types::TEXTURE> texture);
        const EngineCore::Render::Types::TEXTURE* GetTexture(const std::string& name) const;
        bool HasTextureBlock() const { return m_TextureBlock != nullptr; }
        unsigned int GetTextureBlock() const { return m_TextureBlock ? *m_TextureBlock : 0; }

        // シェーダーに無い名前・型の Set は何もしない。Get は 0 を返す
        void SetFloat(const std::string& name, float value);
        float GetFloat(const std::string& name) const;
        void SetVector(const std::string& name, const Vector4& value);
        Vector4 GetVector(const std::string& name) const;
    };
}
