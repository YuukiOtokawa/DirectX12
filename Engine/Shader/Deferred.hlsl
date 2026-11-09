#include "Common.hlsli"

// IBL（環境光）の強さ。直接光との釣り合いを見て調整する
static const float IBL_INTENSITY = 0.5f;

// 方向ベクトル（単位ベクトル）-> 正距円筒の環境マップのUV
// （SampleLevelでミップを明示するので、u=0/1 の継ぎ目で微分が飛んでも問題ない）
float2 EquirectUV(float3 dir)
{
    float2 uv;
    uv.x = -atan2(dir.x, dir.z) / (PI * 2.0f);
    uv.y = acos(clamp(dir.y, -1.0f, 1.0f)) / PI;
    return uv;
}

// 環境光スペキュラのBRDFの積分の近似（LUT不要）。
// Karis, "Physically Based Shading on Mobile" (2014)。Unreal Engine の EnvBRDFApprox と同じ式
float3 EnvBRDFApprox(float3 F0, float roughness, float NoV)
{
    const float4 c0 = float4(-1.0f, -0.0275f, -0.572f, 0.022f);
    const float4 c1 = float4(1.0f, 0.0425f, 1.04f, -0.04f);
    float4 r = roughness * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28f * NoV)) * r.x + r.y;
    float2 AB = float2(-1.04f, 1.04f) * a004 + r.zw;
    // F0がほぼ0（Specular=0）のときは、かすめ角の反射も消す
    return F0 * AB.x + saturate(50.0f * F0.g) * AB.y;
}

PS_INPUT vtx(VS_INPUT input)
{
    PS_INPUT output;

    output.Position = float4(input.Position.xy, 0.0f, 1.0f);

    output.WorldPosition = output.Position;
    output.Normal = float4(0.0f, 0.0f, 1.0f, 0.0f);
    output.TexCoord = input.TexCoord;
    output.Color = input.Color;
    return output;
}

