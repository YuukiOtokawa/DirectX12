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

    //input.Position.y = random2(input.Position.xz) * 10.0;
    input.Position.y = GetHeight(input.Position.xz, 5);
        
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

    input.Position.y = GetHeight(input.Position.xz, 5); // vtx と同じ式・同じオクターブ数にすること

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

    float3 N = normalize(input.Normal.xyz);

    // パーリンノイズの高さマップから法線を計算する
    // 隣のピクセルの高さとの差分から法線を計算する
    float dist = 0.1;
    float dx = GetHeight(input.WorldPosition.xz + float2(dist, 0.0), 10) - GetHeight(input.WorldPosition.xz - float2(dist, 0.0), 10);
    float dz = GetHeight(input.WorldPosition.xz + float2(0.0, dist), 10) - GetHeight(input.WorldPosition.xz - float2(0.0, dist), 10);
        
    // 高さ場 y = h(x, z) の上向き法線は (-dx, 2*dist, -dz)
    float3 raw = float3(-dx, 2.0 * dist, -dz);

    // 垂直成分は保ち、水平成分(xz)だけに強度を掛けて傾きを変える
    raw.xz *= Material.NormalWeight;
    float3 worldN = normalize(raw);

    output.Color = TextureBaseColor.Sample(Sampler, input.TexCoord) * Material.BaseColor;
    output.Normal = EncodeNormalOct(worldN); // float2 に八面体エンコードして書き込む

    // G-Bufferにマテリアル属性を書き込む（Deferredの読み方 r=AO, g=Roughness, b=Metallic, a=Specular に合わせる）
    // ARMマップ未割当時は白(1,1,1)のダミーなので、パラメータの値がそのまま入る。Specular にはARMを掛けない
    float4 arm = _ArmMap.Sample(Sampler, input.TexCoord);
    output.Material = float4(arm.r, arm.g * Material.Roughness, arm.b * Material.Metallic, Material.Specular);
    output.Emission = Material.EmissionColor;

    return output;
}
