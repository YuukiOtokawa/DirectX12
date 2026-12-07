// ============================================================================
// ProceduralCloud.hlsl
//   ProcedualTexture.hlsl を複製・発展させた、メッシュ割り当て用の高速ボリューム雲シェーダー
//   - MeshRenderer の Inspector から "Select Shader" で直接割り当て可能
//   - Render Pass: Forward Transparent / Cull Mode: None / Cast Shadows: Off
//   - Common.hlsli の TextureNoise3D (t8: R=Perlin, G=Worley) のみを参照し、
//     レイマーチ中の手続き型ノイズ計算を排除して高 FPS を維持する
//   - Coarse-to-Fine ステップ（tSampled ガード）、[branch] if による細部浸食、
//     Dual-Lobe Henyey-Greenstein 位相関数 + 3オクターブ多重散乱 + Beer-Powder 効果を実装
// ============================================================================

#define CUSTOM_MATERIAL_CBUFFER
#include "Common.hlsli"

cbuffer MaterialProperties : register(b3)
{
    float4 _CloudColor;      // [Header(Color)] [Color] [Default(1,1,1,1)] "Cloud Color"
    float4 _AmbientTop;      // [HDR] [Default(0.55,0.68,0.88,1)] "Sky Ambient Top"
    float4 _AmbientBottom;   // [HDR] [Default(0.28,0.34,0.45,1)] "Ground Ambient Bottom"
    float4 _HazeColor;       // [Color] [Default(0.65,0.78,0.95,1)] "Horizon Haze Color"
    float4 _WindDirection;   // [Header(Wind)] [Vector] [Default(1,0,0.35,0)] "Wind Direction"
    float4 _BoundsExtent;    // [Header(Bounds)] [Vector] [Default(0.5,0.5,0.5,0)] "Bounds Extent (Object Space)"
    float  _WindSpeed;       // [Header(Animation)] [Range(0,20)] [Default(1.8)] "Wind Speed"
    float  _EvolveSpeed;     // [Range(0,5)] [Default(0.6)] "Evolve Speed"
    float  _WindSkew;        // [Range(0,2)] [Default(0.35)] "Wind Skew"
    float  _ShapeScale;      // [Header(Cloud Shape)] [Range(0.02,2)] [Default(0.18)] "Shape Scale"
    float  _DetailScale;     // [Range(1,10)] [Default(3.5)] "Detail Frequency"
    float  _DetailErosion;   // [Range(0,1)] [Default(0.45)] "Detail Erosion"
    float  _Coverage;        // [Range(0,1)] [Default(0.58)] "Coverage"
    float  _CloudType;       // [Range(0,1)] [Default(0.55)] "Cloud Type (0=Stratus, 0.5=Cumulus, 1=Cumulonimbus)"
    float  _AnvilAmount;     // [Range(0,1)] [Default(0.35)] "Anvil Top Spread"
    float  _EdgeFade;        // [Range(0.01,0.5)] [Default(0.18)] "Bounds Edge Fade"
    float  _Density;         // [Header(Lighting)] [Range(0,15)] [Default(2.8)] "Density"
    float  _SunIntensity;    // [Range(0,10)] [Default(2.6)] "Sun Intensity"
    float  _ForwardG;        // [Range(0,0.95)] [Default(0.78)] "Forward Scatter G"
    float  _BackG;           // [Range(-0.8,0)] [Default(-0.28)] "Back Scatter G"
    float  _PhaseBlend;      // [Range(0,1)] [Default(0.25)] "Back Scatter Blend"
    float  _MultiScatter;    // [Range(0,1)] [Default(0.58)] "Multiple Scattering"
    float  _PowderStrength;  // [Range(0,1)] [Default(0.65)] "Beer-Powder Effect"
    float  _HazeDistance;    // [Range(10,2000)] [Default(350)] "Haze Distance"
    float  _StepCount;       // [Header(Quality)] [Range(16,96)] [Default(48)] "Step Count"
    float  _LightSteps;      // [Range(2,8)] [Default(5)] "Light Steps"
};

float Remap01Local(float v, float lo, float hi)
{
    return saturate((v - lo) / max(hi - lo, 1e-5f));
}

float IGNLocal(float2 pixel, uint frameIndex)
{
    pixel += float(frameIndex % 64u) * float2(5.588238f, 3.164215f);
    return frac(52.9829189f * frac(dot(pixel, float2(0.06711056f, 0.00583715f))));
}

float HGPhaseLocal(float cosTheta, float g)
{
    float g2 = g * g;
    float denom = max(1.0f + g2 - 2.0f * g * cosTheta, 1e-4f);
    return (1.0f - g2) / (4.0f * PI * pow(denom, 1.5f));
}

