#include "SkyCloudCommon.hlsli"

// ============================================================================
// SkyCloudComposite.hlsl
//   半解像度の雲バッファを深度対応バイラテラルアップサンプルし、フル解像度シーンへ合成するパス
//   - TextureBaseColor (t0, space0) : LightedColorBuffer（フル解像度シーンカラー）
//   - TextureSceneColor (t7, space0): 時間蓄積後の雲バッファ（半解像度, rgb=散乱光, a=透過率）
//   - TextureDepth (t2, space0)     : フル解像度シーン深度
//   - CloudDistTex (t3, space1)     : 半解像度の雲距離バッファ (x: 手前距離, y: 平均距離)
//   - カメラが半径10の SkyDome 外（雲海の上など）に出た際は大気散乱背景を自動補完する
// ============================================================================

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

// 深度境界（不透明オブジェクトのシルエット）を考慮した 2x2 バイラテラルアップサンプル
float4 UpsampleCloudBilateral(float2 uv, bool fullIsOpaque, float fullSceneDist)
{
    float2 halfTexel = CloudResolutionParams.xy;
    float2 halfRes   = 1.0f / max(halfTexel, 1e-6f);

    // 半解像度グリッド上での連続座標と 2x2 近傍の左上インデックス
    float2 gridPos  = uv * halfRes - 0.5f;
    int2   baseIdx  = int2(floor(gridPos));
    float2 fracPart = gridPos - float2(baseIdx);
    int2   maxIdx   = int2(halfRes) - int2(1, 1);

    float4 accumCloud = 0.0f;
    float  weightSum  = 0.0f;

    [unroll]
    for (int dy = 0; dy <= 1; ++dy)
    {
        [unroll]
        for (int dx = 0; dx <= 1; ++dx)
        {
            int2 tapIdx = clamp(baseIdx + int2(dx, dy), int2(0, 0), maxIdx);
            float2 tapUV = (float2(tapIdx) + 0.5f) * halfTexel;

            float wx = (dx == 0) ? (1.0f - fracPart.x) : fracPart.x;
            float wy = (dy == 0) ? (1.0f - fracPart.y) : fracPart.y;
            float wSpatial = max(wx * wy, 1e-4f);

            float4 tapCloud = TextureSceneColor.SampleLevel(SamplerClamp, tapUV, 0.0f);
            float2 tapDist  = CloudDistTex.SampleLevel(SamplerClamp, tapUV, 0.0f);

            // その半解像度タップ位置に対応するフル解像度画素の不透明判定
            int2 tapFullPixel = clamp(int2(tapUV * ScreenSize), int2(0, 0), int2(ScreenSize) - int2(1, 1));
            float tapSceneDepth = TextureDepth.Load(int3(tapFullPixel, 0));
            bool  tapIsOpaque   = IsOpaqueScenePixel(tapFullPixel, tapSceneDepth);

            // 空画素と不透明物体画素が混在するシルエット境界では、同じ属性のタップを優先する
            float wDepth = (fullIsOpaque == tapIsOpaque) ? 1.0f : 0.02f;

            // フル解像度画素が不透明物体のとき、物体より奥にある雲タップが漏れないよう抑制
            if (fullIsOpaque && tapDist.x > fullSceneDist + 2.0f)
            {
                wDepth *= 0.01f;
            }

            float w = wSpatial * wDepth;
            accumCloud += tapCloud * w;
            weightSum  += w;
        }
    }

    float4 result = TextureSceneColor.SampleLevel(SamplerClamp, uv, 0.0f);
    if (weightSum > 1e-4f)
    {
        result = accumCloud / weightSum;
    }
    return result;
}

PS_OUTPUT pix(PS_INPUT input)
{
    PS_OUTPUT output;

    float2 uv        = input.TexCoord;
    int2   fullPixel = clamp(int2(input.Position.xy), int2(0, 0), int2(ScreenSize) - int2(1, 1));

    // デバッグ表示モードの分岐
    int debugMode = (int)round(CloudMiscParams.x);
    if (debugMode == 1)
    {
        // 1: 今フレームの生レイマーチ結果
        float4 rawCloud = CloudRawTex.SampleLevel(SamplerClamp, uv, 0.0f);
        float3 bg = CloudHazeParams.rgb * 0.35f;
        output.Color = float4(bg * rawCloud.a + rawCloud.rgb, 1.0f);
        return output;
    }
    else if (debugMode == 2)
    {
        // 2: 時間蓄積（Temporal）後の雲バッファ
        float4 tempCloud = TextureSceneColor.SampleLevel(SamplerClamp, uv, 0.0f);
        float3 bg = CloudHazeParams.rgb * 0.35f;
        output.Color = float4(bg * tempCloud.a + tempCloud.rgb, 1.0f);
        return output;
    }
    else if (debugMode == 3)
    {
        // 3: 雲距離の可視化（手前距離を正規化表示）
        float2 d = CloudDistTex.SampleLevel(SamplerClamp, uv, 0.0f);
        float normDist = saturate(d.x / max(CloudLayerParams.w, 1.0f));
        output.Color = float4(1.0f - normDist.xxx, 1.0f);
        return output;
    }
    else if (debugMode == 4)
    {
        // 4: 気象分布（Weather Map）プレビュー
        float4 w = CloudWeatherTex.SampleLevel(Sampler, uv, 0.0f);
        output.Color = float4(w.rgb, 1.0f);
        return output;
    }

    float4 sceneColor = TextureBaseColor.SampleLevel(SamplerClamp, uv, 0.0f);
    float  sceneDepth = TextureDepth.Load(int3(fullPixel, 0));
    bool   isOpaque   = IsOpaqueScenePixel(fullPixel, sceneDepth);

    float2 ndc      = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    float4 farClip  = mul(float4(ndc, 1.0f, 1.0f), InverseViewProjection);
    float3 farWorld = farClip.xyz / max(farClip.w, 1e-6f);
    float3 ro       = CameraPosition.xyz;
    float3 rd       = normalize(farWorld - ro);

    float sceneDist = CloudLayerParams.w;
    if (isOpaque)
    {
        float4 sceneClip  = mul(float4(ndc, sceneDepth, 1.0f), InverseViewProjection);
        float3 sceneWorld = sceneClip.xyz / max(sceneClip.w, 1e-6f);
        sceneDist = length(sceneWorld - ro);
    }
    else if (CloudAmbientBottom.w > 1e-3f && (sceneDepth >= 1.0f || dot(sceneColor.rgb, 1.0f) < 1e-4f))
    {
        // SkyDome が非表示のとき（G-Buffer クリア色の緑がそのまま残っている depth >= 1.0 の画素）や、
        // カメラが SkyDome（半径10）の外へ出た場合、大気散乱グラデーションで自然な青空背景を描画する
        float3 sunDir = GetCloudSunDirection();
        sceneColor.rgb = EvaluateAtmosphericSky(rd, sunDir) * CloudAmbientBottom.w;
    }

    float4 cloud = UpsampleCloudBilateral(uv, isOpaque, sceneDist);
    float3 finalRGB = sceneColor.rgb * saturate(cloud.a) + cloud.rgb;

    output.Color = float4(finalRGB, sceneColor.a);
    return output;
}
