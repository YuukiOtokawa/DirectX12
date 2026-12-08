#include "MeshField.h"

#include "Engine/Source/Render/RenderManager.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <random>
#include <utility>

using namespace EngineCore::General;

struct MeshField::ChunkGpuResources {
    struct IndexBufferEntry {
        std::unique_ptr<EngineCore::Render::Types::INDEX_BUFFER> buffer;
        unsigned int indexCount = 0;
    };

    struct CustomShapeBuffers {
        IndexBufferEntry plain;
        IndexBufferEntry stitchedWest;  // quadsY == kChunkQuads の右辺端数チャンク用 (step 1 -> 2)
        IndexBufferEntry stitchedSouth; // quadsX == kChunkQuads の上辺端数チャンク用 (step 1 -> 2)
    };

    std::unique_ptr<EngineCore::Render::Types::VERTEX_BUFFER> sharedVertexBuffer;
    // LOD 0..2 は 16 パターン (South/North/West/East の 4bit ステッチマスク)、LOD 3 はステッチなし 1 パターンのみ使用
    std::array<std::array<IndexBufferEntry, MeshField::kStitchVariantCount>, MeshField::kLodCount> sharedLodIndexBuffers;
    std::vector<CustomShapeBuffers> customIndexBuffers;
};

namespace {

EngineCore::Render::RenderManager::FieldBakeParams ToBakeParams(const FieldTerrainParams& p) {
    EngineCore::Render::RenderManager::FieldBakeParams out{};
    out.seed = p.seed;
    out.noiseScale = p.noiseScale;
    out.heightScale = p.heightScale;
    out.octaves = p.octaves;
    out.invertHeight = p.invertHeight;
    return out;
}

void DeferReleaseGpuResources(std::shared_ptr<void> object) {
    if (!object) {
        return;
    }
    if (auto* renderManager = EngineCore::Render::RenderManager::GetInstance()) {
        renderManager->DeferRelease(std::move(object));
    }
}

// 本体グリッド頂点のみ生成（エッジステッチングによりスカート頂点は不要）
void AppendChunkVertices(std::vector<EngineCore::Render::Types::VERTEX>& vertices,
                         int x0, int y0, int quadsX, int quadsY,
                         int totalNumVertexX, int totalNumVertexY) {
    const int vx = quadsX + 1;
    const int vy = quadsY + 1;
    const float invMaxX = 1.0f / static_cast<float>(totalNumVertexX - 1);
    const float invMaxY = 1.0f / static_cast<float>(totalNumVertexY - 1);

    for (int ly = 0; ly < vy; ++ly) {
        const int gz = y0 + ly;
        const float v = static_cast<float>(gz) * invMaxY;
        for (int lx = 0; lx < vx; ++lx) {
            const int gx = x0 + lx;
            EngineCore::Render::Types::VERTEX vert{};
            vert.Position = { static_cast<float>(gx), 0.0f, static_cast<float>(gz) };
            vert.Normal = { 0.0f, 1.0f, 0.0f };
            vert.TexCoord = { static_cast<float>(gx) * invMaxX, v };
            vert.Color = { 1.0f, 1.0f, 1.0f, 1.0f };
            vertices.push_back(vert);
        }
    }
}

void PushTri(std::vector<unsigned int>& out, unsigned int i0, unsigned int i1, unsigned int i2) {
    out.push_back(i0);
    out.push_back(i1);
    out.push_back(i2);
}

// 標準チャンク (32x32) 用インデックス生成:
// 2*step x 2*step ブロックの中央頂点からのファン分割により、4辺独立に隣接 LOD(+1) へ
// T-junction なしでステッチ接続する（すべて +Y 上向き CW 巻き）。
void BuildStandardChunkIndices(int step, unsigned int stitchMask, std::vector<unsigned int>& outIndices) {
    outIndices.clear();
    constexpr int Q = MeshField::kChunkQuads;
    constexpr int vx = Q + 1;

    auto idx = [](int lx, int ly) -> unsigned int {
        return static_cast<unsigned int>(ly * vx + lx);
    };

    // 最粗 LOD (step == 8) やステッチ不要かつ 2*step で割れないケースは通常グリッド
    const int blockStep = step * 2;
    if (stitchMask == 0u || blockStep > Q || (Q % blockStep) != 0) {
        const int cells = Q / step;
        outIndices.reserve(static_cast<size_t>(cells * cells) * 6);
        for (int ly = 0; ly < Q; ly += step) {
            for (int lx = 0; lx < Q; lx += step) {
                const unsigned int bl = idx(lx, ly);
                const unsigned int br = idx(lx + step, ly);
                const unsigned int tl = idx(lx, ly + step);
                const unsigned int tr = idx(lx + step, ly + step);
                PushTri(outIndices, bl, tl, br);
                PushTri(outIndices, br, tl, tr);
            }
        }
        return;
    }

    const int blocksPerSide = Q / blockStep;
    outIndices.reserve(static_cast<size_t>(blocksPerSide * blocksPerSide) * 24);

    for (int by = 0; by < Q; by += blockStep) {
        const int my = by + step;
        const int ey = by + blockStep;
        const bool stitchS = (by == 0) && ((stitchMask & MeshField::kStitchSouth) != 0u);
        const bool stitchN = (ey == Q) && ((stitchMask & MeshField::kStitchNorth) != 0u);

        for (int bx = 0; bx < Q; bx += blockStep) {
            const int mx = bx + step;
            const int ex = bx + blockStep;
            const bool stitchW = (bx == 0) && ((stitchMask & MeshField::kStitchWest) != 0u);
            const bool stitchE = (ex == Q) && ((stitchMask & MeshField::kStitchEast) != 0u);

            const unsigned int bl = idx(bx, by);
            const unsigned int b  = idx(mx, by);
            const unsigned int br = idx(ex, by);
            const unsigned int l  = idx(bx, my);
            const unsigned int c  = idx(mx, my);
            const unsigned int r  = idx(ex, my);
            const unsigned int tl = idx(bx, ey);
            const unsigned int t  = idx(mx, ey);
            const unsigned int tr = idx(ex, ey);

            // South edge (+Y CW)
            if (stitchS) {
                PushTri(outIndices, bl, c, br);
            } else {
                PushTri(outIndices, bl, c, b);
                PushTri(outIndices, b, c, br);
            }

            // North edge (+Y CW)
            if (stitchN) {
                PushTri(outIndices, tr, c, tl);
            } else {
                PushTri(outIndices, tr, c, t);
                PushTri(outIndices, t, c, tl);
            }

            // West edge (+Y CW)
            if (stitchW) {
                PushTri(outIndices, tl, c, bl);
            } else {
                PushTri(outIndices, tl, c, l);
                PushTri(outIndices, l, c, bl);
            }

            // East edge (+Y CW)
            if (stitchE) {
                PushTri(outIndices, br, c, tr);
            } else {
                PushTri(outIndices, br, c, r);
                PushTri(outIndices, r, c, tr);
            }
        }
    }
}

// 端数チャンク (LOD 0, step = 1) 用インデックス生成:
// - stitchWest:  quadsY == 32 の右辺端数チャンクで、左隣の標準チャンクが LOD 1 のときに West 辺 (lx=0) を step=2 にステッチ
// - stitchSouth: quadsX == 32 の上辺端数チャンクで、下隣の標準チャンクが LOD 1 のときに South 辺 (ly=0) を step=2 にステッチ
void BuildCustomChunkIndices(int quadsX, int quadsY, bool stitchWest, bool stitchSouth, std::vector<unsigned int>& outIndices) {
    outIndices.clear();
    const int vx = quadsX + 1;
    auto idx = [vx](int lx, int ly) -> unsigned int {
        return static_cast<unsigned int>(ly * vx + lx);
    };

    outIndices.reserve(static_cast<size_t>(quadsX * quadsY) * 6);

    int startX = 0;
    int startY = 0;

    if (stitchWest && quadsY >= 2 && (quadsY % 2) == 0 && quadsX >= 1) {
        for (int ly = 0; ly < quadsY; ly += 2) {
            const unsigned int w0 = idx(0, ly);
            const unsigned int w2 = idx(0, ly + 2);
            const unsigned int e0 = idx(1, ly);
            const unsigned int e1 = idx(1, ly + 1);
            const unsigned int e2 = idx(1, ly + 2);
            PushTri(outIndices, w0, w2, e1);
            PushTri(outIndices, w0, e1, e0);
            PushTri(outIndices, w2, e2, e1);
        }
        startX = 1;
    } else if (stitchSouth && quadsX >= 2 && (quadsX % 2) == 0 && quadsY >= 1) {
        for (int lx = 0; lx < quadsX; lx += 2) {
            const unsigned int s0 = idx(lx, 0);
            const unsigned int s2 = idx(lx + 2, 0);
            const unsigned int n0 = idx(lx, 1);
            const unsigned int n1 = idx(lx + 1, 1);
            const unsigned int n2 = idx(lx + 2, 1);
            PushTri(outIndices, s0, n1, s2);
            PushTri(outIndices, s0, n0, n1);
            PushTri(outIndices, n1, n2, s2);
        }
        startY = 1;
    }

    for (int ly = startY; ly < quadsY; ++ly) {
        for (int lx = startX; lx < quadsX; ++lx) {
            const unsigned int bl = idx(lx, ly);
            const unsigned int br = idx(lx + 1, ly);
            const unsigned int tl = idx(lx, ly + 1);
            const unsigned int tr = idx(lx + 1, ly + 1);
            PushTri(outIndices, bl, tl, br);
            PushTri(outIndices, br, tl, tr);
        }
    }
}

} // namespace

