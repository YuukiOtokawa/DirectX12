// 標準のマテリアルプロパティ（PBR）。Common.hlsli の後に include する。
//
// マテリアルの値はすべてシェーダー側の宣言で決まる（エンジンは固定の構造体を持たない）。
// 標準の値だけでよいシェーダーはこのファイルを include する。
// 値を足したいシェーダーはこのファイルを include せず、下の6行を自分の
// cbuffer ... : register(b3) にコピーして、続けて独自の値を並べる。
// 名前は保存済みシーン（.scene.yaml の properties）と対応しているので変えないこと。
//
// 各フィールドの行末コメントは Inspector の表示に使う（書き方は CustomMaterial.hlsl を参照）。
// 既定値の指定がないと 0 になる（ShaderMetadata.cpp が行末コメントを読む）
#ifndef STANDARD_MATERIAL_HLSLI
#define STANDARD_MATERIAL_HLSLI

cbuffer MaterialProperties : register(b3)
{
    float4 BaseColor;      // [Header(Surface)] [Color] [Default(1,1,1,1)] "Base Color"
    float4 EmissionColor;  // [HDR] [Default(0,0,0,1)] "Emission Color"
    float  Metallic;       // [Range(0,1)] [Default(0)] "Metallic"
    float  Specular;       // [Range(0,1)] [Default(0.5)] "Specular"
    float  Roughness;      // [Range(0,1)] [Default(0.5)] "Roughness"
    float  NormalWeight;   // [Default(1)] "Normal Weight"
};

#endif
