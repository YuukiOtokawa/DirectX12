#include "SpriteRenderer.h"
#include "Engine/Source/Manager/Main.h"
#include "Engine/Source/Utility/ResourcePath.h"

using namespace EngineCore::General;
using namespace EngineCore::Render::RenderStructure;
using namespace DirectX;

SpriteRenderer::SpriteRenderer() {
	auto renderManager = EngineCore::Render::RenderManager::GetInstance();

	m_VertexBuffer = renderManager->CreateVertexBuffer(sizeof(VERTEX), 4);
	if (!m_VertexBuffer) return; // 失敗はログに記録済み。Draw で飛ばす

	VERTEX* buffer{};
	HRESULT hr = m_VertexBuffer->Resource->Map(0, nullptr, (void**)&buffer);
	if (FAILED(hr)) {
		m_VertexBuffer.reset();
		return;
	}

	buffer[0].Position = { 0.0f,0.0f,0.0f };
	buffer[1].Position = { 200.0f,0.0f,0.0f };
	buffer[2].Position = { 0.0f,200.0f,0.0f };
	buffer[3].Position = { 200.0f,200.0f,0.0f };

	buffer[0].Color = { 1.0f,1.0f,1.0f,1.0f };
	buffer[1].Color = { 1.0f,1.0f,1.0f,1.0f };
	buffer[2].Color = { 1.0f,1.0f,1.0f,1.0f };
	buffer[3].Color = { 1.0f,1.0f,1.0f,1.0f };

	buffer[0].Normal = { 0.0f,1.0f,0.0f };
	buffer[1].Normal = { 0.0f,1.0f,0.0f };
	buffer[2].Normal = { 0.0f,1.0f,0.0f };
	buffer[3].Normal = { 0.0f,1.0f,0.0f };

	buffer[0].TexCoord = { 0.0f,0.0f };
	buffer[1].TexCoord = { 1.0f,0.0f };
	buffer[2].TexCoord = { 0.0f,1.0f };
	buffer[3].TexCoord = { 1.0f,1.0f };

	m_VertexBuffer->Resource->Unmap(0, nullptr);
}

void SpriteRenderer::Update() {
}

void SpriteRenderer::Draw() {
	if (!m_VertexBuffer) return;
	auto renderManager = EngineCore::Render::RenderManager::GetInstance();
	
	//マトリクス設定
	{
		XMMATRIX world = XMMatrixIdentity();
		OBJECT_CONSTANT objectConstant{};
		XMStoreFloat4x4(&objectConstant.World, XMMatrixTranspose(world));

		renderManager->SetConstant(EngineCore::Render::RenderManager::CONSTANT_TYPE::OBJECT, &objectConstant, sizeof(objectConstant));
	}

	{
		XMMATRIX view = XMMatrixIdentity();
		XMMATRIX projection = XMMatrixOrthographicOffCenterLH(0.0f,
															  renderManager->GetBackBufferWidth(),
															  renderManager->GetBackBufferHeight(),
															  0.0f,
															  0.1f,
															  100.0f);

		CAMERA_CONSTANT cameraConstant{};
		XMStoreFloat4x4(&cameraConstant.View, XMMatrixTranspose(view));
		XMStoreFloat4x4(&cameraConstant.Projection, XMMatrixTranspose(projection));

		renderManager->SetConstant(EngineCore::Render::RenderManager::CONSTANT_TYPE::CAMERA, &cameraConstant, sizeof(cameraConstant));
	}

	renderManager->SetVertexBuffer(m_VertexBuffer.get());
	renderManager->GetGraphicsCommandList()->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);

	ID3D12PipelineState* pipeline = renderManager->GetOrCreatePipeline(EngineCore::ResourcePath::Shader("Unlit.hlsl"), EngineCore::Render::RenderPassType::ForwardOpaque);
	if (!pipeline) return;
	renderManager->SetPipelineState(pipeline);

	renderManager->GetGraphicsCommandList()->DrawInstanced(4, 1, 0, 0);
	renderManager->RecordDrawCall(4, D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
}