float DualPhaseLocal(float cosTheta)
{
    float fwd  = HGPhaseLocal(cosTheta, _ForwardG);
    float back = HGPhaseLocal(cosTheta, _BackG);
    return lerp(fwd, back, _PhaseBlend) * 4.0f * PI;
}

bool IntersectBoxLocal(float3 ro, float3 rd, float3 extent, out float tNear, out float tFar)
{
    float3 safeRd = (abs(rd) < 1e-6f) ? ((rd >= 0.0f) ? 1e-6f : -1e-6f) : rd;
    float3 invRd  = 1.0f / safeRd;
    float3 t0     = (-extent - ro) * invRd;
    float3 t1     = ( extent - ro) * invRd;
    float3 tmin   = min(t0, t1);
    float3 tmax   = max(t0, t1);
    tNear = max(max(tmin.x, tmin.y), tmin.z);
    tFar  = min(min(tmax.x, tmax.y), tmax.z);
    return (tFar > max(tNear, 0.0f));
}

float ComputeHeightProfileLocal(float h)
{
    float stratus      = smoothstep(0.0f, 0.10f, h) * (1.0f - smoothstep(0.20f, 0.38f, h));
    float cumulus      = smoothstep(0.0f, 0.12f, h) * (1.0f - smoothstep(0.48f, 0.82f, h));
    float cumulonimbus = smoothstep(0.0f, 0.10f, h) * (1.0f - smoothstep(0.76f, 0.98f, h));

    float profile = (_CloudType < 0.5f)
        ? lerp(stratus, cumulus, _CloudType * 2.0f)
        : lerp(cumulus, cumulonimbus, (_CloudType - 0.5f) * 2.0f);

    float anvil = smoothstep(0.62f, 0.85f, h) * (1.0f - smoothstep(0.88f, 1.0f, h));
    return saturate(profile + anvil * _AnvilAmount * saturate(_CloudType * 2.0f - 0.4f) * 0.45f);
}

// 事前生成された TextureNoise3D (t8) を用いた高速な雲密度評価
float EvaluateLocalCloudDensity(float3 pObj, float3 pWorld, float3 extent, float3 windDir, bool sampleDetail)
{
    float resultDensity = 0.0f;
    float3 normDist = saturate((extent - abs(pObj)) / max(extent * max(_EdgeFade, 1e-3f), 1e-4f));
    float  boxFade  = normDist.x * normDist.y * normDist.z;
    if (boxFade > 1e-4f)
    {
        float h = saturate((pObj.y + extent.y) / max(extent.y * 2.0f, 1e-4f));
        float heightGrad = ComputeHeightProfileLocal(h);
        if (heightGrad > 1e-4f)
        {
            float3 windScroll = windDir * (_WindSpeed * Time) - windDir * (h * _WindSkew);
            float3 uvw = (pWorld - windScroll) * _ShapeScale * 0.0625f;

            // 2オクターブの 3D テクスチャサンプルで Perlin-Worley 基本形状を構成
            float2 s0 = TextureNoise3D.SampleLevel(Sampler, uvw, 0.0f);
            float2 s1 = TextureNoise3D.SampleLevel(Sampler, uvw * 2.03f + float3(0.31f, 0.17f, 0.53f), 0.0f);

            float perlinFbm = s0.r * 0.65f + s1.r * 0.35f;
            float worleyFbm = s0.g * 0.65f + s1.g * 0.35f;
            float baseCloud = Remap01Local(perlinFbm, -(1.0f - worleyFbm), 1.0f) * heightGrad * boxFade;

            float coverage = saturate(_Coverage);
            float cloud = Remap01Local(baseCloud, 1.0f - coverage, 1.0f) * coverage;
            if (cloud > 1e-4f)
            {
                // 密度が正の箇所でのみ細部浸食を評価（教訓 #3: [branch] if で不要なサンプルを回避）
                [branch]
                if (sampleDetail && _DetailErosion > 1e-3f)
                {
                    float3 detailUVW = uvw * _DetailScale + float3(windDir.x * 0.3f, _EvolveSpeed, windDir.z * 0.3f) * (Time * 0.05f);
                    float2 d0 = TextureNoise3D.SampleLevel(Sampler, detailUVW, 0.0f);
                    float2 d1 = TextureNoise3D.SampleLevel(Sampler, detailUVW * 2.0f, 0.0f);
                    float  detailWorley = d0.g * 0.65f + d1.g * 0.35f;
                    float  detailMod    = lerp(detailWorley, 1.0f - detailWorley, saturate(h * 3.5f));
                    float  erosion      = detailMod * _DetailErosion * pow(saturate(1.0f - cloud * 0.85f), 0.75f);
                    cloud = Remap01Local(cloud, erosion * 0.55f, 1.0f);
                }

                float heightDensity = saturate(0.35f + h * 0.65f);
                resultDensity = cloud * heightDensity * _Density;
            }
        }
    }
    return resultDensity;
}

