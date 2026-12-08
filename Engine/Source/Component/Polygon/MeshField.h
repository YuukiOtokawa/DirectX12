#pragma once
#include "MeshFilter.h"

#include <DirectXMath.h>
#include <memory>
#include <vector>

namespace EngineCore::General {

    struct FieldTerrainParams {
        int seed = 0;
        float noiseScale = 0.001f;
        float heightScale = 1000.0f;
        int octaves = 10;
        bool invertHeight = true;

        bool operator==(const FieldTerrainParams& o) const {
            return seed == o.seed &&
                   noiseScale == o.noiseScale &&
                   heightScale == o.heightScale &&
                   octaves == o.octaves &&
                   invertHeight == o.invertHeight;
        }
        bool operator!=(const FieldTerrainParams& o) const { return !(*this == o); }
    };

    struct TerrainChunk {
        int cx = 0;
        int cy = 0;
        int x0 = 0;
        int y0 = 0;
        int x1 = 0;
        int y1 = 0;
        int baseVertexLocation = 0;
        bool isStandard = false;
        int customIbIndex = -1; // -1 のときは共有 LOD+ステッチ IB を使用
        DirectX::XMFLOAT3 boundsMin{ 0.0f, -1000.0f, 0.0f };
        DirectX::XMFLOAT3 boundsMax{ 0.0f, 1000.0f, 0.0f };
    };

    class ENGINE_API MeshField : public MeshFilter {
        REGISTER_COMPONENT(MeshField)
    public:
        static constexpr int kChunkQuads = 32;
        static constexpr int kLodCount = 4;
        static constexpr unsigned int kStitchSouth = 1u << 0; // ly == 0 (neighbor cy - 1)
        static constexpr unsigned int kStitchNorth = 1u << 1; // ly == quadsY (neighbor cy + 1)
        static constexpr unsigned int kStitchWest  = 1u << 2; // lx == 0 (neighbor cx - 1)
        static constexpr unsigned int kStitchEast  = 1u << 3; // lx == quadsX (neighbor cx + 1)
        static constexpr int kStitchVariantCount = 16;
        static constexpr float kFallbackHeightMargin = 1000.0f;
        static constexpr float kDefaultLodDistances[kLodCount - 1] = { 100.0f, 250.0f, 600.0f };

        MeshField();
        ~MeshField() override;

        void CreateMesh(int NumVertexX, int NumVertexY);
        int GetNumVertexX() const { return m_NumVertexX; }
        int GetNumVertexY() const { return m_NumVertexY; }
        int GetChunkCountX() const { return m_ChunkCountX; }
        int GetChunkCountY() const { return m_ChunkCountY; }

        // チャンク描画リソース（エッジステッチング対応・スカートなし）
        bool HasChunks() const;
        const EngineCore::Render::Types::VERTEX_BUFFER* GetSharedVertexBuffer() const;
        const std::vector<TerrainChunk>& GetChunks() const { return m_Chunks; }
        bool GetChunkIndexBuffer(
            const TerrainChunk& chunk,
            int lod,
            unsigned int stitchMask,
            const EngineCore::Render::Types::INDEX_BUFFER*& outBuffer,
            unsigned int& outIndexCount) const;

        // 地形生成パラメータ・GPU 再ベイク制御
        const FieldTerrainParams& GetTerrainParams() const { return m_TerrainParams; }
        void SetTerrainParams(const FieldTerrainParams& params);
        void RandomizeTerrainSeed();
        void RegenerateTerrain();
        float GetEffectiveFallbackHeightMargin() const;

        // ベイク済みハイトマップの高さ範囲が取得可能ならチャンク AABB を更新する
        bool TryRefreshChunkHeightBounds();
        bool HasBakedHeightBounds() const { return m_ChunkHeightsBaked; }
        bool GetChunkHeightBoundsSummary(float& outMinY, float& outMaxY) const;

        // フラスタムカリング・デバッグ診断状態
        bool IsFrustumCullingEnabled() const { return m_EnableFrustumCulling; }
        void SetFrustumCullingEnabled(bool enabled) { m_EnableFrustumCulling = enabled; }
        void SetLastUsesFieldShader(bool uses) { m_LastUsesFieldShader = uses; }
        bool GetLastUsesFieldShader() const { return m_LastUsesFieldShader; }

        // LOD 選択・調整プロパティ
        int SelectLodForDistance(float worldDistance) const;
        float GetLodDistanceScale() const { return m_LodDistanceScale; }
        void SetLodDistanceScale(float scale);
        int GetForcedLod() const { return m_ForcedLod; }
        void SetForcedLod(int lod);

        // フレーム統計（直近メインパスの描画チャンク数 / 総チャンク数）
        int GetTotalChunks() const { return m_TotalChunks; }
        int GetLastDrawnChunks() const { return m_LastDrawnChunks; }
        void SetLastDrawnChunks(int count) { m_LastDrawnChunks = count; }

    private:
        // D3D12 バッファ型を公開ヘッダから隠蔽し、まとめて DeferRelease するための内部構造体
        struct ChunkGpuResources;

        void ReleaseGpuResources();
        void ResetChunkHeightBoundsToFallback();

        int m_NumVertexX = 10;
        int m_NumVertexY = 10;
        int m_ChunkCountX = 0;
        int m_ChunkCountY = 0;

        FieldTerrainParams m_TerrainParams{};
        std::vector<TerrainChunk> m_Chunks;
        std::unique_ptr<ChunkGpuResources> m_GpuResources;
        bool m_ChunkHeightsBaked = false;

        float m_LodDistanceScale = 1.0f;
        int m_ForcedLod = -1; // -1 = Auto, 0..3 = 強制固定
        int m_TotalChunks = 0;
        int m_LastDrawnChunks = 0;
        bool m_EnableFrustumCulling = true;
        bool m_LastUsesFieldShader = false;
    };

}
