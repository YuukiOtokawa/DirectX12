#include "MeshRenderer.h"
#include "MeshFilter.h"
#include "Engine/Source/Asset/MaterialAsset.h"
#include "Engine/Source/Component/Transform/Transform.h"
#include "RenderManager.h"
#include "Engine/Source/GameObject/GameObject.h"
#include "Engine/Source/Utility/ResourcePath.h"

using namespace EngineCore::General;
using namespace EngineCore::Render::RenderStructure;

bool MeshRenderer::SetMaterialPath(const std::string& filePath) {
	if (filePath.empty()) {
		m_Material.reset();
		return true;
	}
	auto loaded = EngineCore::Asset::LoadMaterial(filePath);
	if (!loaded) {
		return false;
	}
	m_Material = std::move(loaded);
	return true;
}

std::shared_ptr<EngineCore::Render::Material> MeshRenderer::GetEffectiveMaterial() const {
	return m_Material ? m_Material : EngineCore::Asset::GetDefaultMaterial();
}

void MeshRenderer::Draw() {
	auto* owner = GetOwner();
	if (!owner) return;

	auto* transform = owner->GetComponent<Transform>();
	if (!transform) return;

	const auto scale = transform->GetScale();
	const auto rotation = transform->GetRotation();
	const auto position = transform->GetPosition();
	const XMMATRIX world =
		XMMatrixScaling(scale.x, scale.y, scale.z) *
		XMMatrixRotationRollPitchYaw(rotation.x, rotation.y, rotation.z) *
		XMMatrixTranslation(position.x, position.y, position.z);

	DrawMesh(world);
}

void MeshRenderer::DrawMesh(const DirectX::XMMATRIX& world, bool bindMaterial) {
	if (!GetOwner()) return;
	auto meshFilter = GetOwner()->GetComponent<MeshFilter>();
	if (!meshFilter) return;

	auto vertexBuffer = meshFilter->GetVertexBuffer();
	auto vertexData = meshFilter->GetVertexData();
	if (!vertexBuffer || !vertexData) return;

	auto renderManager = EngineCore::Render::RenderManager::GetInstance();
	if (!renderManager) return;

	// 影を落とさないオブジェクトはシャドウパスでは描かない
	if (renderManager->IsShadowPass() && !m_CastShadows) return;

	auto material = GetEffectiveMaterial();
	if (!material) return;

	// Send the caller's World Matrix.
	{
		OBJECT_CONSTANT objectConstant{};
		XMStoreFloat4x4(&objectConstant.World, XMMatrixTranspose(world));

		renderManager->SetConstant(EngineCore::Render::RenderManager::CONSTANT_TYPE::OBJECT, &objectConstant, sizeof(objectConstant));
	}

	// Bind Vertex Buffer and Topology
	renderManager->SetVertexBuffer(vertexBuffer);
	
	auto indexBuffer = meshFilter->GetIndexBuffer();
	if (indexBuffer) {
		renderManager->SetIndexBuffer(indexBuffer);
	}

	renderManager->GetGraphicsCommandList()->IASetPrimitiveTopology(EngineCore::Render::ToD3D12PrimitiveTopology(meshFilter->GetPrimitiveTopology()));

	// Bind Pipeline State
    if (renderManager->IsShadowPass()) {
        // 頂点シェーダーで形を変えるマテリアル（例: Field.hlsl の高さ）は、影用の入口で同じ形にして描く。
        // 入口が無いマテリアルは共通の Shadow.hlsl（World をそのまま使う）
        ID3D12PipelineState* shadowPipeline = renderManager->GetOrCreateShadowPipeline(material->GetShaderFilePath());
        if (shadowPipeline) {
            renderManager->SetPipelineState(shadowPipeline);
        } else if (!renderManager->SetPipelineState("Shadow")) {
            return; // シェーダーの失敗中は影を描かない
        }
    } else {
		// シェーダーファイル×パス種別×CullModeでPSOを引く（初回のみコンパイル）。未設定なら Geometry
		const std::string& shaderFile = material->GetShaderFilePath();
		ID3D12PipelineState* pipeline = renderManager->GetOrCreatePipeline(
			shaderFile.empty() ? EngineCore::ResourcePath::Shader("Geometry.hlsl") : shaderFile,
			m_RenderPassType, "vtx", "pix", m_CullMode);
		if (!pipeline) return; // コンパイル失敗中は描かない
		renderManager->SetPipelineState(pipeline);
	}

	// Reuse the material constant across consecutive branches of the same tree.
	// 大きさ0（b3 を宣言しないシェーダー）は b3 を触らない。シェーダーが b3 を読まないので、前の描画のバインドが残っていてよい
	if (bindMaterial && material->GetBufferSize() > 0) {
		// cbuffer の大きさが不正なシェーダー（Material::SetShader でログに記録済み）では描かない
		if (!renderManager->SetConstant(EngineCore::Render::RenderManager::CONSTANT_TYPE::SUBSET, material->GetBufferData(), static_cast<unsigned int>(material->GetBufferSize()))) return;
	}

	// Bind Material Textures
	if (material->GetTextureBaseColor()) {
		renderManager->SetTexture(EngineCore::Render::RenderManager::TEXTURE_TYPE::BASE_COLOR, material->GetTextureBaseColor());
	} else if (vertexData->GetTextures().empty()) {
		// テクスチャがないとき（読み込み失敗を含む）に、前のオブジェクトのテクスチャを使わない
		renderManager->SetTexture(EngineCore::Render::RenderManager::TEXTURE_TYPE::BASE_COLOR, renderManager->GetWhiteTexture());
	} else {
		for (auto& texture : vertexData->GetTextures()) {
			renderManager->SetTexture(EngineCore::Render::RenderManager::TEXTURE_TYPE::BASE_COLOR, texture.get());
		}
	}

	// マテリアルテクスチャ(space1)テーブルをバインド
	if (material->HasTextureBlock()) {
		renderManager->SetMaterialTextureTable(material->GetTextureBlock());
	} else {
		renderManager->SetMaterialTextureTable(renderManager->GetDefaultMaterialBlock());
	}

	// Issue Draw command
	const D3D12_PRIMITIVE_TOPOLOGY topology = EngineCore::Render::ToD3D12PrimitiveTopology(meshFilter->GetPrimitiveTopology());
	if (indexBuffer && !vertexData->GetIndices().empty()) {
		const UINT indexCount = static_cast<UINT>(vertexData->GetIndices().size());
		renderManager->GetGraphicsCommandList()->DrawIndexedInstanced(
			indexCount, 1, 0, 0, 0);
		renderManager->RecordDrawCall(indexCount, topology);
	} else {
		const UINT vertexCount = static_cast<UINT>(vertexData->GetVertices().size());
		renderManager->GetGraphicsCommandList()->DrawInstanced(
			vertexCount, 1, 0, 0);
		renderManager->RecordDrawCall(vertexCount, topology);
	}
}