PS_OUTPUT pix(PS_INPUT input)
{
    PS_OUTPUT output;
    
    float4 baseColor = TextureBaseColor.Sample(Sampler, input.TexCoord);
    float4 matParams = TextureMaterial.Sample(Sampler, input.TexCoord);
    float4 emission = TextureEmission.Sample(Sampler, input.TexCoord);

    // 深度は補間すると物体境界で無意味な値になるので Load で読む
    // （G-Bufferと深度は同じ 1920x1080 で、このパスのビューポートも同じ）
    float depth = TextureDepth.Load(int3(input.Position.xy, 0));

    // 何も描かれていない画素（深度がクリア値1.0のまま）はライティングせずベースカラー（クリア色）を出す
    if (depth >= 1.0f)
    {
        output.Color = baseColor;
        output.Color.a = 1.0f;
        return output;
    }

    // 法線は八面体エンコードの2成分。デコード結果は単位ベクトル
    // 八面体の折り返しをまたいで補間しないよう、深度と同じく Load で読む
    float3 norm = DecodeNormalOct(TextureNormal.Load(int3(input.Position.xy, 0)).xy);

    // 深度からワールド座標を復元する
    float2 ndcXY = input.TexCoord * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f); // UV(0..1, Vは下向き) -> NDC(-1..+1, Yは上向き)
    float4 worldPosition = mul(float4(ndcXY, depth, 1.0f), InverseViewProjection);
    float3 position = worldPosition.xyz / worldPosition.w;

    float3 eye = CameraPosition.xyz - position.xyz;
    eye = normalize(eye);

    float3 lightDirection = normalize(LightDirection.xyz);
    float3 halfv = normalize(lightDirection + eye);

    // Use saturate to clamp dot products and prevent invalid light reflections or NaN
    float NoH = saturate(dot(norm, halfv));
    float NoV = saturate(dot(norm, eye));
    float NoL = saturate(dot(norm, lightDirection));
    float VoH = saturate(dot(eye, halfv));

    float ambientocclusion = matParams.r;      // r: Ambient Occlusion（間接光=IBLだけに掛ける）
    float roughness = max(0.01f, matParams.g); // g: Roughness
    float metallic = matParams.b;              // b: Metallic
    float specularParam = matParams.a;         // a: Specular（誘電体のF0 = 0.08 * Specular。既定値0.5で0.04）

    // 金属は拡散を持たず、ベースカラーが反射率(F0)になる
    float3 diffuseColor = baseColor.rgb * (1.0f - metallic);
    float3 F0 = lerp((0.08f * specularParam).xxx, baseColor.rgb, metallic);

    // Shadow mapping (CSM): 内側（高解像度）のカスケードから順に試し、範囲内の最初のものを使う
    float shadowFactor = 1.0f;
    {
        // LightViewは全カスケード共通なので先に1回だけ掛ける
        float4 lightViewPos = mul(float4(position.xyz, 1.0f), LightView);

        for (int c = 0; c < 3; c++)
        {
            float4 shadowPos = mul(lightViewPos, CascadeProjection[c]);
            float3 shadowNDC = shadowPos.xyz / shadowPos.w; // Directional(ortho)はw=1

            // NDC(-1..+1, Yは上向き) -> UV(0..1, Vは下向き)
            float2 shadowUV = shadowNDC.xy * float2(0.5f, -0.5f) + 0.5f;

            // このカスケードの範囲外なら次の（より広い）カスケードへ。
            // 枠の境界でPCFのタップが隣のカスケードを拾わないよう、少し内側までに制限
            if (any(shadowUV < 0.002f) || any(shadowUV > 0.998f) || shadowNDC.z > 1.0f)
                continue;

            // 枠内UV(0..1) -> アトラス(2x2グリッド)上のUVへ
            float2 atlasUV = shadowUV * 0.5f + float2((c % 2) * 0.5f, (c / 2) * 0.5f);

            // PCF 3x3: 周囲9テクセルで「比較してから平均」して影の輪郭を柔らかくする
            // （深度を平均してから比較すると、物体境界で無意味な中間深度になるのでNG）
            const float atlasTexel = 1.0f / 2048.0f; // アトラス上の1テクセル（=枠1024pxの1テクセル）

            float sum = 0.0f;
            [unroll]
            for (int y = -1; y <= 1; y++)
            {
                [unroll]
                for (int x = -1; x <= 1; x++)
                {
                    float mapDepth = TextureShadow.Sample(SamplerClamp, atlasUV + float2(x, y) * atlasTexel).r;
                    // バイアスで自己遮蔽の縞（シャドウアクネ）を防ぐ
                    sum += (shadowNDC.z - 0.005f) > mapDepth ? 0.0f : 1.0f;
                }
            }
            shadowFactor = sum / 9.0f;
            break;
        }
    }

    // 直接光（Directional 1灯）。直接光だけ影で遮る
    float3 direct = 0.0f;
    { // cook-torrance microfacet model（D=GGX, G=Schlick-GGX, F=Schlick）
        float a = roughness * roughness;
        float a2 = a * a;
        float d = (NoH * NoH) * (a2 - 1.0f) + 1.0f;
        d = a2 / (PI * d * d);

        float g;
        float k = ((roughness + 1.0f) * (roughness + 1.0f)) / 8.0f;
        float g1V = NoV / (NoV * (1.0f - k) + k);
        float g1L = NoL / (NoL * (1.0f - k) + k);
        g = g1V * g1L;

        float3 F;
        float power = (-5.55473f * VoH - 6.98316f) * VoH;
        F = F0 + (1.0f - F0) * pow(2.0f, power);

        float3 specular = F * (g * d) / (4.0f * NoV * NoL + 0.001f);
        float3 diffuse = diffuseColor / PI; // Lambert。(1 - F) は掛けない（Unreal Engine と同じ簡略化）

        // * PI はライト強度の単位の選択: 強さ1の白いライトが正面から当たった白い面の拡散を1にする
        direct = (diffuse + specular) * LightColor.rgb * NoL * PI * shadowFactor;
    }

    // IBL（環境光）。影は掛けず、AOだけ掛ける。環境マップは正距円筒（ミップはボックスフィルタ）
    float3 ambient = 0.0f;
    {
        // 拡散: 4x2 のミップ（9）を放射照度の近似として使う。
        // 一様な環境の放射輝度Lに対して Lambert の拡散は albedo * L（/PI と半球の積分PIが打ち消す）
        float3 irradiance = TextureEnviroment.SampleLevel(Sampler, EquirectUV(norm), 9).rgb;
        float3 iblDiffuse = diffuseColor * irradiance;

        // スペキュラ: 反射方向で引き、粗いほど小さい（ぼけた）ミップを使う。
        // 本来はGGXで事前フィルタした環境マップとBRDFのLUTを使う（split sum）が、ミップと解析近似で代用する
        uint envWidth, envHeight, envMipCount;
        TextureEnviroment.GetDimensions(0, envWidth, envHeight, envMipCount);
        float3 reflection = reflect(-eye, norm);
        float mip = roughness * (envMipCount - 1);
        float3 prefiltered = TextureEnviroment.SampleLevel(Sampler, EquirectUV(reflection), mip).rgb;
        float3 iblSpecular = prefiltered * EnvBRDFApprox(F0, roughness, NoV);

        ambient = (iblDiffuse + iblSpecular) * ambientocclusion * IBL_INTENSITY;
    }

    // emissionは自己発光なので影の影響を受けない
    output.Color.xyz = direct + ambient + emission.xyz;
    output.Color.a = 1.0f;

    return output;
}