MeshField::MeshField() : MeshFilter() {
    CreateMesh(10, 10);
}

MeshField::~MeshField() {
    ReleaseGpuResources();
}

void MeshField::ReleaseGpuResources() {
    if (m_GpuResources) {
        std::shared_ptr<ChunkGpuResources> shared(std::move(m_GpuResources));
        DeferReleaseGpuResources(std::move(shared));
    }
}

float MeshField::GetEffectiveFallbackHeightMargin() const {
    return (std::max)(kFallbackHeightMargin, std::fabs(m_TerrainParams.heightScale) * 1.5f);
}

void MeshField::ResetChunkHeightBoundsToFallback() {
    const float margin = GetEffectiveFallbackHeightMargin();
    for (auto& chunk : m_Chunks) {
        chunk.boundsMin.y = -margin;
        chunk.boundsMax.y = margin;
    }
    m_ChunkHeightsBaked = false;
}

void MeshField::CreateMesh(int NumVertexX, int NumVertexY) {
    if (NumVertexX < 2 || NumVertexY < 2) {
        return;
    }

    m_NumVertexX = NumVertexX;
    m_NumVertexY = NumVertexY;

    // 旧バッファは GPU 使用完了まで遅延解放する
    ReleaseGpuResources();
    m_Chunks.clear();
    m_ChunkHeightsBaked = false;
    m_ChunkCountX = 0;
    m_ChunkCountY = 0;
    m_TotalChunks = 0;
    m_LastDrawnChunks = 0;

    SetPrimitiveTopology(EngineCore::Render::PrimitiveTopology::TriangleList);
    // 仕様 §2-1: 巨大頂点・インデックス配列はコピーせず、最小限のメタ情報のみ m_VertexData に保持する
    SetVertexData("builtin:MeshField", {}, {});
    if (auto* vertexData = GetVertexData()) {
        vertexData->SetPrimitiveTopology(EngineCore::Render::PrimitiveTopology::TriangleList);
    }

    const int totalQuadsX = NumVertexX - 1;
    const int totalQuadsY = NumVertexY - 1;
    const int chunkCountX = (totalQuadsX + kChunkQuads - 1) / kChunkQuads;
    const int chunkCountY = (totalQuadsY + kChunkQuads - 1) / kChunkQuads;
    m_ChunkCountX = chunkCountX;
    m_ChunkCountY = chunkCountY;

    const size_t totalChunkCount = static_cast<size_t>(chunkCountX) * static_cast<size_t>(chunkCountY);
    m_Chunks.reserve(totalChunkCount);

    // 端数チャンク用 IB の形状重複をまとめる（最大3形状: 右辺・上辺・角）
    std::vector<std::pair<int, int>> customShapes;
    auto findOrAddCustomShape = [&customShapes](int quadsX, int quadsY) -> int {
        for (size_t i = 0; i < customShapes.size(); ++i) {
            if (customShapes[i].first == quadsX && customShapes[i].second == quadsY) {
                return static_cast<int>(i);
            }
        }
        customShapes.emplace_back(quadsX, quadsY);
        return static_cast<int>(customShapes.size() - 1);
    };

    bool hasStandardChunks = false;
    size_t totalVerts = 0;
    for (int cy = 0; cy < chunkCountY; ++cy) {
        const int y0 = cy * kChunkQuads;
        const int quadsY = (std::min)(kChunkQuads, totalQuadsY - y0);
        for (int cx = 0; cx < chunkCountX; ++cx) {
            const int x0 = cx * kChunkQuads;
            const int quadsX = (std::min)(kChunkQuads, totalQuadsX - x0);
            totalVerts += static_cast<size_t>(quadsX + 1) * static_cast<size_t>(quadsY + 1);
            if (quadsX == kChunkQuads && quadsY == kChunkQuads) {
                hasStandardChunks = true;
            }
        }
    }

    std::vector<EngineCore::Render::Types::VERTEX> vertices;
    vertices.reserve(totalVerts);

    const float fallbackMargin = GetEffectiveFallbackHeightMargin();

    // 2D 格子順 (cy * chunkCountX + cx) でチャンクを格納し、4 近傍参照を O(1) にする
    for (int cy = 0; cy < chunkCountY; ++cy) {
        const int y0 = cy * kChunkQuads;
        const int quadsY = (std::min)(kChunkQuads, totalQuadsY - y0);
        for (int cx = 0; cx < chunkCountX; ++cx) {
            const int x0 = cx * kChunkQuads;
            const int quadsX = (std::min)(kChunkQuads, totalQuadsX - x0);
            const bool isStandard = (quadsX == kChunkQuads && quadsY == kChunkQuads);

            TerrainChunk chunk{};
            chunk.cx = cx;
            chunk.cy = cy;
            chunk.x0 = x0;
            chunk.y0 = y0;
            chunk.x1 = x0 + quadsX;
            chunk.y1 = y0 + quadsY;
            chunk.baseVertexLocation = static_cast<int>(vertices.size());
            chunk.isStandard = isStandard;
            chunk.customIbIndex = isStandard ? -1 : findOrAddCustomShape(quadsX, quadsY);
            chunk.boundsMin = { static_cast<float>(chunk.x0), -fallbackMargin, static_cast<float>(chunk.y0) };
            chunk.boundsMax = { static_cast<float>(chunk.x1), fallbackMargin, static_cast<float>(chunk.y1) };
            m_Chunks.push_back(chunk);

            AppendChunkVertices(vertices, x0, y0, quadsX, quadsY, NumVertexX, NumVertexY);
        }
    }

    m_TotalChunks = static_cast<int>(m_Chunks.size());

    auto* renderManager = EngineCore::Render::RenderManager::GetInstance();
    if (!renderManager) {
        return;
    }

    auto gpuResources = std::make_unique<ChunkGpuResources>();
    gpuResources->sharedVertexBuffer = renderManager->CreateStaticVertexBuffer(
        sizeof(EngineCore::Render::Types::VERTEX),
        static_cast<unsigned int>(vertices.size()),
        vertices.data());
    if (!gpuResources->sharedVertexBuffer) {
        m_Chunks.clear();
        m_ChunkCountX = 0;
        m_ChunkCountY = 0;
        m_TotalChunks = 0;
        return;
    }

    std::vector<unsigned int> indices;
    auto uploadIB = [&](ChunkGpuResources::IndexBufferEntry& dst) -> bool {
        if (indices.empty()) {
            return true;
        }
        auto ib = renderManager->CreateStaticIndexBuffer(
            static_cast<unsigned int>(indices.size()),
            indices.data());
        if (!ib) {
            return false;
        }
        dst.buffer = std::move(ib);
        dst.indexCount = static_cast<unsigned int>(indices.size());
        return true;
    };

    auto failCleanup = [&]() {
        DeferReleaseGpuResources(std::shared_ptr<ChunkGpuResources>(std::move(gpuResources)));
        m_Chunks.clear();
        m_ChunkCountX = 0;
        m_ChunkCountY = 0;
        m_TotalChunks = 0;
    };

    // 標準チャンク用共有静的 IB: LOD 0..2 は 16 ステッチパターン、LOD 3 はステッチなし 1 本
    if (hasStandardChunks) {
        for (int lod = 0; lod < kLodCount; ++lod) {
            const int step = 1 << lod;
            const int maskLimit = (lod < kLodCount - 1) ? kStitchVariantCount : 1;
            for (int mask = 0; mask < maskLimit; ++mask) {
                BuildStandardChunkIndices(step, static_cast<unsigned int>(mask), indices);
                if (!uploadIB(gpuResources->sharedLodIndexBuffers[lod][mask])) {
                    failCleanup();
                    return;
                }
            }
        }
    }

    // 端数チャンク用静的 IB (LOD 0、標準チャンクと接する辺のみ LOD 1 ステッチ版を追加生成)
    gpuResources->customIndexBuffers.resize(customShapes.size());
    for (size_t i = 0; i < customShapes.size(); ++i) {
        const int qx = customShapes[i].first;
        const int qy = customShapes[i].second;

        BuildCustomChunkIndices(qx, qy, false, false, indices);
        if (!uploadIB(gpuResources->customIndexBuffers[i].plain)) {
            failCleanup();
            return;
        }

        if (qx < kChunkQuads && qy == kChunkQuads) {
            BuildCustomChunkIndices(qx, qy, true, false, indices);
            if (!uploadIB(gpuResources->customIndexBuffers[i].stitchedWest)) {
                failCleanup();
                return;
            }
        }

        if (qx == kChunkQuads && qy < kChunkQuads) {
            BuildCustomChunkIndices(qx, qy, false, true, indices);
            if (!uploadIB(gpuResources->customIndexBuffers[i].stitchedSouth)) {
                failCleanup();
                return;
            }
        }
    }

    m_GpuResources = std::move(gpuResources);

    // ハイトマップ事前ベイクを要求し、すでに完了していれば即座に AABB の Y 範囲を反映する
    renderManager->EnsureFieldBaked(m_NumVertexX, m_NumVertexY, ToBakeParams(m_TerrainParams));
    TryRefreshChunkHeightBounds();
}