float3 WorldToObjectPointLocal(float3 p)
{
    float3 d = p - World[3].xyz;
    return float3(dot(d, World[0].xyz) / max(dot(World[0].xyz, World[0].xyz), 1e-6f),
                  dot(d, World[1].xyz) / max(dot(World[1].xyz, World[1].xyz), 1e-6f),
                  dot(d, World[2].xyz) / max(dot(World[2].xyz, World[2].xyz), 1e-6f));
}

float3 WorldToObjectVectorLocal(float3 v)
{
    return float3(dot(v, World[0].xyz) / max(dot(World[0].xyz, World[0].xyz), 1e-6f),
                  dot(v, World[1].xyz) / max(dot(World[1].xyz, World[1].xyz), 1e-6f),
                  dot(v, World[2].xyz) / max(dot(World[2].xyz, World[2].xyz), 1e-6f));
}

PS_INPUT vtx(VS_INPUT input)
{
    PS_INPUT output;
    float4 worldPos = mul(float4(input.Position, 1.0f), World);
    output.WorldPosition = worldPos;
    output.Position      = mul(mul(worldPos, View), Projection);
    output.Normal        = float4(normalize(mul(input.Normal.xyz, (float3x3)World)), 0.0f);
    output.Color         = input.Color;
    output.TexCoord      = input.TexCoord;
    return output;
}

