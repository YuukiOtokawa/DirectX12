#include "SkyCloudCommon.hlsli"

// ============================================================================
// SkyCloud.hlsl
//   ProcedualTexture.hlsl をベースに複製・発展させた、空全体のボリューム雲レイマーチシェーダー
//   - 半解像度 (960x540) でレイマーチし、色・透過率 (SV_TARGET0) と雲距離 (SV_TARGET1) を出力
//   - 事前計算した 3D Shape / 3D Detail / 2D Weather テクスチャ（space1）のみを参照
//   - 下層・中層・上層の 3 層構造 + 巻雲により、立体的な雲の階層と遠近感を表現
//   - 眩しさ・白飛び（Bloom の過剰発火）を抑えるソフトハイライト圧縮を内蔵
// ============================================================================

struct PS_OUTPUT_CLOUD
{
    float4 Color : SV_TARGET0; // rgb: 事前乗算済み散乱光, a: 透過率 (Transmittance)
    float2 Dist  : SV_TARGET1; // x: 手前の雲距離, y: 重み付き平均雲距離
};

// 0.0〜0.78 の明暗（雲の白い部分や陰影のコントラスト）は一切暗くせずそのまま保ち、
// 0.78 を超える強いハイライトだけを滑らかに 1.02 付近へ収めるソフトニー関数
float3 CompressCloudHighlights(float3 c)
{
    const float knee = 0.78f;
    float3 under = min(c, knee);
    float3 over  = max(c - knee, 0.0f);
    return under + over / (1.0f + over * 3.8f);
}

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

