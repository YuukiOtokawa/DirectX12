#include "Common.hlsli"
#include "Noise.hlsl"

// 標準マテリアルプロパティ + 水面波パラメータ（register(b3)）
cbuffer MaterialProperties : register(b3)
{
    float4 BaseColor;      // [Header(Surface)] [Color] [Default(1,1,1,1)] "Base Color"
    float4 EmissionColor;  // [HDR] [Default(0,0,0,1)] "Emission Color"
    float  Metallic;       // [Range(0,1)] [Default(0)] "Metallic"
    float  Specular;       // [Range(0,1)] [Default(0.5)] "Specular"
    float  Roughness;      // [Range(0,1)] [Default(0.5)] "Roughness"
    float  NormalWeight;   // [Default(1)] "Normal Weight"
    float  WaveScale;      // [Header(Wave)] [Range(0.1,100)] [Default(16)] "Wave Scale"
    float  WaveAmplitude;  // [Range(0,10)] [Default(0.5)] "Wave Amplitude"
    float  WaveSpeed;      // [Range(0,5)] [Default(0.5)] "Wave Speed"
};

// 画面空間微分から接線基底を作り、接線空間法線(tn)をワールド法線へ変換（Approach B）
float3 PerturbNormal(float3 N, float3 worldPos, float2 uv, float3 tn) {
    float3 dp1 = ddx(worldPos);
    float3 dp2 = ddy(worldPos);
    float2 duv1 = ddx(uv);
    float2 duv2 = ddy(uv);

    float3 dp2perp = cross(dp2, N);
    float3 dp1perp = cross(N, dp1);
    float3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    float3 B = dp2perp * duv1.y + dp1perp * duv2.y;

    float invmax = rsqrt(max(dot(T, T), dot(B, B)));
    float3x3 TBN = float3x3(T * invmax, B * invmax, N);
    return normalize(mul(tn, TBN));
}

// register space1 の法線マップ。未割当時は白(1,1,1)ダミーが入る。
Texture2D _NormalMap : register(t0, space1); // [Texture] "Normal Map"
Texture2D _ArmMap : register(t1, space1); // [Texture] "ARM Map"

// 水面の高さ関数（頂点変位と法線計算で共通化）
float CalcWaterHeight(float2 xz) {
    return GetWaterHeight(xz * WaveScale, 5, Time * WaveSpeed) * WaveAmplitude;
}

PS_INPUT vtx(VS_INPUT input) {
    PS_INPUT output;
    
    float2 xz = input.Position.xz;
    input.Position.y = CalcWaterHeight(xz);

    // 高さ場 y = CalcWaterHeight(x, z) の中心差分から接線ベクトルを求め、
    // World 変換後の外積でワールド法線を計算する（非一様スケールにも対応）
    float dist = 0.1f;
    float dx = CalcWaterHeight(xz + float2(dist, 0.0f)) - CalcWaterHeight(xz - float2(dist, 0.0f));
    float dz = CalcWaterHeight(xz + float2(0.0f, dist)) - CalcWaterHeight(xz - float2(0.0f, dist));
    float3 tangentX = mul(float4(2.0f * dist, dx, 0.0f, 0.0f), World).xyz;
    float3 tangentZ = mul(float4(0.0f, dz, 2.0f * dist, 0.0f), World).xyz;
    float3 worldNormal = normalize(cross(tangentZ, tangentX));
    
    float4 worldPosition = mul(float4(input.Position, 1.0f), World);
    output.Position = mul(worldPosition, View);
    output.Position = mul(output.Position, Projection);
    
    output.WorldPosition = worldPosition;
    output.Normal = float4(worldNormal, 0.0f);
    output.TexCoord = input.TexCoord;
    output.Color = input.Color;
    
    return output;
}

PS_OUTPUT_GEOMETRY pix(PS_INPUT input) {
    PS_OUTPUT_GEOMETRY output;

    float3 N = normalize(input.Normal.xyz);

    // 垂直成分は保ち、水平成分(xz)だけに強度を掛けて傾きを変える
    N.xz *= NormalWeight;
    float3 worldN = normalize(N);

    output.Color = TextureBaseColor.Sample(Sampler, input.TexCoord) * BaseColor;
    output.Normal = EncodeNormalOct(worldN); // float2 に八面体エンコードして書き込む

    // G-Bufferにマテリアル属性を書き込む（Deferredの読み方 r=AO, g=Roughness, b=Metallic, a=Specular に合わせる）
    // ARMマップ未割当時は白(1,1,1)のダミーなので、パラメータの値がそのまま入る。Specular にはARMを掛けない
    float4 arm = _ArmMap.Sample(Sampler, input.TexCoord);
    output.Material = float4(arm.r, arm.g * Roughness, arm.b * Metallic, Specular);
    output.Emission = EmissionColor;

    return output;
}
