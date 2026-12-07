#ifndef SKY_CLOUD_COMMON_HLSLI
#define SKY_CLOUD_COMMON_HLSLI

#define CUSTOM_MATERIAL_CBUFFER
#include "Common.hlsli"

// ============================================================================
// 空の雲層（Sky Clouds）共通定義
//   - Ace Combat 7 / 8 や Horizon Zero Dawn (Nubis) / Frostbite (Hillaire) の手法に基づく
//   - すべてのノイズは GPU で事前生成したテクスチャ（space1）からサンプルし、
//     レイマーチ中の手続き型ノイズ計算を排除して高 FPS を維持する
//   - 下層（積雲）・中層（高積雲）・上層（かなとこ雲／巻雲）の多層構造と、
//     雲底の濃い陰影・距離による空気遠望（Aerial Perspective）で奥行きを表現する
// ============================================================================

cbuffer SkyCloudConstantBuffer : register(b3)
{
    float4x4 PrevViewProjection;    // 前フレームの View * Projection（時間方向の再投影用）
    float4   CloudLayerParams;      // x: PlanetRadius, y: CloudBottom, z: CloudTop, w: MaxDistance
    float4   CloudShapeParams;      // x: Coverage, y: CloudTypeBias, z: Density, w: DetailErosion
    float4   CloudScaleParams;      // x: ShapeScale, y: DetailScale, z: WeatherScale, w: WindSkew
    float4   CloudWindParams;       // xy: WindDirXZ, z: WindSpeed, w: EvolveSpeed
    float4   CloudPhaseParams;      // x: ForwardG, y: BackG, z: PhaseBlend, w: SunIntensity
    float4   CloudScatterParams;    // x: MultiScatter, y: Powder, z: CirrusIntensity, w: BaseHeightVar
    float4   CloudAmbientTop;       // rgb: 上側の環境光, w: AnvilAmount（積乱雲・上層雲の強さ）
    float4   CloudAmbientBottom;    // rgb: 下側の環境光（雲底の陰影色）, w: SkyBgIntensity（天球外の空背景補完）
    float4   CloudHazeParams;       // rgb: HazeColor（遠方の大気色）, w: HazeDistance
    float4   CloudMarchParams;      // x: MaxSteps, y: LightSteps, z: TemporalBlend, w: HistoryValid
    float4   CloudResolutionParams; // xy: HalfTexelSize, zw: JitterUVOffset
    float4   CloudMiscParams;       // x: DebugView, y: NoiseSliceZ, z: NoisePeriod, w: RespectGBufferOnly
};

// register space1 にバインドする雲専用テクスチャ群（Common.hlsli の space0 と競合しない）
Texture3D<float4> CloudShapeTex   : register(t0, space1); // 128^3 RGBA8 (R: Perlin-Worley, GBA: Worley 2x/4x/8x)
Texture3D<float4> CloudDetailTex  : register(t1, space1); // 32^3  RGBA8 (RGB: Worley 1x/2x/4x, A: 合成済み細部fbm)
Texture2D<float4> CloudWeatherTex : register(t2, space1); // 512^2 RGBA8 (R: Coverage, G: Type, B: MidLayer, A: Cirrus)
Texture2D<float2> CloudDistTex    : register(t3, space1); // 960x540 RG32F (x: 手前距離, y: 平均距離)
Texture2D<float4> CloudRawTex     : register(t4, space1); // 960x540 RGBA16F (今フレームの生レイマーチ色)

// ----------------------------------------------------------------------------
// 数学・リマップ・乱数ヘルパー
// ----------------------------------------------------------------------------

float Remap(float value, float oldMin, float oldMax, float newMin, float newMax)
{
    return newMin + (value - oldMin) / max(oldMax - oldMin, 1e-5f) * (newMax - newMin);
}

float Remap01(float value, float low, float high)
{
    return saturate((value - low) / max(high - low, 1e-5f));
}

// 画素とフレーム番号から決まる Interleaved Gradient Noise (0..1)
float CloudIGN(float2 pixel, uint frameIndex)
{
    pixel += float(frameIndex % 64u) * float2(5.588238f, 3.164215f);
    return frac(52.9829189f * frac(dot(pixel, float2(0.06711056f, 0.00583715f))));
}

// 光源（太陽）へ向かう単位ベクトルを取得する
// Light.cpp で LightDirection = -forward（光源へ向かう向き）として格納されているため、そのまま正規化する。
// 太陽が水平線近くや下向きに設定されていても雲の上面が照らされ底面が影になるよう、Y成分に下限を持たせる
float3 GetCloudSunDirection()
{
    float3 dir = LightDirection.xyz;
    float  len = length(dir);
    dir = (len > 1e-4f) ? (dir / len) : float3(0.35f, 0.85f, -0.4f);
    if (dir.y < 0.18f)
    {
        dir.y = max(abs(dir.y), 0.28f);
        dir = normalize(dir);
    }
    return dir;
}

