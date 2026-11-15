#include "Common.hlsli"
#include "Noise.hlsl"

// 画面空間微分から接線基底を作り、接線空間法線(tn)をワールド法線へ変換（Approach B）
float3 PerturbNormal(float3 N, float3 worldPos, float2 uv, float3 tn)
{
    float3 dp1  = ddx(worldPos);
    float3 dp2  = ddy(worldPos);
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
Texture2D _NormalMap : register(t0, space1);  // [Texture] "Normal Map"
Texture2D _ArmMap : register(t1, space1); // [Texture] "ARM Map"

PS_INPUT vtx(VS_INPUT input)
{
    PS_INPUT output;

    float4 worldPosition = mul(float4(input.Position, 1.0f), World);
    output.Position = mul(worldPosition, View);
    output.Position = mul(output.Position, Projection);

    output.WorldPosition = worldPosition;
    output.Normal = mul(float4(input.Normal, 0.0f), World);
    output.TexCoord = input.TexCoord;
    output.Color = input.Color;

    return output;
}

// ソリッドテクスチャのサンプリング空間のスケール（大きいほど模様が細かくなる）
static const float SolidScale = 2.0f;

PS_OUTPUT_GEOMETRY pix(PS_INPUT input)
{
    PS_OUTPUT_GEOMETRY output;

    float3 N = normalize(input.Normal.xyz);

    // 法線マップ（未割当=白ダミーのときはフラット法線として素通し）
    // ダミーは非圧縮1x1で必ず厳密に(1,1,1)になるため、圧縮アーティファクトによる
    // 誤判定を避けるためイコール判定にしている（>0.99fだとBC1等の量子化誤差で
    // 白に近い実データを未割当と誤認する場合がある）
    float3 raw = _NormalMap.Sample(Sampler, input.TexCoord).xyz;
    float3 worldN = N;
    if (!(raw.r == 1.0f && raw.g == 1.0f && raw.b == 1.0f))
    {
        float3 tn = raw * 2.0f - 1.0f;
        tn.xy *= Material.NormalWeight;   // NormalWeight を法線強度として流用
        tn = normalize(tn);
        worldN = PerturbNormal(N, input.WorldPosition.xyz, input.TexCoord, tn);
    }

    // ソリッドテクスチャ：UVではなく3D座標でノイズを評価するので、
    // UVの継ぎ目や引き伸ばしが出ず、物体を削り出したような模様になる
    float3 p = input.WorldPosition.xyz * SolidScale;

    // 大理石：x方向の縞を fbm3 で歪ませる
    float turbulence = fbm3(p, 5);                          // -1 ~ 1
    float marble = sin(p.x * 3.0f + turbulence * 8.0f) * 0.5f + 0.5f;
    marble = pow(marble, 0.5f);
    float3 veinColor = float3(0.25f, 0.25f, 0.30f);
    float3 baseColor = float3(0.95f, 0.94f, 0.90f);
    output.Color.rgb = lerp(veinColor, baseColor, marble);

    // 木目：y軸まわりの同心円（年輪）を fbm3 で揺らす
    //float ring = length(p.xz) * 6.0f + fbm3(p, 4) * 2.0f;
    //float wood = frac(ring);
    //output.Color.rgb = lerp(float3(0.55f, 0.35f, 0.18f), float3(0.35f, 0.20f, 0.10f), wood);

    // ノイズそのもの（グレースケール）
    //output.Color.rgb = fbm3(p, 5) * 0.5f + 0.5f;

    output.Color.a   = 1.0f;
    output.Color     = output.Color * Material.BaseColor;
    output.Normal    = EncodeNormalOct(worldN); // 正規化したワールド法線を八面体エンコード

    // G-Bufferにマテリアル属性を書き込む（Deferredの読み方 r=AO, g=Roughness, b=Metallic, a=Specular に合わせる）
    // ARMマップ未割当時は白(1,1,1)のダミーなので、パラメータの値がそのまま入る。Specular にはARMを掛けない
    float4 arm = _ArmMap.Sample(Sampler, input.TexCoord);
    output.Material = float4(arm.r, arm.g * Material.Roughness, arm.b * Material.Metallic, Material.Specular);
    output.Emission = Material.EmissionColor;

    return output;
}