bool MeshField::HasChunks() const {
    return m_GpuResources != nullptr &&
           m_GpuResources->sharedVertexBuffer != nullptr &&
           !m_Chunks.empty();
}

const EngineCore::Render::Types::VERTEX_BUFFER* MeshField::GetSharedVertexBuffer() const {
    return m_GpuResources ? m_GpuResources->sharedVertexBuffer.get() : nullptr;
}

bool MeshField::GetChunkIndexBuffer(
    const TerrainChunk& chunk,
    int lod,
    unsigned int stitchMask,
    const EngineCore::Render::Types::INDEX_BUFFER*& outBuffer,
    unsigned int& outIndexCount) const {
    if (!m_GpuResources) {
        return false;
    }

    if (chunk.isStandard) {
        const int clampedLod = (std::clamp)(lod, 0, kLodCount - 1);
        const int maskIdx = (clampedLod < kLodCount - 1) ? static_cast<int>(stitchMask & 0xFu) : 0;
        const auto& entry = m_GpuResources->sharedLodIndexBuffers[clampedLod][maskIdx];
        if (!entry.buffer) {
            return false;
        }
        outBuffer = entry.buffer.get();
        outIndexCount = entry.indexCount;
        return true;
    }

    if (chunk.customIbIndex < 0 ||
        static_cast<size_t>(chunk.customIbIndex) >= m_GpuResources->customIndexBuffers.size()) {
        return false;
    }
    const auto& shape = m_GpuResources->customIndexBuffers[chunk.customIbIndex];
    const ChunkGpuResources::IndexBufferEntry* chosen = &shape.plain;
    if ((stitchMask & kStitchWest) != 0u && shape.stitchedWest.buffer) {
        chosen = &shape.stitchedWest;
    } else if ((stitchMask & kStitchSouth) != 0u && shape.stitchedSouth.buffer) {
        chosen = &shape.stitchedSouth;
    }
    if (!chosen->buffer) {
        return false;
    }
    outBuffer = chosen->buffer.get();
    outIndexCount = chosen->indexCount;
    return true;
}