// G-Buffer に不透明物（地面・建物など）が描かれた画素かを判定する
bool IsOpaqueScenePixel(int2 fullPixel, float depth)
{
    bool result = false;
    if (depth < 1.0f)
    {
        result = true;
        [branch]
        if (CloudMiscParams.w > 0.5f)
        {
            float4 mat = TextureMaterial.Load(int3(fullPixel, 0));
            float2 nrm = TextureNormal.Load(int3(fullPixel, 0)).xy;
            if (dot(mat, 1.0f) == 0.0f && dot(abs(nrm), 1.0f) == 0.0f)
            {
                result = false;
            }
        }
    }
    return result;
}

// ----------------------------------------------------------------------------
// 球殻（地球の曲率つき雲層）との交差判定
// ----------------------------------------------------------------------------

bool IntersectSphereHeight(float3 ro, float3 rd, float planetRadius, float heightAtSphere, out float t0, out float t1)
{
    float oy   = ro.y + planetRadius;
    float b    = oy * rd.y;
    float c    = (ro.y - heightAtSphere) * (ro.y + heightAtSphere + 2.0f * planetRadius);
    float disc = b * b - c;
    bool  hit  = (disc >= 0.0f);
    float s    = sqrt(max(disc, 0.0f));
    t0 = hit ? (-b - s) : 0.0f;
    t1 = hit ? (-b + s) : -1.0f;
    return hit;
}

bool IntersectCloudShell(float3 ro, float3 rd, out float tEnter, out float tExit)
{
    float planetRadius = CloudLayerParams.x;
    float cloudBottom  = CloudLayerParams.y;
    float cloudTop     = CloudLayerParams.z;
    float maxDistance  = CloudLayerParams.w;

    tEnter = 0.0f;
    tExit  = -1.0f;
    bool valid = false;

    float tInner0, tInner1;
    float tOuter0, tOuter1;
    bool hitInner = IntersectSphereHeight(ro, rd, planetRadius, cloudBottom, tInner0, tInner1);
    bool hitOuter = IntersectSphereHeight(ro, rd, planetRadius, cloudTop,    tOuter0, tOuter1);

    if (hitOuter && tOuter1 > 0.0f)
    {
        if (ro.y < cloudBottom)
        {
            float tGround0, tGround1;
            bool blockedByGround = (rd.y < 0.0f) && IntersectSphereHeight(ro, rd, planetRadius, 0.0f, tGround0, tGround1) && (tGround0 > 0.0f);
            if (!blockedByGround)
            {
                tEnter = max(tInner1, 0.0f);
                tExit  = min(tOuter1, maxDistance);
                valid  = (tExit > tEnter);
            }
        }
        else if (ro.y <= cloudTop)
        {
            tEnter = 0.0f;
            tExit  = (hitInner && tInner0 > 0.0f) ? tInner0 : tOuter1;
            tExit  = min(tExit, maxDistance);
            valid  = (tExit > tEnter);
        }
        else
        {
            if (tOuter0 <= maxDistance)
            {
                tEnter = max(tOuter0, 0.0f);
                tExit  = (hitInner && tInner0 > 0.0f) ? tInner0 : tOuter1;
                tExit  = min(tExit, maxDistance);
                valid  = (tExit > tEnter);
            }
        }
    }

    return valid;
}

// 雲層内の正規化高度 h (0: 下端 CloudBottom, 1: 上端 CloudTop) を求める
float GetCloudHeightFraction(float3 pWorld, float3 ro)
{
    float planetRadius = CloudLayerParams.x;
    float cloudBottom  = CloudLayerParams.y;
    float cloudTop     = CloudLayerParams.z;

    float2 dXZ = pWorld.xz - ro.xz;
    float  dy  = pWorld.y + planetRadius;
    float  distFromCenter = sqrt(dy * dy + dot(dXZ, dXZ));
    float  altitude = distFromCenter - planetRadius;
    return saturate((altitude - cloudBottom) / max(cloudTop - cloudBottom, 1.0f));
}

// ----------------------------------------------------------------------------
// 多層気象分布マップ（Weather Map）と 3 層構造の高度プロファイル
// ----------------------------------------------------------------------------

