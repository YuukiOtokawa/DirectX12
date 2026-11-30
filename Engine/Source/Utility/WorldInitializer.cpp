#include "WorldInitializer.h"

#include "Engine/Source/Manager/ObjectManager.h"
#include "Engine/Source/GameObject/GameObject.h"
#include "Engine/Source/Component/Transform/Transform.h"
#include "Engine/Source/Component/Polygon/MeshFilter.h"
#include "Engine/Source/Component/Polygon/MeshRenderer.h"
#include "Engine/Source/Component/Polygon/Light.h"
#include "Engine/Source/Component/Camera/Camera.h"
#include "Engine/Source/Render/RenderManager.h"

#include "ResourcePath.h"
#include "VertexData.h"
#include "Engine/Source/Asset/MeshAsset.h"


namespace EngineCore::Utility {

    void InitializeWorld(EngineCore::Manager::ObjectManager* objectManager) {
        if (!objectManager) return;

        // 1. 水平な正方形の上向き板ポリゴン
        // Pos(0.0,0.0,0.0) Scale(5,5,5) Rot(0,0,0)
        auto planeObj = objectManager->CreateObject();
        planeObj->SetName("GroundPlane");

        // Transform追加
        planeObj->AddComponent<General::Transform>();
        auto planeTransform = planeObj->GetComponent<General::Transform>();
        if (planeTransform) {
            planeTransform->SetPosition(Vector3(0.0f, 0.0f, 0.0f));
            planeTransform->SetScale(Vector3(5.0f, 5.0f, 5.0f));
            planeTransform->SetRotation(Vector3(0.0f, 0.0f, 0.0f));
        }

        // MeshFilter と MeshRenderer の追加
        planeObj->AddComponent<General::MeshFilter>();
        auto meshFilter = planeObj->GetComponent<General::MeshFilter>();
        if (meshFilter) {
            meshFilter->LoadBuiltinPlane({ EngineCore::ResourcePath::Asset("field004.dds") });
        }
        auto meshRenderer = planeObj->AddComponent<General::MeshRenderer>();
        meshRenderer->SetShaderFile(EngineCore::ResourcePath::Shader("Geometry.hlsl")); // デフォルトのジオメトリシェーダーを使用
        meshRenderer->GetMaterial().SetRenderPassType(EngineCore::Render::RenderPassType::DeferredOpaque);

        {
            // 2. 天球
            // Pos(0.0,0.0,0.0) Scale(5,5,5) Rot(0,0,0)
            auto skyObj = objectManager->CreateObject();
            skyObj->SetName("SkyDome");

            // Transform追加
            skyObj->AddComponent<General::Transform>();
            auto skyTransform = skyObj->GetComponent<General::Transform>();
            if (skyTransform) {
                skyTransform->SetPosition(Vector3(0.0f, 0.0f, 0.0f));
                skyTransform->SetScale(Vector3(1000.0f, 1000.0f, 1000.0f));
                skyTransform->SetRotation(Vector3(0.0f, 0.0f, 0.0f));
            }

            auto skyVertexData = EngineCore::Asset::LoadMesh(EngineCore::ResourcePath::Asset("sky.obj"));


            // MeshFilter と MeshRenderer の追加
            skyObj->AddComponent<General::MeshFilter>();
            auto meshRenderer = skyObj->AddComponent<General::MeshRenderer>();
            auto meshFilter = skyObj->GetComponent<General::MeshFilter>();
            if (meshFilter && skyVertexData) {
                meshFilter->SetVertexData(skyVertexData);
                meshFilter->SetPrimitiveTopology(skyVertexData->GetPrimitiveTopology());
            }
            meshRenderer->SetShaderFile(EngineCore::ResourcePath::Shader("Unlit.hlsl")); // スカイドーム用のシェーダーを使用
            meshRenderer->GetMaterial().SetRenderPassType(EngineCore::Render::RenderPassType::ForwardOpaque);
            meshRenderer->SetCastShadows(false); // 天球は影を落とさない
        }

        // 3. ライトオブジェクト
        auto lightObj = objectManager->CreateObject();
        lightObj->SetName("DirectionalLight");
        
        lightObj->AddComponent<General::Transform>();
        auto lightTransform = lightObj->GetComponent<General::Transform>();
        if (lightTransform) {
            lightTransform->SetPosition(Vector3(0.0f, 5.0f, 0.0f));
            // 少し斜め下（地面方向）を照らすように回転を設定 (Pitch: 0.7f, Yaw: 0.7f)
            lightTransform->SetRotation(Vector3(-0.5f, 0.5f, 0.0f));
        }
        lightObj->AddComponent<General::Light>();

        // 4. GameView用カメラ
        auto cameraObj = objectManager->CreateObject();
        cameraObj->SetName("GameCamera"); // "EditorCamera" 以外の名前で登録

        cameraObj->AddComponent<General::Transform>();
        auto cameraTransform = cameraObj->GetComponent<General::Transform>();
        if (cameraTransform) {
            cameraTransform->SetPosition(Vector3(0.0f, 4.0f, -10.0f));
            cameraTransform->SetRotation(Vector3(0.3f, 0.0f, 0.0f)); // 少し下を向く
        }
        cameraObj->AddComponent<General::Camera>();
    }
}