PS_OUTPUT pix(PS_INPUT input, bool isFrontFace : SV_IsFrontFace)
{
    PS_OUTPUT output;

    float3 roWorld  = CameraPosition.xyz;
    float3 toFrag   = input.WorldPosition.xyz - roWorld;
    float  fragDist = length(toFrag);
    float3 rdWorld  = toFrag / max(fragDist, 1e-6f);

    float3 roObj = WorldToObjectPointLocal(roWorld);
    float3 rdObj = WorldToObjectVectorLocal(rdWorld);

    float3 extent = max(_BoundsExtent.xyz, 1e-3f);
    bool cameraInside = all(abs(roObj) < extent);
    if (cameraInside ? isFrontFace : !isFrontFace)
    {
        discard;
    }

    float tNear, tFar;
    if (!IntersectBoxLocal(roObj, rdObj, extent, tNear, tFar))
    {
        discard;
    }
    tNear = max(tNear, 0.0f);

    // シーン深度で不透明物の手前までに制限
    int2   pixelPos   = clamp(int2(input.Position.xy), int2(0, 0), int2(ScreenSize) - int2(1, 1));
    float  sceneDepth = TextureDepth.Load(int3(pixelPos, 0));
    if (sceneDepth < 1.0f)
    {
        float2 uv        = (float2(pixelPos) + 0.5f) / ScreenSize;
        float2 ndc       = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
        float4 sceneClip = mul(float4(ndc, sceneDepth, 1.0f), InverseViewProjection);
        float3 sceneWorld = sceneClip.xyz / max(sceneClip.w, 1e-6f);
        tFar = min(tFar, length(sceneWorld - roWorld));
    }

    if (tFar <= tNear)
    {
        discard;
    }

    int   maxSteps   = clamp((int)round(_StepCount), 16, 96);
    int   lightSteps = clamp((int)round(_LightSteps), 2, 8);
    float raySpan    = tFar - tNear;
    float fineStep   = raySpan / float(maxSteps);
    float coarseStep = fineStep * 2.5f;

    float3 windDir  = normalize(length(_WindDirection.xyz) > 1e-4f ? _WindDirection.xyz : float3(1.0f, 0.0f, 0.0f));
    float3 rawSun   = length(LightDirection.xyz) > 1e-4f ? normalize(LightDirection.xyz) : float3(0.35f, 0.85f, -0.4f);
    if (rawSun.y < 0.18f)
    {
        rawSun = normalize(float3(rawSun.x, max(abs(rawSun.y), 0.28f), rawSun.z));
    }
    float3 sunDir   = rawSun;
    float3 sunObj   = WorldToObjectVectorLocal(sunDir);
    float  cosTheta = dot(rdWorld, sunDir);

    float  jitter        = IGNLocal(input.Position.xy, FrameIndex);
    float  t             = tNear + fineStep * jitter;
    float  tSampled      = tNear;
    bool   inCloud       = false;
    int    zeroCount     = 0;
    float3 accumLight    = 0.0f;
    float  transmittance = 1.0f;

    [loop]
    for (int step = 0; step < 96; ++step)
    {
        if (step >= maxSteps || t >= tFar || transmittance < 0.01f)
        {
            break;
        }

        float3 pObj   = roObj + rdObj * t;
        float3 pWorld = roWorld + rdWorld * t;
        float  density = EvaluateLocalCloudDensity(pObj, pWorld, extent, windDir, inCloud);

        [branch]
        if (!inCloud && density > 1e-4f)
        {
            inCloud   = true;
            zeroCount = 0;
            t         = max(t - coarseStep * 0.5f, tSampled);
            pObj      = roObj + rdObj * t;
            pWorld    = roWorld + rdWorld * t;
            density   = EvaluateLocalCloudDensity(pObj, pWorld, extent, windDir, true);
        }

        [branch]
        if (density > 1e-4f)
        {
            zeroCount = 0;

            // 光源方向への指数ステップ自己影
            float lightStepLen = fineStep * 0.85f;
            float lightT       = lightStepLen * (0.4f + 0.6f * jitter);
            float opticalDepth = 0.0f;

            [loop]
            for (int ls = 0; ls < 8; ++ls)
            {
                if (ls >= lightSteps)
                {
                    break;
                }
                float3 lObj   = pObj + sunObj * lightT;
                float3 lWorld = pWorld + sunDir * lightT;
                if (all(abs(lObj) <= extent))
                {
                    opticalDepth += EvaluateLocalCloudDensity(lObj, lWorld, extent, windDir, false) * lightStepLen;
                }
                lightStepLen *= 1.8f;
                lightT       += lightStepLen;
            }

            float h = saturate((pObj.y + extent.y) / max(extent.y * 2.0f, 1e-4f));
            opticalDepth = opticalDepth * 3.0f + pow(saturate(1.0f - h), 1.5f) * 1.8f;

            float powderRaw = 1.0f - exp(-opticalDepth * 1.5f);
            float powder = lerp(1.0f, saturate(powderRaw * 1.5f + 0.15f), _PowderStrength);

            // 3オクターブ多重散乱（前方ピークを圧縮して白飛びを防止）
            float3 sunScatter = 0.0f;
            float  atten      = 1.0f;
            float  contrib    = 1.0f;
            float  ecc        = 1.0f;

            [unroll]
            for (int n = 0; n < 3; ++n)
            {
                float fwd   = HGPhaseLocal(cosTheta, _ForwardG * ecc) * 4.0f * PI;
                float back  = HGPhaseLocal(cosTheta, _BackG * ecc) * 4.0f * PI;
                fwd         = fwd / (1.0f + fwd * 0.42f);
                float phase = lerp(fwd, back, _PhaseBlend);
                float beer  = exp(-opticalDepth * atten);
                sunScatter += (contrib * beer * phase * ((n == 0) ? powder : 1.0f)).xxx;

                atten   *= 0.45f;
                contrib *= _MultiScatter * 0.40f;
                ecc     *= 0.55f;
            }

            float3 clampedLight = LightColor.rgb / max(1.0f, max(LightColor.r, max(LightColor.g, LightColor.b)));
            float3 sunLight     = clampedLight * (_SunIntensity * 0.42f) * sunScatter;
            float3 ambientColor = lerp(_AmbientBottom.rgb, _AmbientTop.rgb, smoothstep(0.05f, 0.85f, h));
            float  ambientOcc   = lerp(0.28f, 1.0f, smoothstep(0.0f, 0.65f, h)) * lerp(0.45f, 1.0f, exp(-opticalDepth * 0.35f));
            float3 luminance    = (sunLight + ambientColor * ambientOcc * 0.75f) * _CloudColor.rgb;

            float hazeFactor = 1.0f - exp(-t / max(_HazeDistance, 1.0f));
            luminance = lerp(luminance, _HazeColor.rgb, hazeFactor * 0.75f);

            float  stepTrans = exp(-density * fineStep);
            float3 sint      = (luminance - luminance * stepTrans) / max(density, 1e-5f);

            accumLight    += transmittance * sint * density;
            transmittance *= stepTrans;

            tSampled = t + fineStep * 0.5f;
            t       += fineStep;
        }
        else
        {
            if (inCloud)
            {
                zeroCount++;
                if (zeroCount >= 3)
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

    float alpha = saturate((1.0f - transmittance) * _CloudColor.a);
    if (alpha <= 1e-3f)
    {
        discard;
    }

    float3 finalColor = accumLight / max(1.0f - transmittance, 1e-4f);
    finalColor = finalColor / (1.0f + finalColor * 0.52f);
    output.Color = float4(finalColor, alpha);
    return output;
}