// 分布マップのサンプル
//   x: 下層〜対流雲群の局所 Coverage (0..1)
//   y: 入道雲・雄大積雲の到達高度 domeTargetH (0.18..0.96：場所ごとに高さが異なる山型ドーム分布)
//   z: タワー頂部から張り出す「かなとこ雲（Anvil）」の局所マスク (0..1：入道雲の柱がある場所の周囲にのみ形成)
//   w: 雲塊ごとの個体差シード (0..1)
float4 SampleCloudWeather(float3 pWorld)
{
    float  weatherScale = max(CloudScaleParams.z, 1.0f);
    float2 windDir      = CloudWindParams.xy;
    float  windSpeed    = CloudWindParams.z;
    float  anvilAmount  = CloudAmbientTop.w;

    // 1) 基本の気象分布 UV と、回転＋非整数スケール（1.62倍）の第2オクターブ UV
    //    歪み（ワープ）は入れず、大小2つの丸い分布を重ねることで、雲を細長く伸ばさずにランダムな配置を作る
    float2 windShift = windDir * (windSpeed * Time * 0.30f);
    float2 posXZ     = pWorld.xz - windShift;
    float2 baseUV    = posXZ / weatherScale;

    float2 rotXZ     = float2(posXZ.x * 0.82f - posXZ.y * 0.57f, posXZ.x * 0.57f + posXZ.y * 0.82f);
    float2 macroUV   = rotXZ / (weatherScale * 1.62f) + float2(0.37f, 0.71f);

    float4 wLow   = CloudWeatherTex.SampleLevel(Sampler, baseUV,  0.0f);
    float4 wMacro = CloudWeatherTex.SampleLevel(Sampler, macroUV, 0.0f);

    float globalCoverage = saturate(CloudShapeParams.x);
    float typeBias       = CloudShapeParams.y;

    // 2) 下層〜対流雲群の Coverage（丸く太い雲塊のまとまりを作る）
    float combinedCov  = lerp(wLow.r, wMacro.r, 0.30f);
    float lowThreshold = lerp(0.76f, 0.20f, globalCoverage);
    float lowCov       = smoothstep(lowThreshold - 0.10f, lowThreshold + 0.26f, combinedCov) * saturate(globalCoverage * 1.35f);

    // 3) 入道雲（多段の山型ドーム）の到達高度：
    //    細長い柱に分かれず、1つの太い山塊として「低い裾野 → 中段の丸い肩ドーム → 高い主峰」が一体で立ち上がるようにする
    float clusterMaxH = lerp(0.58f, 0.96f, smoothstep(0.20f, 0.85f, wMacro.b * 0.60f + wLow.b * 0.40f));
    float towerField  = (wLow.g * 0.65f + wMacro.g * 0.35f) * smoothstep(0.28f, 0.72f, combinedCov);
    float towerThresh = lerp(0.56f, 0.22f, saturate(typeBias));

    // 裾野から山頂まで滑らかに繋がる山型エンベロープ（途中に変なくびれや断裂を作らない）
    float mountainMask = smoothstep(towerThresh - 0.10f, towerThresh + 0.24f, towerField) * saturate(typeBias * 2.2f);
    float baseDeckTop  = lerp(0.16f, 0.23f, wLow.b);
    float domeTargetH  = lerp(baseDeckTop, clusterMaxH, mountainMask);

    // 4) かなとこ雲（Anvil Spread）の局所張り出しマスク：
    //    重要：空全体に雲が湧かないよう、「実際に入道雲のタワー（towerField）が存在する場所とその風下直近」にだけ張り出させる
    float2 anvilUV         = baseUV - windDir * (0.10f * anvilAmount);
    float4 wAnvil          = CloudWeatherTex.SampleLevel(Sampler, anvilUV, 0.0f);
    float  upwindTower     = (wAnvil.g * 0.65f + wMacro.g * 0.35f) * smoothstep(0.30f, 0.75f, wAnvil.r);
    float  localAnvilField = max(towerField, upwindTower * 0.92f);

    // タワーの裾野（towerThresh より少し広い範囲）にのみ張り出しを許可し、タワーのない空では完全に 0 にする
    float  anvilRadiusThresh = max(towerThresh - 0.14f * anvilAmount, 0.18f);
    float  anvilMask         = smoothstep(anvilRadiusThresh, anvilRadiusThresh + 0.20f, localAnvilField)
                             * saturate(typeBias * 2.0f) * anvilAmount;

    float shapeSeed = frac(wLow.b * 0.61f + wMacro.b * 0.39f);

    return float4(lowCov, domeTargetH, anvilMask, shapeSeed);
}

