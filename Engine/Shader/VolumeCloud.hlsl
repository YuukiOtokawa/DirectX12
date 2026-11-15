// ボリューム雲（レイマーチング）
//   - 箱型メッシュの内側を、3D ノイズ（CloudFbm。fbm3 と同じ形で整数ハッシュ）の密度場としてレイマーチングする
//   - 風向き・風速でノイズを流し、細部のノイズを別の速さで動かして形を変化させる
//   - 光の方向へ数ステップ進んで自己影をつける
//   - 深度（TextureDepth）を読み、不透明物の奥の雲は積算しない
//   - 負荷対策: 雲のないところは安いノイズで大股に進み（粗いステップ）、雲に当たったら細かく進む。
//     遠いほど fbm の段数と光のステップを減らす（LOD）
//
// 使い方（仕様: .agent/specs/ボリューム雲.md）
//   - Render Pass: Forward Transparent
//   - Cull Mode  : None（表面と裏面の両方を描き、カメラが箱の外なら表面、中なら裏面だけを使う）
//   - Cast Shadows: オフ（オンだと箱の形の影が落ちる）
//   - メッシュは箱型。オブジェクト空間で中心が原点、半分の大きさが Bounds Extent になるもの
#define CUSTOM_MATERIAL_CBUFFER
#include "Common.hlsli"
#include "Noise.hlsl" // Noise Mode = 0 のとき perlinNoise3 を使う（比べる用）

cbuffer MaterialProperties : register(b3)
{
    float4 _CloudColor;      // [Header(Color)] [Color] [Default(1,1,1,1)] "Cloud Color"
    float4 _AmbientColor;    // [HDR] [Default(0.35,0.42,0.55,1)] "Ambient Color"
    float4 _WindDirection;   // [Header(Wind)] [Vector] [Default(1,0,0.3,0)] "Wind Direction"
    float4 _BoundsExtent;    // [Header(Bounds)] [Vector] [Default(0.5,0.5,0.5,0)] "Bounds Extent (Object Space)"
    float  _WindSpeed;       // [Header(Animation)] [Range(0,20)] [Default(2)] "Wind Speed"
    float  _EvolveSpeed;     // [Range(0,5)] [Default(0.5)] "Evolve Speed"
    float  _NoiseScale;      // [Header(Shape)] [Range(0.01,2)] [Default(0.15)] "Noise Scale"
    float  _DetailScale;     // [Range(1,8)] [Default(3)] "Detail Scale"
    float  _DetailWeight;    // [Range(0,1)] [Default(0.35)] "Detail Weight"
    float  _Coverage;        // [Range(0,1)] [Default(0.5)] "Coverage"
    float  _Softness;        // [Range(0.01,1)] [Default(0.15)] "Edge Softness"
    float  _EdgeFade;        // [Range(0.01,0.5)] [Default(0.2)] "Bounds Fade"
    float  _Density;         // [Header(Lighting)] [Range(0,10)] [Default(1.5)] "Density"
    float  _LightAbsorption; // [Range(0,10)] [Default(1.0)] "Light Absorption"
    float  _PhaseG;          // [Range(0,0.9)] [Default(0.3)] "Forward Scattering"
    float  _StepCount;       // [Header(Quality)] [Range(8,128)] [Default(48)] "Step Count"
    float  _LightStepCount;  // [Range(0,16)] [Default(4)] "Light Step Count"
    float  _Octaves;         // [Range(1,6)] [Default(4)] "Octaves"
    float  _CoarseStepScale; // [Header(Optimization)] [Range(1,8)] [Default(4)] "Coarse Step Scale"
    float  _LodDistance;     // [Range(0,2000)] [Default(300)] "LOD Distance (0 = Off)"
    float  _NoiseMode;       // [Range(0,2)] [Default(2)] "Noise Mode (0 = perlinNoise3, 1 = Integer Hash, 2 = 3D Texture)"
    float  _LightReuse;      // [Range(1,8)] [Default(4)] "Light Reuse Steps"
    float  _WorleyWeight;    // [Header(Cloud Shape)] [Range(0,1)] [Default(0.7)] "Worley Weight (Noise Mode 2 only)"
    float  _DetailErosion;   // [Range(0,1)] [Default(0.4)] "Detail Erosion (0 = Multiply Mix)"
    float  _WeatherScale;    // [Header(Weather Map)] [Range(0.02,1)] [Default(0.2)] "Weather Scale"
    float  _WeatherStrength; // [Range(0,1)] [Default(0.7)] "Weather Strength (0 = Off)"
    float  _MaxStepLength;   // [Header(Step Quality)] [Range(0,10)] [Default(1)] "Max Step Length (0 = Off)"
    float  _StepSoftening;   // [Range(0,10)] [Default(3)] "Step Softening (0 = Off)"
    float  _HeightShape;     // [Header(Height)] [Range(0,1)] [Default(0.8)] "Height Shape (0 = Off)"
    float  _CloudType;       // [Header(Cloud Type)] [Range(0,1)] [Default(0)] "Cloud Type (0 = Cumulus, 0.5 = Stratocumulus, 1 = Stratus)"
    float  _BaseHeightVariation; // [Range(0,1)] [Default(0.5)] "Base Height Variation (0 = Off)"
};

