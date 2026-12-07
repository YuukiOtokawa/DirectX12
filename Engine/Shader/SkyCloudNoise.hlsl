#include "SkyCloudCommon.hlsli"

// ============================================================================
// SkyCloudNoise.hlsl
//   雲用の事前計算ノイズテクスチャ（3D Shape 128^3 / 3D Detail 32^3 / 2D Weather 512^2）を
//   GPU のピクセルシェーダーで初回1回だけ生成するシェーダー
// ============================================================================

// 周期 period で折り返す 3D セル座標
uint3 WrapCell3(int3 cell, int period)
{
    uint3 up = uint3(max(period, 1), max(period, 1), max(period, 1));
    uint3 uc = uint3(cell + period * 64);
    return uc % up;
}

// 整数 3D ハッシュ（PCG 系、0..1 の float3 を返す）
float3 Hash33(uint3 p)
{
    p = p * uint3(1664525u, 1013904223u, 22695477u) + uint3(1013904223u, 1664525u, 1103515245u);
    p.x += p.y * p.z;
    p.y += p.z * p.x;
    p.z += p.x * p.y;
    p ^= p >> 16u;
    p.x += p.y * p.z;
    p.y += p.z * p.x;
    p.z += p.x * p.y;
    return float3(p & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

// 5次エルミート補間（Perlin Improved Noise 用）
float3 QuinticFade(float3 t)
{
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

// 周期 period でシームレスにリピートする 3D 勾配ノイズ（Perlin 系、0..1 に正規化）
float TileableGradientNoise3(float3 uvw, int period)
{
    float3 p = uvw * float(period);
    int3   i0 = int3(floor(p));
    float3 f  = p - float3(i0);
    float3 u  = QuinticFade(f);

    uint3 c000 = WrapCell3(i0 + int3(0, 0, 0), period);
    uint3 c100 = WrapCell3(i0 + int3(1, 0, 0), period);
    uint3 c010 = WrapCell3(i0 + int3(0, 1, 0), period);
    uint3 c110 = WrapCell3(i0 + int3(1, 1, 0), period);
    uint3 c001 = WrapCell3(i0 + int3(0, 0, 1), period);
    uint3 c101 = WrapCell3(i0 + int3(1, 0, 1), period);
    uint3 c011 = WrapCell3(i0 + int3(0, 1, 1), period);
    uint3 c111 = WrapCell3(i0 + int3(1, 1, 1), period);

    float3 g000 = normalize(Hash33(c000) * 2.0f - 1.0f + 1e-5f);
    float3 g100 = normalize(Hash33(c100) * 2.0f - 1.0f + 1e-5f);
    float3 g010 = normalize(Hash33(c010) * 2.0f - 1.0f + 1e-5f);
    float3 g110 = normalize(Hash33(c110) * 2.0f - 1.0f + 1e-5f);
    float3 g001 = normalize(Hash33(c001) * 2.0f - 1.0f + 1e-5f);
    float3 g101 = normalize(Hash33(c101) * 2.0f - 1.0f + 1e-5f);
    float3 g011 = normalize(Hash33(c011) * 2.0f - 1.0f + 1e-5f);
    float3 g111 = normalize(Hash33(c111) * 2.0f - 1.0f + 1e-5f);

    float n000 = dot(g000, f - float3(0.0f, 0.0f, 0.0f));
    float n100 = dot(g100, f - float3(1.0f, 0.0f, 0.0f));
    float n010 = dot(g010, f - float3(0.0f, 1.0f, 0.0f));
    float n110 = dot(g110, f - float3(1.0f, 1.0f, 0.0f));
    float n001 = dot(g001, f - float3(0.0f, 0.0f, 1.0f));
    float n101 = dot(g101, f - float3(1.0f, 0.0f, 1.0f));
    float n011 = dot(g011, f - float3(0.0f, 1.0f, 1.0f));
    float n111 = dot(g111, f - float3(1.0f, 1.0f, 1.0f));

    float nx00 = lerp(n000, n100, u.x);
    float nx10 = lerp(n010, n110, u.x);
    float nx01 = lerp(n001, n101, u.x);
    float nx11 = lerp(n011, n111, u.x);

    float nxy0 = lerp(nx00, nx10, u.y);
    float nxy1 = lerp(nx01, nx11, u.y);

    float val = lerp(nxy0, nxy1, u.z);
    return saturate(val * 0.70710678f + 0.5f);
}

// 周期 basePeriod でシームレスにリピートする 3D Perlin fbm
float TileablePerlinFbm3(float3 uvw, int basePeriod, int octaves)
{
    float value = 0.0f;
    float amp   = 0.5f;
    float norm  = 0.0f;
    int   freq  = basePeriod;

    [loop]
    for (int i = 0; i < octaves; ++i)
    {
        value += amp * TileableGradientNoise3(uvw, freq);
        norm  += amp;
        amp   *= 0.5f;
        freq  *= 2;
    }
    return saturate(value / max(norm, 1e-5f));
}

// 周期 period でシームレスにリピートする 3D 反転 Worley F1 ノイズ（細胞の中心で 1、境界で 0）
float TileableWorley3(float3 uvw, int period)
{
    float3 p        = uvw * float(period);
    int3   baseCell = int3(floor(p));
    float3 f        = p - float3(baseCell);

    float minDistSq = 10.0f;

    [unroll]
    for (int z = -1; z <= 1; ++z)
    {
        [unroll]
        for (int y = -1; y <= 1; ++y)
        {
            [unroll]
            for (int x = -1; x <= 1; ++x)
            {
                int3   offset  = int3(x, y, z);
                uint3  wrapped = WrapCell3(baseCell + offset, period);
                float3 feature = float3(offset) + Hash33(wrapped);
                float3 diff    = feature - f;
                minDistSq      = min(minDistSq, dot(diff, diff));
            }
        }
    }

    return 1.0f - saturate(sqrt(minDistSq));
}

// ----------------------------------------------------------------------------
// エントリポイント
// ----------------------------------------------------------------------------

PS_INPUT vtx(VS_INPUT input)
{
    PS_INPUT output;
    output.Position = float4(input.Position, 1.0f);
    output.Color = float4(1.0f, 1.0f, 1.0f, 1.0f);
    output.Normal = float4(0.0f, 0.0f, 1.0f, 0.0f);
    output.TexCoord = input.TexCoord;
    output.WorldPosition = float4(0.0f, 0.0f, 0.0f, 1.0f);
    return output;
}

// 128^3 3D Shape テクスチャの 1 スライス生成
//   R: Perlin-Worley（塊の中心がしっかり繋がった太い基本形状）
//   G: 大スケールの球状 Worley ドーム（主塔・大きな丸い塊）
//   B: 中スケールの球状 Worley ローブ（中段のもこもこした房）
//   A: 小スケールのカリフラワー状 Worley コブ（輪郭の細かいもこもこ感）
PS_OUTPUT pixShape(PS_INPUT input)
{
    PS_OUTPUT output;

    float3 uvw = float3(input.TexCoord, CloudMiscParams.y);
    int basePeriod = max((int)round(CloudMiscParams.z), 3);

    // ドメインワープはごく微小（0.035）に留め、Worley の球体が細長く引き伸ばされるのを防いで「まん丸なコブ」を保つ
    float3 warpVec = float3(
        TileableGradientNoise3(uvw + float3(0.17f, 0.43f, 0.71f), basePeriod),
        TileableGradientNoise3(uvw + float3(0.59f, 0.13f, 0.37f), basePeriod),
        TileableGradientNoise3(uvw + float3(0.31f, 0.79f, 0.23f), basePeriod)
    ) - 0.5f;
    float3 warpedUVW = frac(uvw + warpVec * 0.035f);

    // 異なる周期と位相オフセットの球状 Worley を重ねることで、歪ませずに「大小ランダムな丸い塊の集合」を作る
    int p1 = basePeriod;                 // 4
    int p2 = basePeriod * 2;             // 8
    int p3 = basePeriod * 4;             // 16
    int p4 = basePeriod * 8;             // 32

    float perlinFbm = TileablePerlinFbm3(warpedUVW, p1, 4);

    // G: 大きな球状ドーム（周期 4 と 5 の球の和集合で、規則性を消しつつ丸い球面を維持）
    float w1a    = TileableWorley3(warpedUVW, p1);
    float w1b    = TileableWorley3(frac(warpedUVW + float3(0.37f, 0.61f, 0.19f)), p1 + 1);
    float wLarge = max(w1a, w1b * 0.90f);

    // B: 中くらいの球状ローブ（周期 8 と 10 の球の合成）
    float w2a  = TileableWorley3(warpedUVW, p2);
    float w2b  = TileableWorley3(frac(warpedUVW + float3(0.53f, 0.29f, 0.41f)), p2 + 2);
    float wMed = max(w2a, w2b * 0.85f);

    // A: 小さなカリフラワーの丸コブ（周期 16 と 32）
    float w3     = TileableWorley3(warpedUVW, p3);
    float w4     = TileableWorley3(warpedUVW, p4);
    float wSmall = w3 * 0.65f + w4 * 0.35f;

    // R: 雲の内部が細長く千切れず1つの太い塊として繋がるよう、連続的な Perlin-Worley を格納
    float worleyFbm    = wLarge * 0.625f + wMed * 0.25f + wSmall * 0.125f;
    float perlinWorley = Remap01(perlinFbm, -(1.0f - worleyFbm) * 0.65f, 1.0f);

    output.Color = float4(perlinWorley, wLarge, wMed, wSmall);
    return output;
}

// 32^3 3D Detail テクスチャの 1 スライス生成
//   R: Worley 1x
//   G: Worley 2x
//   B: Worley 4x
//   A: カリフラワーの丸い小房を作る合成済み球状 Worley
PS_OUTPUT pixDetail(PS_INPUT input)
{
    PS_OUTPUT output;

    float3 uvw = float3(input.TexCoord, CloudMiscParams.y);
    int basePeriod = max((int)round(CloudMiscParams.z), 2);

    // 細部コブも引き伸ばさず丸い球状を保つ
    float w1 = TileableWorley3(uvw, basePeriod);
    float w2 = TileableWorley3(frac(uvw + float3(0.29f, 0.53f, 0.17f)), basePeriod * 2);
    float w3 = TileableWorley3(uvw, basePeriod * 4);
    float detailFbm = w1 * 0.625f + w2 * 0.25f + w3 * 0.125f;

    output.Color = float4(w1, w2, w3, detailFbm);
    return output;
}

// 512^2 2D Weather（気象分布）テクスチャの生成
//   R: 雲量分布 (Coverage) - 細長く伸びず、丸みのある大きな雲塊と晴れ間を作る
//   G: 入道雲ドーム群の高さ分布 (TurretHeight) - 太い主塔と周囲の中段ドームが一体となった山型プロファイル
//   B: 雲塊ごとの高さ・サイズ個体差 (Variation)
//   A: 上層巻雲（Cirrus）の繊維状パターン
PS_OUTPUT pixWeather(PS_INPUT input)
{
    PS_OUTPUT output;

    float2 uv = input.TexCoord;
    float3 p0 = float3(uv, 0.25f);

    // ワープ量を 0.08 に抑え、雲塊が細長い帯やミミズ状に引き伸ばされるのを防ぐ
    float warpX = TileablePerlinFbm3(p0 + float3(0.13f, 0.47f, 0.19f), 3, 3) - 0.5f;
    float warpY = TileablePerlinFbm3(p0 + float3(0.61f, 0.23f, 0.73f), 3, 3) - 0.5f;
    float2 warpedUV = frac(uv + float2(warpX, warpY) * 0.08f);

    // R: 丸くまとまった大きな雲塊を作る分布
    float3 pCov = float3(warpedUV, 0.37f);
    float covPerlin = TileablePerlinFbm3(pCov, 3, 4);
    float covW1 = TileableWorley3(pCov, 3);
    float covW2 = TileableWorley3(frac(pCov + float3(0.37f, 0.59f, 0.0f)), 4);
    float covWorley = max(covW1, covW2 * 0.88f);
    float coverageMap = Remap01(covPerlin, -(1.0f - covWorley) * 0.55f, 0.92f);
    coverageMap = smoothstep(0.16f, 0.86f, coverageMap);

    // G: 入道雲の山型ドーム分布（1つの大きな塊の中に、高い主峰と中段の肩ドームがくっついて並ぶようにする）
    float3 pType = float3(warpedUV, 0.68f);
    // 周期 2 と 3 の大きな丸いセルを使い、細切れにならない太く堂々とした入道雲の土台を作る
    float bigCell1   = TileableWorley3(pType, 2);
    float bigCell2   = TileableWorley3(frac(pType + float3(0.43f, 0.27f, 0.15f)), 3);
    float shoulderW  = TileableWorley3(frac(pType + float3(0.19f, 0.67f, 0.53f)), 5);
    float ampMod     = smoothstep(0.20f, 0.85f, TileablePerlinFbm3(pType + float3(0.31f, 0.71f, 0.29f), 2, 3));

    // 大きなドームを中心に、すぐ隣に中段の肩ドームが重なる山型の高さフィールド
    float mountainCore = max(bigCell1 * ampMod, bigCell2 * (0.65f + 0.35f * ampMod));
    float steppedDomes = saturate(mountainCore * 0.78f + shoulderW * mountainCore * 0.38f);
    float cloudTypeMap = saturate(steppedDomes * smoothstep(0.25f, 0.75f, coverageMap));

    // B: 雲塊ごとの個体差マップ
    float3 pVar = float3(frac(uv + float2(warpY, -warpX) * 0.06f), 0.83f);
    float baseHeightMap = TileablePerlinFbm3(pVar, 3, 3);

    // A: 引き伸ばされた巻雲（Cirrus）のストリーク
    float3 pCirrus = float3(frac(uv * float2(1.0f, 2.0f) + float2(warpX * 0.25f, warpY * 0.10f)), 0.51f);
    float cirrusPerlin = TileablePerlinFbm3(pCirrus, 4, 4);
    float cirrusWorley = TileableWorley3(pCirrus, 8);
    float cirrusMap = smoothstep(0.32f, 0.85f, cirrusPerlin * 0.7f + cirrusWorley * 0.3f);

    output.Color = float4(coverageMap, cloudTypeMap, baseHeightMap, cirrusMap);
    return output;
}