// 太く一体化した山型入道雲ドーム ＋ タワー頂部限定のかなとこ雲プロファイル
float ComputeMultiLayerProfile(
    float h,
    float4 weather,
    out float localLayerH,
    out float effectiveCoverage,
    out float layerIndex,
    out float outTowerCore)
{
    float lowCov       = weather.x;
    float domeTop      = weather.y;
    float anvilMask    = weather.z;
    float shapeSeed    = weather.w;
    float anvilAmount  = CloudAmbientTop.w;
    float baseVar      = CloudScatterParams.w;

    outTowerCore = 0.0f;

    // 1) 雲底〜入道雲山頂までの連続ドームプロファイル
    float lowBase    = clamp(0.02f + (shapeSeed - 0.5f) * baseVar * 0.025f, 0.01f, 0.05f);
    bool  isTallDome = (domeTop > 0.26f);
    float bottomFade = smoothstep(lowBase, lowBase + 0.035f, h);
    float topFade    = 1.0f - smoothstep(domeTop - 0.08f, domeTop + 0.03f, h);
    float domeProfile = bottomFade * topFade;
    float domeH       = saturate((h - lowBase) / max(domeTop - lowBase, 0.05f));

    // 2) タワー頂部のかなとこ雲（Anvil Overhang, h: 0.72 .. 0.95）：
    //    空全体ではなく、入道雲のタワー頂部（anvilMask > 0）でのみ傘のように横へ張り出す
    float anvilBase    = 0.72f;
    float anvilTop     = 0.95f;
    float anvilEnv     = smoothstep(anvilBase, anvilBase + 0.06f, h) * (1.0f - smoothstep(anvilTop - 0.06f, anvilTop, h));
    float anvilProfile = anvilEnv * anvilMask;

    // 3) 中層デッキ（h: 0.40 .. 0.54）：下層の隙間から少しだけ見える控えめな第2層
    float midBase    = 0.40f;
    float midTop     = 0.54f;
    float midEnv     = smoothstep(midBase, midBase + 0.035f, h) * (1.0f - smoothstep(midTop - 0.045f, midTop, h));
    float midCov     = saturate(lowCov * 0.65f * smoothstep(0.45f, 0.82f, shapeSeed)) * baseVar * 0.75f;
    float midProfile = midEnv * step(0.12f, midCov);
    float midH       = saturate((h - midBase) / max(midTop - midBase, 0.04f));

    localLayerH       = domeH;
    effectiveCoverage = lowCov;
    layerIndex        = isTallDome ? 0.5f : 0.0f;
    float profile     = domeProfile;

    if (isTallDome && domeProfile > 0.01f)
    {
        // 入道雲が細長い雲に分裂しないよう、山体の中心〜中腹に太く連続したコア（outTowerCore）を通す
        float towerStrength = saturate((domeTop - 0.23f) / 0.72f);
        effectiveCoverage   = saturate(max(lowCov, towerStrength * 0.95f));
        outTowerCore        = towerStrength * bottomFade * (1.0f - smoothstep(0.72f, 0.98f, domeH));
    }

    // タワー頂部（h >= 0.72）のかなとこ雲の張り出しをタワー本体と一体合成する
    if (h >= anvilBase && anvilProfile > 0.02f)
    {
        effectiveCoverage = max(effectiveCoverage * domeProfile, saturate(anvilMask * (0.95f + 0.35f * anvilAmount)));
        localLayerH       = (domeProfile >= anvilProfile) ? domeH : saturate((h - anvilBase) / (anvilTop - anvilBase));
        layerIndex        = 0.5f;
        profile           = max(profile, anvilProfile);
        outTowerCore      = max(outTowerCore, anvilProfile * 0.55f);
    }
    else if (profile < 0.04f && h >= 0.38f && h < 0.56f && midProfile > 0.01f)
    {
        localLayerH       = midH;
        effectiveCoverage = midCov;
        layerIndex        = 1.0f;
        profile           = midProfile;
    }

    return profile;
}

// ----------------------------------------------------------------------------
// 雲の密度評価（Shape 1回 + 必要なときだけ Detail 1回）
// ----------------------------------------------------------------------------