static const int MAX_STEPS = 128;
static const int MAX_LIGHT_STEPS = 16;
// 粗いステップと細かいステップを合わせたループ回数の上限
static const int MAX_ITERATIONS = 256;
// 粗いステップで調べるときの fbm の段数
static const int COARSE_OCTAVES = 2;

// 1画素の中で変わらない値。pix の先頭で1回だけ計算する
static float3 s_WindOffset;

// 雲の種類（Cloud Type）で調整した実効値。pix の先頭で SetupCloudType が決める
static float s_WorleyWeight;   // Worley Weight × 種類ごとの倍率
static float s_DetailErosion;  // Detail Erosion × 種類ごとの倍率
static float s_CloudThickness; // 雲の厚み（分布マップで決まる頂上の高さに掛ける）
static float s_TopFadeStart;   // 雲の厚みのどこから細り始めるか（0..1）
static float s_SoftnessScale;  // 輪郭の幅に掛ける

// 雲の種類: 0 = 積雲（底が平らで頂上が丸い塊）、0.5 = 層積雲（平たい塊）、1 = 層雲（薄く一様で、境目がぼやける）。
// 0 のときは Cloud Type を足す前と同じ値になる
void SetupCloudType()
{
    float s = saturate(_CloudType);
    s_WorleyWeight = _WorleyWeight * lerp(1.0f, 0.3f, s);   // 層雲ほど塊が弱い
    s_DetailErosion = _DetailErosion * lerp(1.0f, 0.4f, s); // 層雲ほど縁が削れない
    s_CloudThickness = lerp(1.0f, 0.25f, s);                // 層雲ほど薄い
    s_TopFadeStart = lerp(0.35f, 0.75f, s);                 // 層雲ほど頂上が平ら
    s_SoftnessScale = lerp(1.0f, 2.5f, s);                  // 層雲ほど輪郭がぼやける
}

// ---------------------------------------------------------------
// 雲専用のノイズ
// Noise.hlsl の perlinNoise3 と同じ形のグラディエントノイズだが、ハッシュを sin から整数演算に替えて軽くする。
//   - perlinNoise3 は格子点ごとに sin を 3 回（1回で計 24 回）使う。雲は1画素で数百回ノイズを引くので、ここが一番重い
//   - 格子点ごとのハッシュは uint 1 つだけにし、軸ごとの掛け算は8つの格子点で共有する
//   - 勾配は improved Perlin の 12 方向から選ぶ（ベクトルを作らず、選択と加減算だけで内積を出す）
// 整数ハッシュは座標が大きくなっても精度が落ちない（長時間起動で Time が大きくなっても動きが粗くならない）。
// 乱数の並びと勾配の向きが perlinNoise3 と違うので、模様と値の分布は少し変わる。
// Noise.hlsl は他のシェーダーも使っているので変えない
// ---------------------------------------------------------------

