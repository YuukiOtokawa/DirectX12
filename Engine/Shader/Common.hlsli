


cbuffer EnvConstantBuffer : register(b0)
{
    float4 LightDirection;
    float4 LightColor;
    float Exposure;
    float3 Padding;
    float4x4 LightView;
    float4x4 LightProjection;             // シャドウパス用（今描いているカスケードの射影）
    float4x4 CascadeProjection[3];        // Deferredサンプリング用（全カスケード、近→遠）
};


cbuffer CameraConstantBuffer : register(b1)
{
    float4x4 View;
    float4x4 Projection;
    float4 CameraPosition;
    float4x4 InverseViewProjection;       // Deferredで深度からワールド座標を復元する用

};


cbuffer ObjectConstantBuffer : register(b2)
{
    float4x4 World;
};


// フレーム単位の値。RenderManager::DrawGeometryBegin で毎パス書き込む（C++ 側は FRAME_CONSTANT）
cbuffer FrameConstantBuffer : register(b4)
{
    float  Time;            // 起動からの経過秒数（EngineCore::Time::GetTime）
    float  DeltaTime;       // 前フレームからの経過秒数（0.25秒で頭打ち）
    uint   FrameIndex;      // Tick した回数
    float  FramePadding;
    float2 ScreenSize;      // G-Buffer・深度の大きさ（1920x1080）
    float2 InvScreenSize;   // 1 / ScreenSize
};


// シェーダ側で独自のマテリアル cbuffer (register(b3)) を定義したい場合は、
// Common.hlsli を include する前に CUSTOM_MATERIAL_CBUFFER を #define する。
// その場合、下記の共有マテリアル定義は無効化される（Unity風の per-shader プロパティ運用）。
#ifndef CUSTOM_MATERIAL_CBUFFER
cbuffer SubsetConstantBuffer : register(b3)
{
    struct MATERIAL
    {
        float4 BaseColor;
        float4 EmissionColor; // [HDR] [Default(0,0,0,1)] "Emission Color"
        // 既定値の指定がないと0になり、Material.cpp の初期値より優先される（ShaderMetadata.cpp が行末コメントを読む）
        float Metallic;       // [Default(0)]
        float Specular;       // [Default(0.5)]
        float Roughness;      // [Default(0.5)]
        float NormalWeight;   // [Default(1)]
    } Material;
};
#endif






struct VS_INPUT
{
    float3 Position : POSITION;
    float3 Normal : NORMAL;
    float2 TexCoord : TEXCOORD;
    float4 Color : COLOR;
};


struct PS_INPUT
{
    float4 Position : SV_POSITION;
    float4 WorldPosition : POSITION;
    float4 Normal : NORMAL;
    float2 TexCoord : TEXCOORD;
    float4 Color : COLOR;
};

// G-Buffer。フォーマットは RenderTargetManager::GBUFFER_FORMATS と合わせる
struct PS_OUTPUT_GEOMETRY
{
    float4 Color : SV_TARGET0;    // R8G8B8A8_UNORM  rgb: ベースカラー（0..1に丸められる）
    float2 Normal : SV_TARGET1;   // R16G16_SNORM    EncodeNormalOct() した正規化ワールド法線
    float4 Material : SV_TARGET2; // R8G8B8A8_UNORM  r: AO, g: Roughness, b: Metallic, a: Specular（誘電体のF0 = 0.08 * Specular）
    float4 Emission : SV_TARGET3; // R11G11B10_FLOAT rgb: HDRの発光（aと負の値は保存されない）
    // ワールド座標は書かない。Deferredで深度バッファ(TextureDepth)から復元する
};

struct PS_OUTPUT
{
    float4 Color : SV_TARGET0;
};


Texture2D<float4> TextureBaseColor : register(t0);
Texture2D<float4> TextureNormal : register(t1);
Texture2D<float> TextureDepth : register(t2); // メイン深度バッファ（R32_FLOAT）
Texture2D<float4> TextureMaterial : register(t3);
Texture2D<float4> TextureEmission : register(t4);
Texture2D<float4> TextureEnviroment : register(t5);
Texture2D<float4> TextureShadow : register(t6);
Texture2D<float4> TextureSceneColor : register(t7);
// タイル可能な 3D ノイズ（R16G16_UNORM、128^3）。RenderManager::CreateNoiseTexture3D が作る。
//   x: グラディエントノイズ（-1..1 を 0..1 で保存）
//   y: Worley（反転した F1。特徴点で 1、セルの境目で 0 に近い）
// uv = 格子座標 / NOISE_3D_PERIOD で、Sampler（WRAP）を使い SampleLevel でサンプルする
Texture3D<float2> TextureNoise3D : register(t8);
static const float NOISE_3D_PERIOD = 32.0f; // RenderManager.cpp の kNoise3DPeriod と一致させること

SamplerState Sampler : register(s0);
SamplerState SamplerClamp : register(s1); // シャドウマップ用（WRAPだと範囲外で影が繰り返す）

static float PI = 3.14159265359f;


// 単位ベクトルを八面体エンコードで2成分(-1..1)にする。法線G-Buffer（R16G16_SNORM）用
// （ランタイムはfxcでコンパイルするので select() ではなく成分ごとの三項演算子を使う）
float2 OctWrap(float2 v)
{
    return (1.0f - abs(v.yx)) * (v.xy >= 0.0f ? 1.0f : -1.0f);
}

float2 EncodeNormalOct(float3 n)
{
    n /= (abs(n.x) + abs(n.y) + abs(n.z));
    return n.z >= 0.0f ? n.xy : OctWrap(n.xy);
}

float3 DecodeNormalOct(float2 f)
{
    float3 n = float3(f.x, f.y, 1.0f - abs(f.x) - abs(f.y));
    float t = saturate(-n.z);
    n.xy += (n.xy >= 0.0f ? -t : t);
    return normalize(n);
}