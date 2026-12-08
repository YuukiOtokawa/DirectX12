#include "Common.hlsli"
#include "Noise.hlsl"

// ============================================================================
// FieldBake.hlsl
//   MeshField 用の静的ハイトマップ (R32_FLOAT 1024x1024)、
//   ローカル法線マップ (R8G8B8A8_UNORM 1024x1024)、
//   およびチャンク AABB 用の縮小 min/max マップ (R32G32_FLOAT 128x128 -> 32x32) を
//   GPU のオフスクリーン RTV パスで事前ベイクするシェーダー
// ============================================================================

cbuffer FieldBakeConstantBuffer : register(b3)
{
    float2 FieldDomainSize; // (NumVertexX - 1, NumVertexY - 1)
    float2 HeightTexelSize; // (1.0 / BakeResolution, 1.0 / BakeResolution)
    uint BakeResolution;    // 1024
    uint MidResolution;     // 128
    uint FinalResolution;   // 32
    uint Octaves;           // FBM オクターブ数 (1..15)
    float2 NoiseOffset;     // シード由来の 2D オフセット
    float NoiseScale;       // ノイズ周波数スケール (既定 0.001)
    float HeightScale;      // 高さ倍率 (符号反転込み、山形状の既定 -1000.0)
};

Texture2D<float> TextureFieldHeight : register(t9);

PS_INPUT vtx(VS_INPUT input)
{
    PS_INPUT output;
    output.Position = float4(input.Position, 1.0f);
    output.WorldPosition = float4(0.0f, 0.0f, 0.0f, 1.0f);
    output.Normal = float4(0.0f, 1.0f, 0.0f, 0.0f);
    output.TexCoord = input.TexCoord;
    output.Color = float4(1.0f, 1.0f, 1.0f, 1.0f);
    return output;
}

// Pass 1: ハイトマップ生成 (DXGI_FORMAT_R32_FLOAT, 1024x1024)
// ドメインは MeshField のローカル XZ [0, NumVertexX - 1] x [0, NumVertexY - 1]
float pixHeight(PS_INPUT input) : SV_TARGET0
{
    float2 localXZ = input.TexCoord * FieldDomainSize;
    int oct = clamp((int)Octaves, 1, 15);
    return fbm2(localXZ * NoiseScale, oct, NoiseOffset) * HeightScale;
}

// Pass 2: ローカル法線マップ生成 (DXGI_FORMAT_R8G8B8A8_UNORM, 1024x1024)
// ハイトマップの隣接テクセル差分からローカル空間法線を算出し N * 0.5 + 0.5 で格納
PS_OUTPUT pixNormal(PS_INPUT input)
{
    PS_OUTPUT output;

    int res = max((int)BakeResolution, 2);
    int2 coord = clamp(int2(input.Position.xy), int2(0, 0), int2(res - 1, res - 1));

    int xL = max(coord.x - 1, 0);
    int xR = min(coord.x + 1, res - 1);
    int yD = max(coord.y - 1, 0);
    int yU = min(coord.y + 1, res - 1);

    float hL = TextureFieldHeight.Load(int3(xL, coord.y, 0));
    float hR = TextureFieldHeight.Load(int3(xR, coord.y, 0));
    float hD = TextureFieldHeight.Load(int3(coord.x, yD, 0));
    float hU = TextureFieldHeight.Load(int3(coord.x, yU, 0));

    float stepX = FieldDomainSize.x * HeightTexelSize.x;
    float stepZ = FieldDomainSize.y * HeightTexelSize.y;
    float spanX = max(float(xR - xL) * stepX, 1e-4f);
    float spanZ = max(float(yU - yD) * stepZ, 1e-4f);

    float dhdx = (hR - hL) / spanX;
    float dhdz = (hU - hD) / spanZ;

    // 高さ場 y = h(x, z) の上向きローカル法線
    float3 localN = normalize(float3(-dhdx, 1.0f, -dhdz));
    output.Color = float4(localN * 0.5f + 0.5f, 1.0f);
    return output;
}

// Pass 3a: ハイトマップ (1024x1024) -> 中間 min/max マップ (128x128, RG32F)
// 各出力ピクセルが 8x8 テクセルの厳密な (minY, maxY) を縮約する
float2 pixMinMaxMid(PS_INPUT input) : SV_TARGET0
{
    int srcRes = max((int)BakeResolution, 1);
    int dstRes = max((int)MidResolution, 1);
    int blockSize = max(srcRes / dstRes, 1);
    int2 baseCoord = int2(input.Position.xy) * blockSize;

    float minY = 3.402823466e+38f;
    float maxY = -3.402823466e+38f;

    [loop]
    for (int dy = 0; dy < blockSize; ++dy)
    {
        int sy = min(baseCoord.y + dy, srcRes - 1);
        [loop]
        for (int dx = 0; dx < blockSize; ++dx)
        {
            int sx = min(baseCoord.x + dx, srcRes - 1);
            float h = TextureFieldHeight.Load(int3(sx, sy, 0));
            minY = min(minY, h);
            maxY = max(maxY, h);
        }
    }

    return float2(minY, maxY);
}

// Pass 3b: 中間 min/max マップ (128x128, t0) -> 最終 min/max マップ (32x32, RG32F)
// CPU リードバック用に 4x4 ブロックを縮約する
float2 pixMinMaxFinal(PS_INPUT input) : SV_TARGET0
{
    int srcRes = max((int)MidResolution, 1);
    int dstRes = max((int)FinalResolution, 1);
    int blockSize = max(srcRes / dstRes, 1);
    int2 baseCoord = int2(input.Position.xy) * blockSize;

    float minY = 3.402823466e+38f;
    float maxY = -3.402823466e+38f;

    [loop]
    for (int dy = 0; dy < blockSize; ++dy)
    {
        int sy = min(baseCoord.y + dy, srcRes - 1);
        [loop]
        for (int dx = 0; dx < blockSize; ++dx)
        {
            int sx = min(baseCoord.x + dx, srcRes - 1);
            float2 mm = TextureBaseColor.Load(int3(sx, sy, 0)).rg;
            minY = min(minY, mm.x);
            maxY = max(maxY, mm.y);
        }
    }

    return float2(minY, maxY);
}
