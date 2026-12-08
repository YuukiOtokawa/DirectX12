#include "Common.hlsli"
#include "StandardMaterial.hlsli"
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

PS_OUTPUT_GEOMETRY pix(PS_INPUT input)
{
    PS_OUTPUT_GEOMETRY output;

    float3 eyeVec = normalize(input.WorldPosition.xyz - CameraPosition.xyz);
    float cloudPos = eyeVec.xz * 700.0 / eyeVec.y;

    float2 warp;
    warp.x = fbm2(cloudPos * 0.002, 3, Time * 0.2);
    warp.y = fbm2(cloudPos * 0.002 + 1.0, 3, Time * 0.2);

    float noise = fbm2(cloudPos * 0.002 + warp * 2.0, 8, Time) * 5.0 + 0.0;
    float cloud = saturate(noise);

    output.Color.rgb = lerp(float3(0.2,0.2,1.0), float3(1.0,1.0,1.0), cloud);

    float dist = distance(cloudPos, CameraPosition.xz);
    float fog = exp(-dist * 1.0);

    output.Color.rgb = lerp(output.Color.rgb, float3(1.0,1.0,1.0), fog);
    output.Color.a = 1.0f;
    output.Normal   = EncodeNormalOct(input.Normal); // 正規化したワールド法線を八面体エンコード

    // G-Bufferにマテリアル属性を書き込む（Deferredの読み方 r=AO, g=Roughness, b=Metallic, a=Specular に合わせる）
    // ARMマップ未割当時は白(1,1,1)のダミーなので、パラメータの値がそのまま入る。Specular にはARMを掛けない
    float4 arm = _ArmMap.Sample(Sampler, input.TexCoord);
    output.Material = float4(arm.r, arm.g * Roughness, arm.b * Metallic, Specular);
    output.Emission = EmissionColor;

    return output;
}