float SampleCloudDensity(
    float3 pWorld,
    float h,
    float4 weather,
    bool sampleDetail,
    float lod,
    out float outLayerH,
    out float outLayerIndex)
{
    outLayerH     = h;
    outLayerIndex = 0.0f;
    float resultDensity = 0.0f;

    float localLayerH;
    float localCoverage;
    float layerIndex;
    float towerCore;
    float heightGrad = ComputeMultiLayerProfile(h, weather, localLayerH, localCoverage, layerIndex, towerCore);

    outLayerH     = localLayerH;
    outLayerIndex = layerIndex;

    if (localCoverage > 1e-3f && heightGrad > 1e-3f)
    {
        float  shapeScale  = max(CloudScaleParams.x, 1.0f);
        float  detailScale = max(CloudScaleParams.y, 1.0f);
        float  windSkew    = CloudScaleParams.w;
        float2 windDir     = CloudWindParams.xy;
        float  windSpeed   = CloudWindParams.z;
        float  evolveSpeed = CloudWindParams.w;
        float  shapeSeed   = weather.w;

        bool isTower = (layerIndex > 0.3f && layerIndex < 0.7f);

        // 雲が細長い帯やミミズ状に歪む原因になる高周波サイン波ワープは使わず、
        // 雲塊ごとに緩やかな平行オフセットだけを与えて「丸く太い塊」を維持する
        float  layerSpeedMul = (layerIndex > 0.8f) ? 1.20f : 1.0f;
        float3 windOffset = float3(windDir.x, 0.0f, windDir.y) * (windSpeed * layerSpeedMul * Time);
        float3 skewOffset = float3(windDir.x, 0.0f, windDir.y) * (localLayerH * windSkew * (isTower ? 0.35f : 0.85f));
        float3 shapePos   = pWorld - windOffset + skewOffset;

        float3 sampleUVW = shapePos / shapeScale;
        if (isTower)
        {
            // 縦横のスケールを揃えて、細長くならず丸いカリフラワーの塊が積み重なるようにする
            sampleUVW.y *= 0.82f;
        }
        else if (layerIndex > 0.8f && layerIndex < 1.5f)
        {
            sampleUVW *= 1.30f;
        }

        // 1回の 3D テクスチャサンプルで基本形状と 3 スケールの球状 Worley ドーム（大・中・小）を取得
        float4 shapeSample = CloudShapeTex.SampleLevel(Sampler, sampleUVW, 0.0f);
        float  wLarge      = shapeSample.g; // 大ドーム（球の中心で1、溝で0）
        float  wMed        = shapeSample.b; // 中ローブ（球の中心で1、溝で0）
        float  wSmall      = shapeSample.a; // 小コブ（球の中心で1、溝で0）

        // 重要：入道雲の内部（towerCore が高い領域）は絶対に千切れない1つの太い塊として満たし、
        // 外周のシルエット付近（outerSkin）にだけ球状 Worley の丸いコブと溝を刻む
        float  roundDomes = wLarge * 0.56f + wMed * 0.30f + wSmall * 0.14f;
        float  outerSkin  = saturate(1.0f - towerCore * 1.20f);
        float  macroBody  = lerp(shapeSample.r, roundDomes, 0.48f);
        float  baseCloud  = Remap01(macroBody, (1.0f - roundDomes) * 0.28f * outerSkin, 1.0f);

        // 山体の中心コアをしっかり加算して、細長い雲に分かれるのを防ぎ1つの巨大な塊にする
        baseCloud = saturate(baseCloud + towerCore * 0.44f);

        // 雲頂付近では 3D Worley 球体の「丸い頭頂部」だけがポコポコ突き出るようにしきい値を調整
        float topDomeCarve      = smoothstep(0.72f, 1.02f, localLayerH) * 0.30f;
        float bottomBaseCarve   = (1.0f - smoothstep(0.0f, 0.10f, localLayerH)) * 0.28f;
        float coverageThreshold = saturate(1.0f - localCoverage * 0.90f + topDomeCarve + bottomBaseCarve);

        float cloudWithCoverage = Remap01(baseCloud, coverageThreshold, 1.0f) * heightGrad;

        if (cloudWithCoverage > 1e-4f)
        {
            float finalCloud = cloudWithCoverage;
            float detailErosion = CloudShapeParams.w * (1.0f - lod * 0.65f);

            // 雲の最も外側の表面（cloudWithCoverage が小さい輪郭部）にだけ細かいカリフラワーの丸コブを刻む。
            // 内部（cloudWithCoverage が大きい部分）は削らないため、雲が細切れになることがない
            [branch]
            if (sampleDetail && detailErosion > 0.001f)
            {
                float3 detailPos    = shapePos + float3(windDir.x * 0.30f, evolveSpeed, windDir.y * 0.30f) * (windSpeed * 0.20f * Time);
                float  detailSphere = CloudDetailTex.SampleLevel(Sampler, detailPos / detailScale, 0.0f).a;

                float  floretGroove  = smoothstep(0.10f, 0.90f, 1.0f - detailSphere);
                float  surfaceMask   = saturate(1.0f - cloudWithCoverage * 1.35f);
                float  erosionWeight = floretGroove * detailErosion * surfaceMask * 0.42f;
                finalCloud = Remap01(cloudWithCoverage, erosionWeight, 1.0f);
            }

            // 輪郭の密度をキュッと立ち上げて、ぼやけた霧ではなく「もこもことした塊」のシルエットにする
            float crispCondensation = smoothstep(0.0f, 0.42f, finalCloud) * 0.58f + finalCloud * 0.42f;
            float towerDensityBoost = isTower ? 1.85f : 1.15f;
            float heightDensityProfile = smoothstep(0.0f, 0.10f, localLayerH);
            resultDensity = crispCondensation * heightDensityProfile * CloudShapeParams.z * towerDensityBoost;
        }
    }
    return resultDensity;
}

