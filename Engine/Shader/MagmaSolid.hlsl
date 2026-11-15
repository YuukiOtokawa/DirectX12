// 溶岩（マグマ）のソリッドテクスチャ
//   - ドメインワープした fbm3 で空間そのものを歪ませ、流れたような形にする
//   - 3D Voronoi の F2-F1 で岩盤の割れ目を作り、割れ目を HDR で発光させる（Bloom 前提）
//   - 高さを画面空間微分で法線に反映し、法線マップなしで岩の凹凸を出す
// オブジェクト空間座標で評価するので、物体を動かしても模様は物体に貼り付いたまま。
#define CUSTOM_MATERIAL_CBUFFER
#include "Common.hlsli"
#include "Noise.hlsl"

cbuffer MaterialProperties : register(b3)
{
    float4 _CrustColor;  // [Header(Crust)] [Color] [Default(0.05,0.04,0.04,1)] "Crust Color"
    float4 _RockColor;   // [Color] [Default(0.24,0.19,0.16,1)] "Rock Color"
    float4 _LavaColor;   // [Header(Lava)] [HDR] [Default(6,1.0,0.1,1)] "Lava Color"
    float4 _CoreColor;   // [HDR] [Default(14,7,1.5,1)] "Core Color"
    float  _Scale;       // [Header(Pattern)] [Range(0.1,10)] [Default(1.5)] "Scale"
    float  _Warp;        // [Range(0,4)] [Default(1.5)] "Domain Warp"
    float  _CrackWidth;  // [Range(0.01,0.5)] [Default(0.12)] "Crack Width"
    float  _Bump;        // [Range(0,4)] [Default(1)] "Bump Strength"
    float  _Roughness;   // [Header(Surface)] [Range(0,1)] [Default(0.85)] "Roughness"
    float  _Metallic;    // [Range(0,1)] [Default(0)] "Metallic"
    float  _Specular;    // [Range(0,1)] [Default(0.3)] "Specular"
};

// PS_INPUT にオブジェクト空間座標を足した独自の補間構造体
struct MAGMA_PS_INPUT
{
    float4 Position : SV_POSITION;
    float4 WorldPosition : POSITION;
    float4 Normal : NORMAL;
    float2 TexCoord : TEXCOORD;
    float4 Color : COLOR;
    float3 ObjectPosition : TEXCOORD1;
};

// 3D Voronoi。x: 最近点までの距離(F1), y: 2番目に近い点までの距離(F2)
float2 voronoi3F1F2(float3 p)
{
    float3 ip = floor(p);
    float3 fp = frac(p);
    float f1 = 8.0f;
    float f2 = 8.0f;

    [unroll] for (int z = -1; z <= 1; z++)
    [unroll] for (int y = -1; y <= 1; y++)
    [unroll] for (int x = -1; x <= 1; x++)
    {
        float3 o = float3(x, y, z);
        float3 r = o + random33(ip + o) - fp;
        float d = dot(r, r);
        if (d < f1)      { f2 = f1; f1 = d; }
        else if (d < f2) { f2 = d; }
    }
    return sqrt(float2(f1, f2));
}

// 高さ(height)の画面空間微分から法線を傾ける（Mikkelsen の Surface Gradient によるバンプ）
float3 BumpFromHeight(float3 N, float3 worldPos, float height)
{
    float3 sigmaX = ddx(worldPos);
    float3 sigmaY = ddy(worldPos);
    float3 R1 = cross(sigmaY, N);
    float3 R2 = cross(N, sigmaX);
    float det = dot(sigmaX, R1);
    float3 surfGrad = sign(det) * (ddx(height) * R1 + ddy(height) * R2);
    return normalize(abs(det) * N - surfGrad);
}

MAGMA_PS_INPUT vtx(VS_INPUT input)
{
    MAGMA_PS_INPUT output;

    float4 worldPosition = mul(float4(input.Position, 1.0f), World);
    output.Position = mul(worldPosition, View);
    output.Position = mul(output.Position, Projection);

    output.WorldPosition = worldPosition;
    output.Normal = mul(float4(input.Normal, 0.0f), World);
    output.TexCoord = input.TexCoord;
    output.Color = input.Color;
    output.ObjectPosition = input.Position;

    return output;
}

PS_OUTPUT_GEOMETRY pix(MAGMA_PS_INPUT input)
{
    PS_OUTPUT_GEOMETRY output;

    float3 N = normalize(input.Normal.xyz);
    float3 p = input.ObjectPosition * _Scale;

    // ドメインワープ：fbm3 で作ったベクトル場で座標をずらし、溶岩が流れたような形にする
    float3 q = float3(fbm3(p,                         4),
                      fbm3(p + float3(5.2f, 1.3f, 2.8f), 4),
                      fbm3(p + float3(1.7f, 9.2f, 4.1f), 4));
    float3 wp = p + q * _Warp;

    // 割れ目：Voronoi のセル境界（F2-F1 が小さいところ）
    float2 v = voronoi3F1F2(wp * 1.5f);
    float edge  = v.y - v.x;
    float crack = 1.0f - smoothstep(0.0f, _CrackWidth, edge);           // 割れ目の芯
    float halo  = 1.0f - smoothstep(0.0f, _CrackWidth * 3.0f, edge);    // 割れ目の周りの余熱

    // 熱のムラ：割れ目でも場所によって明るさを変える
    float heat = saturate((fbm3(wp * 2.0f + 3.0f, 4) * 0.5f + 0.5f) * 1.6f);
    float glow = crack * heat;

    // 岩盤：細かいノイズで冷えた溶岩の色ムラを出す
    float detail = fbm3(wp * 6.0f, 3) * 0.5f + 0.5f;
    float plate  = smoothstep(0.0f, _CrackWidth * 2.0f, edge);           // 0: 割れ目, 1: 岩盤の中央
    float3 crust = lerp(_CrustColor.rgb, _RockColor.rgb, saturate(detail * plate * 1.4f));
    float3 baseColor = lerp(crust, float3(0.35f, 0.08f, 0.02f), crack);  // 割れ目の中は赤黒い

    // 凹凸：岩盤は盛り上がり、割れ目は沈む
    float height = (plate * 0.6f + detail * 0.4f) * _Bump * 0.03f;
    float3 worldN = BumpFromHeight(N, input.WorldPosition.xyz, height);

    // 発光：割れ目の芯ほど白熱した色へ。HDRなので Bloom で光が滲む
    float3 emission = lerp(_LavaColor.rgb, _CoreColor.rgb, glow * glow * glow) * glow;
    emission += _LavaColor.rgb * halo * heat * 0.04f;

    output.Color    = float4(baseColor, 1.0f);
    output.Normal   = EncodeNormalOct(worldN);

    // r=AO, g=Roughness, b=Metallic, a=Specular。割れ目は窪みなのでAOを落とし、溶けた部分は少し艶を出す
    float ao        = lerp(0.45f, 1.0f, plate);
    float roughness = lerp(_Roughness, 0.35f, crack);
    output.Material = float4(ao, roughness, _Metallic, _Specular);
    output.Emission = float4(emission, 1.0f);

    return output;
}