void MeshField::SetTerrainParams(const FieldTerrainParams& params) {
    FieldTerrainParams sanitized = params;
    sanitized.noiseScale = (std::clamp)(sanitized.noiseScale, 0.00005f, 0.1f);
    sanitized.heightScale = (std::clamp)(sanitized.heightScale, 0.0f, 10000.0f);
    sanitized.octaves = (std::clamp)(sanitized.octaves, 1, 15);

    if (sanitized == m_TerrainParams) {
        return;
    }
    m_TerrainParams = sanitized;
    ResetChunkHeightBoundsToFallback();

    if (auto* renderManager = EngineCore::Render::RenderManager::GetInstance()) {
        renderManager->EnsureFieldBaked(m_NumVertexX, m_NumVertexY, ToBakeParams(m_TerrainParams));
        TryRefreshChunkHeightBounds();
    }
}

void MeshField::RandomizeTerrainSeed() {
    static std::mt19937 s_Rng(std::random_device{}());
    std::uniform_int_distribution<int> dist(1, 999999);
    int nextSeed = dist(s_Rng);
    if (nextSeed == m_TerrainParams.seed) {
        nextSeed = (nextSeed % 999999) + 1;
    }
    FieldTerrainParams next = m_TerrainParams;
    next.seed = nextSeed;
    SetTerrainParams(next);
}