// ----------------------------------------------------------------------------
// 位相関数・多重散乱・太陽方向の光透過率（ライティング）
// ----------------------------------------------------------------------------

float HenyeyGreenstein(float cosTheta, float g)
{
    float g2 = g * g;
    float denom = max(1.0f + g2 - 2.0f * g * cosTheta, 1e-4f);
    return (1.0f - g2) / (4.0f * PI * pow(denom, 1.5f));
}

// 二重の Henyey-Greenstein 位相関数
// 太陽方向の銀縁（前方散乱）と、順光・下から見上げたときの白い散乱（後方散乱ローブ）を両立する
float DualLobePhase(float cosTheta, float gForward, float gBack, float blend)
{
    float fwd  = HenyeyGreenstein(cosTheta, gForward) * 4.0f * PI;
    float back = HenyeyGreenstein(cosTheta, gBack)    * 4.0f * PI;
    // 前方ピークが極端に跳ね上がる領域だけを滑らかに抑え、通常角度の明るさは維持する
    fwd = fwd / (1.0f + max(fwd - 1.0f, 0.0f) * 0.35f);
    // どの角度から見ても雲が暗く沈まないよう、等方散乱ベースラインを加える
    return lerp(max(fwd, back * 0.6f), 1.0f, 0.35f);
}

// 光の方向へ指数間隔でステップして光学的厚さ（Optical Depth）を求める
float SampleLightOpticalDepth(float3 pWorld, float3 ro, float3 sunDir, float localLayerH, float stepDensity, int lightSteps, float jitter)
{
    float cloudTop    = CloudLayerParams.z;
    float cloudBottom = CloudLayerParams.y;
    float thickness   = max(cloudTop - cloudBottom, 1.0f);

    // CloudTop を高く（380〜460）設定した際も 1 ステップあたりの積分距離が肥大化して雲が暗くならないよう、
    // 雲塊の物理スケール（約120m）を基準にライトマーチの基本ステップ幅を決定する
    float refThickness = min(thickness, 125.0f);
    float baseStep = refThickness * 0.028f;
    float tCurrent = baseStep * (0.30f + 0.70f * jitter);
    float stepLen  = baseStep;
    float opticalDepth = 0.0f;

    [loop]
    for (int i = 0; i < 12; ++i)
    {
        if (i >= lightSteps)
        {
            break;
        }

        float actualStep = (i == lightSteps - 1) ? stepLen * 2.0f : stepLen;
        float3 samplePos = pWorld + sunDir * tCurrent;
        float h = GetCloudHeightFraction(samplePos, ro);
        if (h > 0.0f && h < 1.0f)
        {
            float4 w = SampleCloudWeather(samplePos);
            float dummyLayerH, dummyLayerIdx;
            // 最初の1ステップ（太陽側の直近のコブ）のみ細部テクスチャも評価し、カリフラワーの小房ごとのくっきりした陰影溝を作る
            bool sampleFineCrease = (i == 0);
            float d = SampleCloudDensity(samplePos, h, w, sampleFineCrease, (i == 0) ? 0.15f : 0.60f, dummyLayerH, dummyLayerIdx);
            opticalDepth += d * actualStep;
        }

        stepLen  *= 1.72f;
        tCurrent += stepLen;
    }

    // 太陽側に実際に雲がある箇所（opticalDepth > 0）でのみ、雲底方向の厚みを少し補う。
    // これにより、下から見上げたときも「日が当たっている雲の縁・側面」は純白に輝き、
    // 「厚い雲の真下（奥まった底面）」だけに自然な青灰色の陰影が入る
    float occludedWeight = saturate(opticalDepth * 2.5f);
    float baseShadow = (1.0f - localLayerH) * occludedWeight * 0.65f;

    return opticalDepth * 1.85f + baseShadow;
}

