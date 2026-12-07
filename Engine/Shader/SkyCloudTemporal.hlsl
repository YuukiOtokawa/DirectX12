#include "SkyCloudCommon.hlsli"

// ============================================================================
// SkyCloudTemporal.hlsl
//   半解像度 (960x540) のボリューム雲に対する時間方向蓄積（Temporal Reprojection）パス
//   - TextureBaseColor (t0, space0) : 今フレームのレイマーチ結果
//   - TextureSceneColor (t7, space0): 前フレームの履歴バッファ
//   - CloudDistTex (t3, space1)     : 今フレームの雲距離 (x: 手前, y: 重み付き平均)
//   - 3x3 近傍の分散クリッピング付き AABB クランプにより残像（ゴースティング）を防止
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

PS_OUTPUT pix(PS_INPUT input)
{
    PS_OUTPUT output;

    float2 uv       = input.TexCoord;
    float4 curr     = TextureBaseColor.SampleLevel(SamplerClamp, uv, 0.0f);
    float  blendAmt = CloudMarchParams.z;
    float  valid    = CloudMarchParams.w;

    if (valid < 0.5f || blendAmt <= 1e-3f)
    {
        output.Color = curr;
        return output;
    }

    // 代表距離（重み付き平均距離）から雲のワールド座標を復元し、前フレームのスクリーン UV へ再投影
    float2 distInfo = CloudDistTex.SampleLevel(SamplerClamp, uv, 0.0f);
    float  repDist  = max(distInfo.y, 1.0f);

    float2 ndc      = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    float4 farClip  = mul(float4(ndc, 1.0f, 1.0f), InverseViewProjection);
    float3 farWorld = farClip.xyz / max(farClip.w, 1e-6f);
    float3 ro       = CameraPosition.xyz;
    float3 rd       = normalize(farWorld - ro);

    // 雲が有る画素では 1 フレーム分の風移動も考慮して再投影精度を高める
    float2 windDir     = CloudWindParams.xy;
    float  windSpeed   = CloudWindParams.z;
    float  cloudWeight = 1.0f - curr.a;
    float3 windDelta   = float3(windDir.x, 0.0f, windDir.y) * (windSpeed * DeltaTime * cloudWeight);
    float3 worldPos    = ro + rd * repDist - windDelta;

    float4 prevClip = mul(float4(worldPos, 1.0f), PrevViewProjection);
    if (prevClip.w <= 1e-5f)
    {
        output.Color = curr;
        return output;
    }

    float2 prevNDC = prevClip.xy / prevClip.w;
    float2 prevUV  = float2(prevNDC.x * 0.5f + 0.5f, 0.5f - prevNDC.y * 0.5f);

    // 画面外から入ってきた画素は今フレームの値をそのまま使う
    if (any(prevUV < 0.0f) || any(prevUV > 1.0f))
    {
        output.Color = curr;
        return output;
    }

    // 3x3 近傍の最小・最大・平均・標準偏差を計算して履歴をクランプする
    float2 texel = CloudResolutionParams.xy;
    float4 cMin  = curr;
    float4 cMax  = curr;
    float4 m1    = 0.0f;
    float4 m2    = 0.0f;

    [unroll]
    for (int y = -1; y <= 1; ++y)
    {
        [unroll]
        for (int x = -1; x <= 1; ++x)
        {
            float2 sampleUV = clamp(uv + float2(float(x), float(y)) * texel, 0.0f, 1.0f);
            float4 s = TextureBaseColor.SampleLevel(SamplerClamp, sampleUV, 0.0f);
            cMin = min(cMin, s);
            cMax = max(cMax, s);
            m1  += s;
            m2  += s * s;
        }
    }

    float4 mean  = m1 * (1.0f / 9.0f);
    float4 sigma = sqrt(max(m2 * (1.0f / 9.0f) - mean * mean, 0.0f));

    // カメラのスクリーン上での移動速度が大きいときはクランプ幅を引き締めて残像を抑える
    float velocity = length(prevUV - uv);
    float gamma    = lerp(1.6f, 0.9f, saturate(velocity * 18.0f));

    float4 boxMin = max(cMin, mean - sigma * gamma);
    float4 boxMax = min(cMax, mean + sigma * gamma);

    float4 history = TextureSceneColor.SampleLevel(SamplerClamp, prevUV, 0.0f);
    float4 clampedHistory = clamp(history, boxMin, boxMax);

    float effectiveBlend = blendAmt * (1.0f - saturate(velocity * 8.0f) * 0.35f);
    output.Color = lerp(curr, clampedHistory, saturate(effectiveBlend));
    return output;
}