void MeshField::RegenerateTerrain() {
    ResetChunkHeightBoundsToFallback();
    if (auto* renderManager = EngineCore::Render::RenderManager::GetInstance()) {
        renderManager->EnsureFieldBaked(m_NumVertexX, m_NumVertexY, ToBakeParams(m_TerrainParams), true);
    }
}

bool MeshField::TryRefreshChunkHeightBounds() {
    if (m_ChunkHeightsBaked || m_Chunks.empty()) {
        return m_ChunkHeightsBaked;
    }

    auto* renderManager = EngineCore::Render::RenderManager::GetInstance();
    if (!renderManager) {
        return false;
    }

    const auto bakeParams = ToBakeParams(m_TerrainParams);

    // 最初のチャンクでベイク完了を確認（未完了時は即座に返って保守マージンを維持）
    float firstMinY = 0.0f;
    float firstMaxY = 0.0f;
    if (!renderManager->TryGetBakedFieldHeightRange(
            m_NumVertexX, m_NumVertexY, bakeParams,
            m_Chunks[0].x0, m_Chunks[0].y0, m_Chunks[0].x1, m_Chunks[0].y1,
            firstMinY, firstMaxY)) {
        return false;
    }

    // 補間誤差を考慮した安全マージンを加える（スカート廃止により -kSkirtDepth は不要）
    constexpr float kHeightPad = 1.0f;
    m_Chunks[0].boundsMin.y = firstMinY - kHeightPad;
    m_Chunks[0].boundsMax.y = firstMaxY + kHeightPad;

    for (size_t i = 1; i < m_Chunks.size(); ++i) {
        float minY = 0.0f;
        float maxY = 0.0f;
        if (!renderManager->TryGetBakedFieldHeightRange(
                m_NumVertexX, m_NumVertexY, bakeParams,
                m_Chunks[i].x0, m_Chunks[i].y0, m_Chunks[i].x1, m_Chunks[i].y1,
                minY, maxY)) {
            return false;
        }
        m_Chunks[i].boundsMin.y = minY - kHeightPad;
        m_Chunks[i].boundsMax.y = maxY + kHeightPad;
    }

    m_ChunkHeightsBaked = true;
    return true;
}