// 多重散乱（Octave Scattering）近似 + カリフラワー塊の立体陰影 + 層ごとの明暗コントラスト
float3 ComputeCloudLighting(
    float opticalDepth,
    float stepDensity,
    float globalH,
    float localLayerH,
    float layerIndex,
    float cosTheta,
    float4 weather)
{
    float gForward     = CloudPhaseParams.x;
    float gBack        = CloudPhaseParams.y;
    float phaseBlend   = CloudPhaseParams.z;
    float sunIntensity = CloudPhaseParams.w;
    float multiScatter = CloudScatterParams.x;
    float powderAmount = CloudScatterParams.y;

    // カリフラワー状の丸いコブ（Puff）の立体感強調：
    // 日が直接当たるコブの表面（opticalDepth が小さく密度が高い部分）を明るく際立たせ、
    // コブとコブの間の溝（opticalDepth が中程度の部分）にはっきりした陰影の段差を作って「もこもこ感」を出す
    float densePuff  = 1.0f - exp(-stepDensity * 22.0f);
    float sunlitRim  = exp(-opticalDepth * 1.6f);
    float grooveDip  = smoothstep(0.15f, 0.85f, opticalDepth) * (1.0f - smoothstep(0.85f, 2.20f, opticalDepth));
    float puffRelief = lerp(1.0f, 1.0f + sunlitRim * (0.18f + 0.16f * densePuff) - grooveDip * 0.28f, powderAmount);

    // 4オクターブの多重散乱近似：
    // 1次散乱（n=0）ではコブと溝のコントラストをくっきり出し、高次散乱（n=1..3）で雲の内部や底面へ柔らかい白光を回り込ませる
    float3 sunScatter = 0.0f;
    float  attenuation = 1.15f;
    float  contribution = 1.0f;
    float  phaseEccentricity = 1.0f;

    [unroll]
    for (int n = 0; n < 4; ++n)
    {
        float phase = DualLobePhase(cosTheta, gForward * phaseEccentricity, gBack * phaseEccentricity, phaseBlend);
        float beer  = exp(-opticalDepth * attenuation);
        float pFactor = (n == 0) ? puffRelief : 1.0f;
        sunScatter += (contribution * beer * phase * pFactor).xxx;

        // 高次散乱ほど減衰が緩やかになり（0.28倍）、雲の内部や下側まで白い光が透過する
        attenuation       *= 0.28f;
        contribution      *= multiScatter * 0.68f;
        phaseEccentricity *= 0.50f;
    }

    float3 clampedLightColor = LightColor.rgb / max(1.0f, max(LightColor.r, max(LightColor.g, LightColor.b)));
    // 高高度まで立ち上がる入道雲の上部（globalH > 0.30）は遮るものが少ない直射日光を浴びて白く輝くようにする
    float  towerSunBoost = 1.0f + smoothstep(0.28f, 0.78f, globalH) * 0.25f;
    float3 sunLight = clampedLightColor * (sunIntensity * 0.55f * towerSunBoost) * sunScatter;

    // 各層内部の縦方向グラデーション（下から見上げたときも雲底が黒ずまず、爽やかな青灰色の陰影になるようにする）
    float  layerHeightCurve = smoothstep(0.0f, 0.75f, localLayerH);
    float3 ambientColor     = lerp(CloudAmbientBottom.rgb, CloudAmbientTop.rgb, layerHeightCurve);

    // 雲底のアンビエント：太陽が遮られている厚い中心部だけ AmbientBottom 寄りに落ち着かせる
    float  shadowAO     = lerp(0.62f, 1.05f, exp(-opticalDepth * 0.45f));
    float3 ambientLight = ambientColor * shadowAO;

    // 層ごとのわずかな色調差（前後の層を見分けやすくしつつ、明るさは落とさない）
    float3 layerTint = float3(1.0f, 1.0f, 1.0f);
    if (layerIndex > 0.3f && layerIndex < 0.7f)
    {
        // 入道雲（積乱雲タワー）：上部の白さと中腹〜底面の立体的な陰影を際立たせる
        layerTint = lerp(float3(0.95f, 0.97f, 1.02f), float3(1.04f, 1.03f, 1.01f), smoothstep(0.20f, 0.75f, localLayerH));
    }
    else if (layerIndex > 0.8f && layerIndex < 1.5f)
    {
        // 中層（第2層）：わずかに涼しげなトーンで下層の白い積雲との奥行き差を出す
        layerTint = float3(0.93f, 0.96f, 1.03f);
    }
    else if (layerIndex >= 1.5f)
    {
        // 上層（第3層）：高高度の明るいトーン
        layerTint = float3(0.98f, 1.00f, 1.04f);
    }

    return (sunLight + ambientLight) * layerTint;
}

// ----------------------------------------------------------------------------
// 上層雲（巻雲 / Cirrus）と大気散乱背景
// ----------------------------------------------------------------------------

