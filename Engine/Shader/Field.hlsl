#include "Common.hlsli"
#include "StandardMaterial.hlsli"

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

// MeshField 用の事前ベイク済みハイトマップ・ローカル法線マップ（RenderManager の専用スロット t9 / t10）
Texture2D TextureFieldHeight : register(t9);
Texture2D TextureFieldNormal : register(t10);

PS_INPUT vtx(VS_INPUT input)
{
    PS_INPUT output;

    // 加算 (+=) にすることで Phase 2 のスカート頂点（y = -kSkirtDepth）とも両立する
    input.Position.y += TextureFieldHeight.SampleLevel(SamplerClamp, input.TexCoord, 0).r;

    float4 worldPosition = mul(float4(input.Position, 1.0f), World);
    output.Position = mul(worldPosition, View);
    output.Position = mul(output.Position, Projection);
    
    output.WorldPosition = worldPosition;
    output.Normal = mul(float4(input.Normal, 0.0f), World);
    output.TexCoord = input.TexCoord;
    output.Color = input.Color;
    
    return output;
}

// シャドウパス用の入口。MeshRenderer は vtxShadow / pixShadow があると共通の Shadow.hlsl の代わりにこれを使う。
// vtx と同じ高さを付けないと、影の上では平らな板になり、板より低い所がまるごと影になる
PS_INPUT vtxShadow(VS_INPUT input)
{
    PS_INPUT output;

    input.Position.y += TextureFieldHeight.SampleLevel(SamplerClamp, input.TexCoord, 0).r;

    // シャドウマップはライト視点で描く（Shadow.hlsl と同じ）
    float4 worldPosition = mul(float4(input.Position, 1.0f), World);
    output.Position = mul(worldPosition, LightView);
    output.Position = mul(output.Position, LightProjection);

    // ライト空間のクリップ座標をそのまま渡し、PS側でwで割ってNDC深度にする
    output.WorldPosition = output.Position;

    output.Normal = mul(float4(input.Normal, 0.0f), World);
    output.TexCoord = input.TexCoord;
    output.Color = input.Color;

    return output;
}

PS_OUTPUT pixShadow(PS_INPUT input)
{
    PS_OUTPUT output;

    // NDC深度(0..1)。Directional(ortho)ならw=1なのでzがそのまま線形深度
    float depth = input.WorldPosition.z / input.WorldPosition.w;
    output.Color = float4(depth, 0.0, 0.0, 1.0);

    return output;
}

PS_OUTPUT_GEOMETRY pix(PS_INPUT input)
{
    PS_OUTPUT_GEOMETRY output;

    // ベイク済みローカル法線マップから復元し、水平成分(xz)へ NormalWeight を適用後にワールド空間へ変換
    float3 localN = TextureFieldNormal.Sample(SamplerClamp, input.TexCoord).rgb * 2.0f - 1.0f;
    localN.xz *= NormalWeight;
    float3 worldN = mul(float4(localN, 0.0f), World).xyz;
    float worldNLenSq = dot(worldN, worldN);
    worldN = (worldNLenSq > 1e-8f) ? (worldN * rsqrt(worldNLenSq)) : float3(0.0f, 1.0f, 0.0f);

    output.Color = TextureBaseColor.Sample(Sampler, input.TexCoord) * BaseColor;
    output.Normal = EncodeNormalOct(worldN); // float2 に八面体エンコードして書き込む

    // G-Bufferにマテリアル属性を書き込む（Deferredの読み方 r=AO, g=Roughness, b=Metallic, a=Specular に合わせる）
    // ARMマップ未割当時は白(1,1,1)のダミーなので、パラメータの値がそのまま入る。Specular にはARMを掛けない
    float4 arm = _ArmMap.Sample(Sampler, input.TexCoord);
    output.Material = float4(arm.r, arm.g * Roughness, arm.b * Metallic, Specular);
    output.Emission = EmissionColor;

    return output;
}