// uint を1つ混ぜる（PCG の出力関数）
uint HashMix(uint n)
{
    uint state = n * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

// ハッシュ h で 12 方向の勾配を選び、格子点からのオフセット f との内積を返す（improved Perlin の grad）
float GradDot(uint h, float3 f)
{
    h &= 15u;
    float u = (h < 8u) ? f.x : f.y;
    float v = (h < 4u) ? f.y : ((h == 12u || h == 14u) ? f.x : f.z);
    return (((h & 1u) != 0u) ? -u : u) + (((h & 2u) != 0u) ? -v : v);
}

// グラディエントノイズ（おおむね -1..1）
float CloudNoise3(float3 p)
{
    float3 ip = floor(p);
    float3 fp = p - ip;

    // 軸ごとの掛け算は格子点で共有する（x0/x1, y0/y1, z0/z1 の6回だけ）
    int3 i0 = int3(ip);
    uint x0 = asuint(i0.x) * 73856093u;
    uint x1 = asuint(i0.x + 1) * 73856093u;
    uint y0 = asuint(i0.y) * 19349663u;
    uint y1 = asuint(i0.y + 1) * 19349663u;
    uint z0 = asuint(i0.z) * 83492791u;
    uint z1 = asuint(i0.z + 1) * 83492791u;

    float a = GradDot(HashMix(x0 ^ y0 ^ z0), fp - float3(0.0f, 0.0f, 0.0f));
    float b = GradDot(HashMix(x1 ^ y0 ^ z0), fp - float3(1.0f, 0.0f, 0.0f));
    float c = GradDot(HashMix(x0 ^ y1 ^ z0), fp - float3(0.0f, 1.0f, 0.0f));
    float d = GradDot(HashMix(x1 ^ y1 ^ z0), fp - float3(1.0f, 1.0f, 0.0f));
    float e = GradDot(HashMix(x0 ^ y0 ^ z1), fp - float3(0.0f, 0.0f, 1.0f));
    float f = GradDot(HashMix(x1 ^ y0 ^ z1), fp - float3(1.0f, 0.0f, 1.0f));
    float g = GradDot(HashMix(x0 ^ y1 ^ z1), fp - float3(0.0f, 1.0f, 1.0f));
    float h = GradDot(HashMix(x1 ^ y1 ^ z1), fp - float3(1.0f, 1.0f, 1.0f));

    float3 s = fp * fp * (3.0f - 2.0f * fp); // smoothstep(0, 1, fp)

    float v1 = lerp(lerp(a, b, s.x), lerp(c, d, s.x), s.y);
    float v2 = lerp(lerp(e, f, s.x), lerp(g, h, s.x), s.y);
    return lerp(v1, v2, s.z);
}

// 3D テクスチャのノイズ（Perlin、-1..1）。p は格子座標（NOISE_3D_PERIOD ごとにくり返す）
float TextureNoise3(float3 p)
{
    return TextureNoise3D.SampleLevel(Sampler, p / NOISE_3D_PERIOD, 0.0f).x * 2.0f - 1.0f;
}

// テクスチャのノイズは周期 NOISE_3D_PERIOD でくり返し、fbm の各段（周波数 2 倍ずつ）も同じ周期でそろってしまう。
// 段ごとに座標を回転させて、くり返しの向きをずらす（回転は直交行列なので、ノイズの大きさは変わらない）
static const float3x3 NOISE_OCTAVE_ROTATION = float3x3(
     0.00f,  0.80f,  0.60f,
    -0.80f,  0.36f, -0.48f,
    -0.60f, -0.48f,  0.64f);

// fbm3 と同じ重ね方（段 i の振幅 0.5^(i+1)、周波数 2^i）
// Noise Mode で中身のノイズを切り替える（マテリアル全体で同じ値なので、分岐の負荷はほぼない）
// 注意: 三項演算子 (a ? f() : g()) は HLSL では両方を計算するので、切り替えは必ず if で書く
float CloudFbm(float3 p, int octaves)
{
    float value = 0.0f;
    float amplitude = 0.5f;
    int mode = (_NoiseMode < 0.5f) ? 0 : ((_NoiseMode < 1.5f) ? 1 : 2);

    [loop]
    for (int i = 0; i < 6; ++i)
    {
        if (i >= octaves)
        {
            break;
        }

        float n;
        [branch]
        if (mode == 2)
        {
            n = TextureNoise3(p);
        }
        else if (mode == 1)
        {
            n = CloudNoise3(p);
        }
        else
        {
            n = perlinNoise3(p);
        }
        value += amplitude * n;

        p = (mode == 2) ? mul(p, NOISE_OCTAVE_ROTATION) * 2.0f : p * 2.0f;
        amplitude *= 0.5f;
    }

    return value;
}

// 3D テクスチャの Perlin と Worley を、1段につき1回のサンプルで同時に重ねる
//   x: Perlin の fbm（-1..1、CloudFbm と同じ重ね方）
//   y: Worley の fbm（0..1。振幅の合計で割って、段数が変わっても範囲が同じになるようにする）
float2 TextureFbm2(float3 p, int octaves)
{
    float perlin = 0.0f;
    float worley = 0.0f;
    float amplitude = 0.5f;
    float amplitudeSum = 0.0f;

    [loop]
    for (int i = 0; i < 6; ++i)
    {
        if (i >= octaves)
        {
            break;
        }
        float2 s = TextureNoise3D.SampleLevel(Sampler, p / NOISE_3D_PERIOD, 0.0f);
        perlin += amplitude * (s.x * 2.0f - 1.0f);
        worley += amplitude * s.y;
        amplitudeSum += amplitude;

        p = mul(p, NOISE_OCTAVE_ROTATION) * 2.0f;
        amplitude *= 0.5f;
    }

    return float2(perlin, worley / max(amplitudeSum, 1e-4f));
}

bool UseTextureNoise()
{
    return _NoiseMode >= 1.5f;
}

// Worley の塊の縁を Perlin で揺らす強さ（Noise Mode 2 の大きな形）
static const float WORLEY_PERLIN_DISTORTION = 0.5f;

// 大きな形（0..1）
// Noise Mode 2 では Worley の塊を元にする: worleyBlob = Worley の fbm + (Perlin - 0.5) * 揺らす強さ。
// Perlin だけの形をしきい値で切ると、境目がスポンジ状につながった管（上から見ると細長い筋や輪）になる。
// Worley はセルごとの丸い塊なので、管がつながりにくい。Perlin は塊の縁を不規則にするために使う。
// Worley Weight で Perlin だけの形と混ぜる
float CloudShape(float3 q, int octaves)
{
    float shape;
    [branch]
    if (UseTextureNoise())
    {
        float2 f = TextureFbm2(q, octaves);
        float perlin01 = f.x * 0.5f + 0.5f;
        float worleyBlob = saturate(f.y + (perlin01 - 0.5f) * WORLEY_PERLIN_DISTORTION);
        shape = lerp(perlin01, worleyBlob, s_WorleyWeight);
    }
    else
    {
        shape = CloudFbm(q, octaves) * 0.5f + 0.5f;
    }
    return shape;
}

// 細部（0..1）
// Noise Mode 2 では Worley を反転したもの（セルの境目ほど大きい）。Detail Erosion では、ここが大きいところから削れる
float CloudDetail(float3 qDetail, int octaves)
{
    float detail;
    [branch]
    if (UseTextureNoise())
    {
        detail = 1.0f - TextureFbm2(qDetail, octaves).y;
    }
    else
    {
        detail = CloudFbm(qDetail, octaves) * 0.5f + 0.5f;
    }
    return detail;
}

// テクスチャの Worley（反転した F1）の平均。RenderManager.cpp と同じ計算を Python で再現し、6 万点で求めた値（0.4794）
// Worley の生成方法を変えたら測り直すこと
static const float WORLEY_MEAN = 0.48f;

// しきい値
// Worley Weight と Detail Erosion は雲の量そのものを変えてしまうので、その分をしきい値で打ち消し、
// Coverage だけで雲の量が決まるようにする（平均値を使った近似なので、量が完全に同じにはならない）。
// Coverage は分布マップ（Weather Map）で場所ごとに変わるので、サンプル点ごとに求める
//   x: 大きな形（shape）での雲の境目。細部を計算しないときは、これと比べる
//   y: 細部を混ぜた値（n）の雲の境目。ここから輪郭の幅で密度が立ち上がる
//   z: shape がこれ以下なら、細部を混ぜても雲にならない（細部の計算を省く判定）
float3 CloudThresholds(float coverage)
{
    bool textureNoise = UseTextureNoise();

    // Coverage が大きいほどしきい値が下がり、雲が増える
    // Noise Mode 2 の Worley の塊は、Perlin より平均が (WORLEY_MEAN - 0.5) だけずれる。その分しきい値もずらす
    float boundary = (1.0f - coverage) + (textureNoise ? s_WorleyWeight * (WORLEY_MEAN - 0.5f) : 0.0f);

    // 細部の平均（Noise Mode 2 は 1 - Worley、それ以外は Perlin の 0..1）
    float detailMean = textureNoise ? (1.0f - WORLEY_MEAN) : 0.5f;

    float densityThreshold;
    float shapeThreshold;
    if (s_DetailErosion > 0.0f)
    {
        // 削る方式: 縁では n = (shape - e) / (1 - e)。e の平均で境目が動かないよう、n のしきい値を下げる
        float e = s_DetailErosion * detailMean;
        densityThreshold = max((boundary - e) / max(1.0f - e, 1e-4f), 0.0f);
        // 削る方式では n <= shape なので、shape がしきい値以下なら雲にならない
        shapeThreshold = densityThreshold;
    }
    else
    {
        // 掛け算の方式: n = shape * (1 - w + 2w * detail)。平均では (1 + w(2 * detailMean - 1)) 倍になる
        densityThreshold = boundary * (1.0f + _DetailWeight * (2.0f * detailMean - 1.0f));
        // n は最大で shape の (1 + w) 倍
        shapeThreshold = densityThreshold / (1.0f + _DetailWeight);
    }

    return float3(boundary, densityThreshold, shapeThreshold);
}

// 輪郭の幅（pix の先頭で、ステップ幅から決める）
static float s_EdgeSoftness;

struct CLOUD_PS_INPUT
{
    float4 Position : SV_POSITION;
    float4 WorldPosition : POSITION;
};

CLOUD_PS_INPUT vtx(VS_INPUT input)
{
    CLOUD_PS_INPUT output;

    float4 worldPosition = mul(float4(input.Position, 1.0f), World);
    output.Position = mul(worldPosition, View);
    output.Position = mul(output.Position, Projection);
    output.WorldPosition = worldPosition;

    return output;
}

// ---------------------------------------------------------------
// 座標変換（World の行 = オブジェクトの各軸 × スケール、4行目 = 位置）
// せん断のない World（回転・非一様スケール・移動）なら、逆行列なしでオブジェクト空間に戻せる
// ---------------------------------------------------------------
float3 WorldToObjectPoint(float3 p)
{
    float3 d = p - World[3].xyz;
    return float3(dot(d, World[0].xyz) / dot(World[0].xyz, World[0].xyz),
                  dot(d, World[1].xyz) / dot(World[1].xyz, World[1].xyz),
                  dot(d, World[2].xyz) / dot(World[2].xyz, World[2].xyz));
}

float3 WorldToObjectVector(float3 v)
{
    return float3(dot(v, World[0].xyz) / dot(World[0].xyz, World[0].xyz),
                  dot(v, World[1].xyz) / dot(World[1].xyz, World[1].xyz),
                  dot(v, World[2].xyz) / dot(World[2].xyz, World[2].xyz));
}

// レイと箱（中心が原点、半分の大きさ extent）の交差。x: 入る t, y: 出る t
// オブジェクト空間のレイ方向は正規化しないので、t はワールド空間の距離のまま使える
float2 IntersectBox(float3 ro, float3 rd, float3 extent)
{
    float3 inv = 1.0f / rd;
    float3 t0 = (-extent - ro) * inv;
    float3 t1 = ( extent - ro) * inv;
    float3 tmin = min(t0, t1);
    float3 tmax = max(t0, t1);
    return float2(max(max(tmin.x, tmin.y), tmin.z), min(min(tmax.x, tmax.y), tmax.z));
}

// ---------------------------------------------------------------
// 密度
// ---------------------------------------------------------------
float3 WindOffset()
{
    float3 dir = _WindDirection.xyz;
    float len = length(dir);
    dir = (len > 1e-4f) ? dir / len : float3(1.0f, 0.0f, 0.0f);
    return dir * (_WindSpeed * Time);
}

// 箱の縁による重み（0..1）。0 のところは雲がない
// 高さによる形の変化は ApplyHeightShape で大きな形を削って作る（前はここで密度に高さの重みを掛けていた）
float BoundsWeight(float3 pObject, float3 extent)
{
    // 箱の縁で密度を 0 に落として、箱の形が見えないようにする
    float3 u = abs(pObject) / extent; // 0: 中心, 1: 面
    return saturate((1.0f - max(u.x, u.z)) / _EdgeFade) * saturate((1.0f - u.y) / _EdgeFade);
}

// 高さで大きな形を削る（L）
// 底は平らに、上に行くほど細らせて、頂上が丸い塊にする。雲の頂上の高さは分布マップで変わる（雲の多い場所ほど背が高い）。
// 分布マップは 2D なので、これがないと雲の量が上下で同じになり、箱の上から下まで柱のように伸びる。
// 雲の底の高さも場所ごとに変わる（Base Height Variation）ので、高さの違う雲が前後に並んで立体感が出る
//   weather: 分布マップの値（0..1、分布マップなしは 0.5）
//   base   : その場所の雲の底の高さ（箱の高さに対する割合 0..1）
float ApplyHeightShape(float shape, float3 pObject, float3 extent, float weather, float base)
{
    float h = pObject.y / extent.y * 0.5f + 0.5f; // 0: 箱の底, 1: 箱の天井
    // その場所の雲の頂上の高さ。底から上の残りの高さに対して、分布マップと雲の種類の厚みで決める
    float top = base + (1.0f - base) * lerp(0.5f, 1.0f, weather) * s_CloudThickness;
    float fadeStart = base + (top - base) * s_TopFadeStart;
    float profile = smoothstep(base, base + 0.07f, h) * (1.0f - smoothstep(fadeStart, top, h));
    // 上の方ほど大きく引くので、強い塊（shape の大きいところ）だけが上まで残る
    return shape - (1.0f - profile) * _HeightShape;
}

// 大きな形のノイズ座標（風に乗って流れる）
float3 ShapeCoord(float3 pWorld)
{
    return (pWorld - s_WindOffset) * _NoiseScale;
}

// 分布マップ（Weather Map）
// 大きな形より Weather Scale 倍だけゆっくり変わる 2D のノイズ（3D テクスチャの y 固定の断面）で、場所ごとに雲の量を 0〜2 倍にする。
// 雲のある場所とない場所に分かれ、網目のような雲が一面に広がらなくなる。平均では Coverage のまま
//   x: その場所の Coverage
//   y: 分布マップの値（0..1。高さの形で雲の頂上を決めるのに使う。分布マップなしは 0.5）
//   z: その場所の雲の底の高さ（箱の高さに対する割合。Base Height Variation が 0 なら 0）
float3 LocalWeather(float3 pWorld)
{
    float coverage = _Coverage;
    float weather = 0.5f;
    float base = 0.0f;

    float3 q = ShapeCoord(pWorld) * _WeatherScale;
    // 形の変化（Evolve Speed）よりずっと遅く、分布も少しずつ変わる
    float slowTime = _EvolveSpeed * Time * 0.05f;

    [branch]
    if (_WeatherStrength > 0.0f)
    {
        float3 p = float3(q.x, 17.31f + slowTime, q.z);
        float perlin01 = TextureNoise3D.SampleLevel(Sampler, p / NOISE_3D_PERIOD, 0.0f).x;
        // メリハリをつける（平均 0.5 は保ったまま 0 と 1 に寄せる）
        weather = lerp(0.5f, smoothstep(0.35f, 0.65f, perlin01), _WeatherStrength);
        coverage = saturate(_Coverage * 2.0f * weather);
    }

    [branch]
    if (_BaseHeightVariation > 0.0f)
    {
        // 分布マップとは別の断面を使い、雲の量と底の高さが無関係に変わるようにする
        float3 p = float3(q.x + 11.7f, 53.13f + slowTime, q.z - 7.9f);
        float perlin01 = TextureNoise3D.SampleLevel(Sampler, p / NOISE_3D_PERIOD, 0.0f).x;
        // 底は箱の高さの最大 60% まで上げる（上に雲の入る余地を残す）
        base = _BaseHeightVariation * smoothstep(0.3f, 0.7f, perlin01) * 0.6f;
    }

    return float3(coverage, weather, base);
}

// 密度
//   octaves      : 大きな形の fbm の段数
//   detailOctaves: 細部の fbm の段数（0 なら細部を計算しない）
// fxc は途中の return があると「未初期化の可能性」の警告を出すので、戻り値は1か所にまとめる
float CloudDensity(float3 pWorld, float3 pObject, float3 extent, int octaves, int detailOctaves)
{
    float d = 0.0f;

    float weight = BoundsWeight(pObject, extent);
    if (weight > 0.0f)
    {
        float3 q = ShapeCoord(pWorld);
        float3 localWeather = LocalWeather(pWorld);
        float shape = ApplyHeightShape(CloudShape(q, octaves), pObject, extent, localWeather.y, localWeather.z);

        // x: 大きな形の境目、y: 細部を混ぜた値の境目、z: 細部の計算を省く上限
        float3 thresholds = CloudThresholds(localWeather.x);
        float shapeBoundary = thresholds.x;

        // 細部を計算しないとき（遠く・自己影）は、大きな形の境目そのものと比べる（細部を混ぜたときと平均で同じ量になる）
        bool withDetail = detailOctaves > 0;
        float shapeThreshold = withDetail ? thresholds.z : shapeBoundary;

        // 細部を混ぜてもしきい値に届かないなら雲はないので、細部（ノイズをもう1回）を計算しない
        if (shape > shapeThreshold)
        {
            float n = shape;
            float densityThreshold = shapeBoundary;
            if (withDetail)
            {
                densityThreshold = thresholds.y;

                // 細部: 大きな形とは別の速さで動かし、形が崩れたり湧いたりするように見せる
                float3 evolve = float3(0.0f, _EvolveSpeed * Time, 0.0f);
                float detail = CloudDetail(q * _DetailScale + evolve - s_WindOffset * (_NoiseScale * 0.5f), detailOctaves);

                [branch]
                if (s_DetailErosion > 0.0f)
                {
                    // 削る方式: remap(shape, erosion, 1, 0, 1)。細部の大きいところ（Worley の境目）から削れる。
                    // 雲の内側まで同じだけ削ると穴だらけでちぎれて見えるので、境目から離れる（shape が大きい）ほど弱める
                    float depth = saturate((shape - shapeBoundary) / max(1.0f - shapeBoundary, 1e-4f));
                    float erosion = detail * s_DetailErosion * (1.0f - depth);
                    n = saturate((shape - erosion) / max(1.0f - erosion, 1e-4f));
                }
                else
                {
                    // 掛け算の方式（Phase 5 からの混ぜ方）
                    n = lerp(shape, shape * detail * 2.0f, _DetailWeight);
                }
            }
            d = smoothstep(densityThreshold, densityThreshold + s_EdgeSoftness, n) * weight;
        }
    }

    return d;
}

// 粗いステップ用: この点に雲がある「かもしれない」かを安く調べる（CloudFbm を COARSE_OCTAVES 段だけ）
// 省いた段と細部が足し得る最大値を上乗せして、雲を見落とさない側に倒す
bool MayHaveCloud(float3 pWorld, float3 pObject, float3 extent, int octaves)
{
    bool result = false;

    if (BoundsWeight(pObject, extent) > 0.0f)
    {
        int coarseOctaves = min(octaves, COARSE_OCTAVES);
        float3 localWeather = LocalWeather(pWorld);
        float shapeLow = ApplyHeightShape(CloudShape(ShapeCoord(pWorld), coarseOctaves), pObject, extent, localWeather.y, localWeather.z);

        // fbm の段 i の振幅は 0.5^(i+1)。省いた段の振幅の合計を、0..1 に直す（× 0.5）
        // ノイズの値はおおむね ±1 に収まる前提。Perlin-Worley では Worley の段も省くので、余裕を 2 倍にする
        float omitted = (pow(0.5f, (float)coarseOctaves) - pow(0.5f, (float)octaves)) * 0.5f;
        if (UseTextureNoise())
        {
            omitted *= 2.0f;
        }
        // 細部ありとなしのどちらでも見落とさないよう、低い方のしきい値と比べる
        float3 thresholds = CloudThresholds(localWeather.x);
        result = (shapeLow + omitted) > min(thresholds.z, thresholds.x);
    }

    return result;
}

// Henyey-Greenstein の位相関数（g > 0 で光の進む向きに強く散乱する＝太陽側の縁が明るくなる）
float PhaseHG(float cosTheta, float g)
{
    float g2 = g * g;
    return (1.0f - g2) / (4.0f * PI * pow(max(1.0f + g2 - 2.0f * g * cosTheta, 1e-4f), 1.5f));
}

// 自己影で各区間のどこを調べるか（0..1、画素ごとに違う。pix の先頭で決める）
// 全画素で同じ位置（区間の真ん中）だと、自己影の値がステップの層にそろって、日の当たる部分に縞が出る
static float s_LightJitter;

// 光の方向に進んで、その点に届く光の割合（透過率）を求める
// ステップの間隔は光源側ほど 2 倍ずつ広げる（1, 2, 4, 8, ...）。影の見た目は近くの密度で大きく決まるので、
// 近くを細かく・遠くを粗く調べれば、少ない回数でも等間隔に近い結果になる
float LightTransmittance(float3 pWorld, float3 pObject, float3 lightDirWorld, float3 lightDirObject, float3 extent, int lightSteps)
{
    float opticalDepth = 0.0f;

    float tExit = IntersectBox(pObject, lightDirObject, extent).y;
    if (lightSteps > 0 && tExit > 0.0f)
    {
        // 区間の長さの合計 = seg * (2^n - 1) = tExit
        float seg = tExit / (exp2((float)lightSteps) - 1.0f);
        float tStart = 0.0f;

        [loop]
        for (int i = 0; i < MAX_LIGHT_STEPS; ++i)
        {
            if (i >= lightSteps)
            {
                break;
            }
            float t = tStart + s_LightJitter * seg; // 区間の中の、画素ごとに違う位置で調べる
            // 自己影は細部が見えにくいので、大きな形を2段だけにして細部は計算しない
            opticalDepth += CloudDensity(pWorld + lightDirWorld * t, pObject + lightDirObject * t, extent, 2, 0) * seg;
            tStart += seg;
            seg *= 2.0f;
        }
    }

    // lightSteps が 0 のときは opticalDepth = 0 で、影なし（透過率 1）
    return exp(-opticalDepth * _Density * _LightAbsorption);
}

// 画素ごとに決まった 0..1 の値（Interleaved Gradient Noise）。ステップの開始位置をずらして縞を目立たなくする
float InterleavedGradientNoise(float2 pixel)
{
    return frac(52.9829189f * frac(dot(pixel, float2(0.06711056f, 0.00583715f))));
}

PS_OUTPUT pix(CLOUD_PS_INPUT input, bool isFrontFace : SV_IsFrontFace)
{
    PS_OUTPUT output;

    float3 extent = max(_BoundsExtent.xyz, 1e-3f);
    s_WindOffset = WindOffset();
    SetupCloudType();

    // 視線（ワールド空間で正規化。オブジェクト空間の方向は正規化しない）
    float3 roWorld = CameraPosition.xyz;
    float3 rdWorld = normalize(input.WorldPosition.xyz - roWorld);
    float3 roObject = WorldToObjectPoint(roWorld);
    float3 rdObject = WorldToObjectVector(rdWorld);

    // Cull None のとき二重に積算しないよう、カメラが箱の外なら表面、中なら裏面だけを使う
    bool cameraInside = all(abs(roObject) < extent);
    if (isFrontFace == cameraInside)
    {
        discard;
    }

    float2 hit = IntersectBox(roObject, rdObject, extent);
    float tNear = max(hit.x, 0.0f);
    float tFar = hit.y;

    // 不透明物（Deferred / ForwardOpaque）までの距離で打ち切る
    float depth = TextureDepth.Load(int3(input.Position.xy, 0));
    if (depth < 1.0f)
    {
        float2 uv = input.Position.xy * InvScreenSize;
        float2 ndcXY = uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f);
        float4 scene = mul(float4(ndcXY, depth, 1.0f), InverseViewProjection);
        float sceneDist = dot(scene.xyz / scene.w - roWorld, rdWorld);
        tFar = min(tFar, sceneDist);
    }

    if (tFar <= tNear)
    {
        discard;
    }

    // ステップ数: Step Count を最低とし、1ステップが Max Step Length を超えないように増やす（上限 MAX_STEPS）。
    // 箱が高いなど、箱の中を通る長さが長いとステップが粗くなり、層（縞模様）が見えるのを防ぐ。そのぶん重くなる
    int steps = clamp((int)_StepCount, 1, MAX_STEPS);
    if (_MaxStepLength > 0.0f)
    {
        steps = clamp((int)ceil((tFar - tNear) / _MaxStepLength), steps, MAX_STEPS);
    }
    int lightSteps = clamp((int)_LightStepCount, 0, MAX_LIGHT_STEPS);
    int octaves = clamp((int)_Octaves, 1, 6);

    // 細かいステップ（雲の中）と粗いステップ（雲のないところを大股に進む）
    float fineStep = (tFar - tNear) / (float)steps;

    // 輪郭の幅: ステップが粗いと、1ステップの間にノイズの値が大きく変わり、輪郭が層になって見える。
    // その変化（およそ ステップ幅 × Noise Scale）より輪郭の幅を広くして、層をなじませる
    s_EdgeSoftness = max(_Softness * s_SoftnessScale, fineStep * _NoiseScale * _StepSoftening);
    // 既存のマテリアルでは新しいプロパティが 0 のことがあるので、1 未満は既定の 4 として扱う
    float coarseScale = (_CoarseStepScale < 1.0f) ? 4.0f : min(_CoarseStepScale, 8.0f);
    float coarseStep = fineStep * coarseScale;
    // 細かいステップで雲のない点がこの回数続いたら、粗いステップに戻る。
    // 粗いステップ1回分より多く進んでから戻るので、行ったり来たりしても必ず前に進む
    int emptyToCoarse = (int)coarseScale + 2;

    float t = tNear + fineStep * InterleavedGradientNoise(input.Position.xy);

    // 自己影の縞対策: 調べる位置と、計算し直すタイミングを画素ごとにずらす（視線のずらしとは別の値を使う）
    float lightJitter = InterleavedGradientNoise(input.Position.xy + float2(37.0f, 17.0f));
    s_LightJitter = lightJitter;

    float3 lightDirWorld = normalize(LightDirection.xyz); // 光源へ向かう向き
    float3 lightDirObject = WorldToObjectVector(lightDirWorld);
    // 視線と光の向きのなす角（光源を背にしたときに縁が明るくなる散乱）
    float phase = PhaseHG(dot(rdWorld, lightDirWorld), _PhaseG) * 4.0f * PI; // 等方散乱で 1 になるよう正規化

    float transmittance = 1.0f;
    float3 color = 0.0f;

    bool fineMode = false;
    int emptyCount = 0;
    // 細かいステップで最後に調べた位置。粗いステップから戻るとき、ここより手前には戻らない
    // （戻ると同じ区間を2回計算することになり、かえって重くなる）
    float tSampled = tNear - fineStep;

    // 自己影は Light Reuse Steps 回に1回だけ計算し、間は同じ値を使う（光の当たり方は近くの点でほぼ同じ）
    // 既存のマテリアルでは 0 のことがあるので、1 未満は既定の 4 として扱う
    int lightReuse = (_LightReuse < 1.0f) ? 4 : min((int)_LightReuse, 8);
    float lightT = 1.0f;
    int lightAge = lightReuse; // lightReuse 以上なら、次に密度のある点で計算し直す
    // 最初に計算した後だけ、次に計算し直すまでの回数を画素ごとに変える（全画素で同じ段の位置で切り替わらないように）
    int firstLightAge = (int)(lightJitter * lightReuse);
    bool firstLight = true;

    [loop]
    for (int i = 0; i < MAX_ITERATIONS; ++i)
    {
        if (t >= tFar || transmittance < 0.01f)
        {
            break;
        }

        float3 pWorld = roWorld + rdWorld * t;
        float3 pObject = roObject + rdObject * t;

        // 遠いほど fbm の段数と光のステップを減らす（LOD Distance で最小になる。0 なら減らさない）
        float lod = (_LodDistance > 0.0f) ? saturate(t / _LodDistance) : 0.0f;
        int minOctaves = min(octaves, 2);
        int lodOctaves = max(octaves - (int)(lod * (octaves - minOctaves) + 0.5f), minOctaves);
        int detailOctaves = (lod >= 1.0f) ? 0 : max(lodOctaves - 1, 1);
        int minLightSteps = min(lightSteps, 2);
        int lodLightSteps = max(lightSteps - (int)(lod * (lightSteps - minLightSteps) + 0.5f), minLightSteps);

        if (!fineMode)
        {
            if (MayHaveCloud(pWorld, pObject, extent, lodOctaves))
            {
                // 雲の端はこの粗いステップと1つ前の間にある。1つ前から細かいステップで進み直す
                // ただし、細かいステップで調べ済みの区間には戻らない
                fineMode = true;
                emptyCount = 0;
                t = max(max(t - coarseStep + fineStep, tNear), tSampled + fineStep);
            }
            else
            {
                t += coarseStep;
            }
        }
        else
        {
            float density = CloudDensity(pWorld, pObject, extent, lodOctaves, detailOctaves);
            tSampled = t;
            if (density > 0.0f)
            {
                emptyCount = 0;

                if (lightAge >= lightReuse)
                {
                    lightT = LightTransmittance(pWorld, pObject, lightDirWorld, lightDirObject, extent, lodLightSteps);
                    lightAge = firstLight ? firstLightAge : 0;
                    firstLight = false;
                }
                lightAge++;

                float3 luminance = (LightColor.rgb * lightT * phase + _AmbientColor.rgb) * _CloudColor.rgb;

                // このステップで散乱・吸収される割合
                float alpha = 1.0f - exp(-density * _Density * fineStep);
                color += transmittance * alpha * luminance;
                transmittance *= 1.0f - alpha;
            }
            else
            {
                emptyCount++;
                if (emptyCount >= emptyToCoarse)
                {
                    fineMode = false;
                    // 粗いステップで先へ飛ぶので、次の雲では自己影を計算し直す
                    lightAge = lightReuse;
                }
            }

            t += fineStep;
        }
    }

    float coverage = 1.0f - transmittance;
    if (coverage < 0.001f)
    {
        discard;
    }

    // 積算した色は乗算済みアルファ。PSO のブレンドは SRC_ALPHA / INV_SRC_ALPHA なので非乗算に戻す
    output.Color = float4(color / coverage, coverage);
    return output;
}