bool MeshField::GetChunkHeightBoundsSummary(float& outMinY, float& outMaxY) const {
    if (m_Chunks.empty()) {
        return false;
    }

    float minY = m_Chunks[0].boundsMin.y;
    float maxY = m_Chunks[0].boundsMax.y;
    for (size_t i = 1; i < m_Chunks.size(); ++i) {
        minY = (std::min)(minY, m_Chunks[i].boundsMin.y);
        maxY = (std::max)(maxY, m_Chunks[i].boundsMax.y);
    }

    outMinY = minY;
    outMaxY = maxY;
    return true;
}

int MeshField::SelectLodForDistance(float worldDistance) const {
    if (m_ForcedLod >= 0) {
        return (std::clamp)(m_ForcedLod, 0, kLodCount - 1);
    }

    for (int lod = 0; lod < kLodCount - 1; ++lod) {
        if (worldDistance < kDefaultLodDistances[lod] * m_LodDistanceScale) {
            return lod;
        }
    }
    return kLodCount - 1;
}

void MeshField::SetLodDistanceScale(float scale) {
    m_LodDistanceScale = (std::clamp)(scale, 0.1f, 20.0f);
}

void MeshField::SetForcedLod(int lod) {
    m_ForcedLod = (std::clamp)(lod, -1, kLodCount - 1);
}