PS_OUTPUT_CLOUD pix(PS_INPUT input)
{
    PS_OUTPUT_CLOUD output;

    float maxDistance = CloudLayerParams.w;

    // サブピクセルジッターを加えた UV からワールド空間の視線レイ (ro, rd) を復元
    float2 jitteredUV = saturate(input.TexCoord + CloudResolutionParams.zw);
    float2 ndc        = float2(jitteredUV.x * 2.0f - 1.0f, 1.0f - jitteredUV.y * 2.0f);

    float4 farClip  = mul(float4(ndc, 1.0f, 1.0f), InverseViewProjection);
    float3 farWorld = farClip.xyz / max(farClip.w, 1e-6f);
    float3 ro       = CameraPosition.xyz;
    float3 rd       = normalize(farWorld - ro);

    // フル解像度シーン深度を参照し、不透明オブジェクト（地面・建物等）の手前でレイを打ち切る
    int2 fullPixel = clamp(int2(jitteredUV * ScreenSize), int2(0, 0), int2(ScreenSize) - int2(1, 1));
    float sceneDepth = TextureDepth.Load(int3(fullPixel, 0));
    bool  isOpaque   = IsOpaqueScenePixel(fullPixel, sceneDepth);
    float sceneDist  = maxDistance;

    if (isOpaque)
    {
        float4 sceneClip  = mul(float4(ndc, sceneDepth, 1.0f), InverseViewProjection);
        float3 sceneWorld = sceneClip.xyz / max(sceneClip.w, 1e-6f);
        sceneDist = length(sceneWorld - ro);
    }

    float3 sunDir   = GetCloudSunDirection();
    float  cosTheta = dot(rd, sunDir);

    float3 accumLight    = float3(0.0f, 0.0f, 0.0f);
    float  transmittance = 1.0f;
    float  frontDist     = maxDistance;
    float  sumDist       = 0.0f;
    float  sumWeight     = 0.0f;

    // 雲層の球殻 [CloudBottom, CloudTop] との交差区間を求める
    float tEnter, tExit;
    bool hitShell = IntersectCloudShell(ro, rd, tEnter, tExit);

    if (hitShell)
    {
        tExit = min(tExit, sceneDist);

        if (tExit > tEnter)
        {
            int maxSteps   = clamp((int)round(CloudMarchParams.x), 16, 128);
            int lightSteps = clamp((int)round(CloudMarchParams.y), 2, 12);

            // 水平方向に近い浅い角度のレイでも遠くの入道雲まで届くよう十分なスパンを確保
            float thickness  = max(CloudLayerParams.z - CloudLayerParams.y, 1.0f);
            float maxRaySpan = min(tExit - tEnter, min(maxDistance, max(thickness * 12.0f, 2200.0f)));
            float marchEnd   = tEnter + maxRaySpan;

            // 空白区間は coarseStep (2.2倍) で高速スキップするため、雲内部の fineStep を細かく保って入道雲のディテールを出す
            float baseStep = maxRaySpan / (float(maxSteps) * 1.40f);
            float jitter   = CloudIGN(input.Position.xy, FrameIndex);

            // Coarse-to-Fine 状態管理（教訓 #4: tSampled より手前へ戻らない）
            bool  inCloud          = false;
            int   zeroDensityCount = 0;
            float t                = tEnter + baseStep * jitter;
            float tSampled         = tEnter;

            float invMaxDist  = 1.0f / max(maxDistance, 1.0f);
            float invHazeDist = 1.0f / max(CloudHazeParams.w, 1.0f);

            [loop]
            for (int step = 0; step < 128; ++step)
            {
                if (step >= maxSteps || t >= marchEnd || transmittance < 0.01f)
                {
                    break;
                }

                // 遠方ほどステップ幅を緩やかに広げてサンプル効率を高める
                float distRatio  = saturate(t * invMaxDist);
                float fineStep   = baseStep * (1.0f + distRatio * 1.25f);
                float coarseStep = fineStep * 2.2f;
                float lod        = saturate(distRatio * 1.35f);

                float3 pWorld  = ro + rd * t;
                float  h       = GetCloudHeightFraction(pWorld, ro);
                float4 weather = SampleCloudWeather(pWorld);

                // Coarse 探索時は Shape のみ、雲内部かつ近〜中距離のときだけ Detail もサンプル
                bool  wantDetail = inCloud && (lod < 0.78f);
                float localLayerH;
                float layerIndex;
                float density = SampleCloudDensity(pWorld, h, weather, wantDetail, lod, localLayerH, layerIndex);

                // Coarse ステップで初めて雲に当たったら、tSampled を下限として半歩だけ戻って精密評価を開始
                [branch]
                if (!inCloud && density > 1e-4f)
                {
                    inCloud          = true;
                    zeroDensityCount = 0;
                    t                = max(t - coarseStep * 0.5f, tSampled);
                    pWorld           = ro + rd * t;
                    h                = GetCloudHeightFraction(pWorld, ro);
                    weather          = SampleCloudWeather(pWorld);
                    density          = SampleCloudDensity(pWorld, h, weather, (lod < 0.78f), lod, localLayerH, layerIndex);
                }

                // 遠方境界（maxDistance 付近）で雲がパッツリ切れないよう滑らかに減衰
                float distanceFade = 1.0f - smoothstep(0.75f, 1.0f, distRatio);
                density *= distanceFade;

                [branch]
                if (density > 1e-4f)
                {
                    zeroDensityCount = 0;
                    frontDist = min(frontDist, t);

                    // 太陽方向の光学的厚さ（自己影＋層内の垂直陰影）と多重散乱ライティング
                    float  opticalDepth = SampleLightOpticalDepth(pWorld, ro, sunDir, localLayerH, density, lightSteps, jitter);
                    float3 luminance    = ComputeCloudLighting(opticalDepth, density, h, localLayerH, layerIndex, cosTheta, weather);

                    // 距離による空気遠望（Aerial Perspective）：
                    // 手前の雲は白いハイライトと雲底の陰影コントラストをくっきり保ち、遠い雲ほど空色の大気ヘイズへ馴染ませる
                    float hazeStart = min(thickness * 0.45f, 95.0f);
                    float hazeFactor = 1.0f - exp(-max(t - hazeStart, 0.0f) * invHazeDist);
                    float3 aerialColor = CloudHazeParams.rgb * lerp(0.85f, 1.05f, localLayerH);
                    luminance = lerp(luminance, aerialColor, saturate(hazeFactor * 0.72f));

                    // Hillaire (Frostbite) のエネルギー保存型散乱積分
                    float  dt           = fineStep;
                    float  sigmaE       = density;
                    float  stepTrans    = exp(-sigmaE * dt);
                    float3 sint         = (luminance - luminance * stepTrans) / max(sigmaE, 1e-5f);
                    float  sampleWeight = transmittance * (1.0f - stepTrans);

                    accumLight    += transmittance * sint * sigmaE;
                    transmittance *= stepTrans;
                    sumDist       += t * sampleWeight;
                    sumWeight     += sampleWeight;

                    tSampled = t + fineStep * 0.5f;
                    t       += fineStep;
                }
                else
                {
                    if (inCloud)
                    {
                        zeroDensityCount++;
                        if (zeroDensityCount >= 3)
                        {
                            inCloud = false;
                        }
                        tSampled = t + fineStep * 0.5f;
                        t       += fineStep;
                    }
                    else
                    {
                        tSampled = t + fineStep * 0.5f;
                        t       += coarseStep;
                    }
                }
            }
        }
    }

    // 不透明オブジェクトに遮られていない空画素では、最上層の巻雲（Cirrus）を合成
    if (!isOpaque)
    {
        EvaluateCirrusLayer(ro, rd, sunDir, accumLight, transmittance);
    }

    // 眩しさと白飛びを抑え、雲の立体的な陰影階調を保つ
    accumLight    = CompressCloudHighlights(accumLight);
    transmittance = saturate(transmittance);
    float meanDist = (sumWeight > 1e-4f) ? (sumDist / sumWeight) : frontDist;

    output.Color = float4(accumLight, transmittance);
    output.Dist  = float2(frontDist, meanDist);
    return output;
}