// 高高度に広がる薄い筋状の巻雲（第4層：成層圏の空気感）
void EvaluateCirrusLayer(float3 ro, float3 rd, float3 sunDir, inout float3 accumLight, inout float transmittance)
{
    float cirrusIntensity = CloudScatterParams.z;
    [branch]
    if (cirrusIntensity <= 0.001f || transmittance <= 0.01f)
    {
        return;
    }

    float planetRadius = CloudLayerParams.x;
    float cloudBottom  = CloudLayerParams.y;
    float cloudTop     = CloudLayerParams.z;
    float cirrusHeight = cloudTop + (cloudTop - cloudBottom) * 1.4f;

    float t0, t1;
    if (!IntersectSphereHeight(ro, rd, planetRadius, cirrusHeight, t0, t1))
    {
        return;
    }
    float tHit = (ro.y < cirrusHeight) ? t1 : t0;
    if (tHit <= 0.0f || tHit > CloudLayerParams.w * 1.5f)
    {
        return;
    }

    float3 pCirrus = ro + rd * tHit;
    float  weatherScale = max(CloudScaleParams.z, 1.0f);
    float2 windDir      = CloudWindParams.xy;
    float  windSpeed    = CloudWindParams.z;

    float2 windVec = windDir * (windSpeed * Time * 0.5f);
    float2 pXZ = pCirrus.xz - windVec;
    float2 windPerp = float2(-windDir.y, windDir.x);
    float2 stretchedUV1 = float2(dot(pXZ, windDir) * 0.35f, dot(pXZ, windPerp) * 1.4f) / weatherScale;
    float2 stretchedUV2 = float2(dot(pXZ, windDir) * 0.85f, dot(pXZ, windPerp) * 2.7f) / weatherScale;

    float4 w1 = CloudWeatherTex.SampleLevel(Sampler, stretchedUV1, 0.0f);
    float4 w2 = CloudWeatherTex.SampleLevel(Sampler, stretchedUV2 + float2(w1.a * 0.08f, w1.r * 0.08f), 0.0f);

    float wisps = smoothstep(0.45f, 0.88f, w1.a * 0.65f + w2.a * 0.35f) * smoothstep(0.30f, 0.78f, w1.r);
    float distFade = exp(-tHit / (CloudLayerParams.w * 0.75f));
    float cirrusAlpha = saturate(wisps * cirrusIntensity * 0.38f * distFade);

    if (cirrusAlpha > 1e-3f)
    {
        float cosTheta = dot(rd, sunDir);
        float phase = DualLobePhase(cosTheta, 0.60f, -0.2f, 0.3f);
        float3 clampedLight = LightColor.rgb / max(1.0f, max(LightColor.r, max(LightColor.g, LightColor.b)));
        float3 cirrusColor = clampedLight * (CloudPhaseParams.w * 0.16f * phase) + CloudAmbientTop.rgb * 0.70f;
        cirrusColor = lerp(CloudHazeParams.rgb, cirrusColor, distFade);

        accumLight    += transmittance * cirrusAlpha * cirrusColor;
        transmittance *= (1.0f - cirrusAlpha);
    }
}

// 大気散乱による空の色（カメラが半径10の SkyDome の外＝雲の中や雲海の上に出たときの背景補完用）
float3 EvaluateAtmosphericSky(float3 rd, float3 sunDir)
{
    float zenith  = saturate(rd.y);
    float horizon = pow(saturate(1.0f - abs(rd.y)), 3.5f);

    // 雲の白さとコントラストが映える、落ち着いた深いコバルトブルーの空
    float3 zenithColor  = float3(0.14f, 0.30f, 0.62f);
    float3 horizonColor = CloudHazeParams.rgb;
    float3 groundColor  = CloudAmbientBottom.rgb * 0.55f;

    float3 sky = (rd.y >= 0.0f)
        ? lerp(horizonColor, zenithColor, pow(zenith, 0.50f))
        : lerp(horizonColor, groundColor, saturate(-rd.y * 3.0f));

    float3 clampedLight = LightColor.rgb / max(1.0f, max(LightColor.r, max(LightColor.g, LightColor.b)));
    float cosTheta = dot(rd, sunDir);
    float mieGlow  = pow(saturate(cosTheta), 10.0f) * 0.22f + pow(saturate(cosTheta), 80.0f) * 0.45f;
    float sunDisk  = smoothstep(0.9993f, 0.99985f, cosTheta) * 1.4f;
    sky += clampedLight * (mieGlow + sunDisk) * saturate(rd.y + 0.15f);
    sky = lerp(sky, horizonColor, horizon * 0.35f);

    return sky;
}

#endif // SKY_CLOUD_COMMON_HLSLI
