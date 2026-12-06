#include "Engine/Source/Manager/Main.h"
#include "RenderTargetManager.h"
#include "RenderManager.h"
#include "RenderTargetFactory.h"
#include "D3DX12.h"
#include "Engine/Source/Utility/Log.h"
#include <cstdio>

namespace EngineCore::Render {

	RenderTargetManager::~RenderTargetManager() = default;

	void RenderTargetManager::InitBackBufferAndDepth(ID3D12Device* device, IDXGISwapChain3* swapChain, int backBufferWidth, int backBufferHeight)
	{
		m_Viewport.TopLeftX = 0.f;
		m_Viewport.TopLeftY = 0.f;
		m_Viewport.Width = (FLOAT)backBufferWidth;
		m_Viewport.Height = (FLOAT)backBufferHeight;
		m_Viewport.MinDepth = 0.f;
		m_Viewport.MaxDepth = 1.f;

		m_ScissorRect.top = 0;
		m_ScissorRect.left = 0;
		m_ScissorRect.right = backBufferWidth;
		m_ScissorRect.bottom = backBufferHeight;

		// RenderTargetDescriptorHeap
		{
			D3D12_DESCRIPTOR_HEAP_DESC heapDesc{};
			heapDesc.NumDescriptors = 2;
			heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
			heapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
			heapDesc.NodeMask = 0;

			HRESULT hr = device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&m_BackBufferDescriptorHeap));
			Log::ThrowIfFailed(hr, "CreateDescriptorHeap of the back buffer failed");

			UINT size = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
			for (UINT i = 0; i < 2; ++i)
			{
				m_BackBufferHandle[i] = m_BackBufferDescriptorHeap->GetCPUDescriptorHandleForHeapStart();
				m_BackBufferHandle[i].ptr += size * i;
			}
		}

		CreateBackBufferTargets(device, swapChain);
		m_BackBuffer[0]->SetName(L"RenderTarget");
		m_BackBuffer[1]->SetName(L"RenderTarget");

		// DepthBufferDescriptorHeap（0: メイン深度, 1: シャドウアトラス深度, 2: メイン深度の読み取り専用）
		{
			D3D12_DESCRIPTOR_HEAP_DESC descriptorHeapDesc{};
			descriptorHeapDesc.NumDescriptors = 3;
			descriptorHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
			descriptorHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
			descriptorHeapDesc.NodeMask = 0;

			HRESULT hr = device->CreateDescriptorHeap(&descriptorHeapDesc, IID_PPV_ARGS(&m_DepthBufferDescriptorHeap));
			Log::ThrowIfFailed(hr, "CreateDescriptorHeap of the depth buffer failed");
		}

		// G-Buffer（1920x1080固定）と同じサイズにする。Deferredが深度からワールド座標を復元するので一致が必要
		CreateDepthBuffer(device, 1920, 1080);

		CreateShadowDepthBuffer(device);
		m_ShadowDepthBuffer->SetName(L"ShadowDepthBuffer");
	}

	void RenderTargetManager::CreateGBuffers(ID3D12Device* device, DescriptorAllocator& srvAllocator, DescriptorAllocator& rtvAllocator)
	{
		// クリア値は RenderManager::DrawGeometryBegin のクリア色と一致させる（一致しないと最適化クリアにならない）
		FLOAT colorClear[4] = { 0.0f, 1.0f, 0.0f, 1.0f };
		FLOAT zeroClear[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

		// 古いものを先に破棄してディスクリプタを返す（リサイズ時は呼び出し元がGPUの完了を待っている）
		m_ColorBuffer.reset();
		m_ColorBuffer = RenderTargetFactory::Create(device, srvAllocator, rtvAllocator, 1920, 1080, GBUFFER_FORMATS[GBUFFER_COLOR], colorClear);
		m_ColorBuffer->Resource->SetName(L"ColorBuffer");

		m_NormalBuffer.reset();
		m_NormalBuffer = RenderTargetFactory::Create(device, srvAllocator, rtvAllocator, 1920, 1080, GBUFFER_FORMATS[GBUFFER_NORMAL], zeroClear);
		m_NormalBuffer->Resource->SetName(L"NormalBuffer");

		m_MaterialBuffer.reset();
		m_MaterialBuffer = RenderTargetFactory::Create(device, srvAllocator, rtvAllocator, 1920, 1080, GBUFFER_FORMATS[GBUFFER_MATERIAL], zeroClear);
		m_MaterialBuffer->Resource->SetName(L"MaterialBuffer");

		m_EmissionBuffer.reset();
		m_EmissionBuffer = RenderTargetFactory::Create(device, srvAllocator, rtvAllocator, 1920, 1080, GBUFFER_FORMATS[GBUFFER_EMISSION], zeroClear);
		m_EmissionBuffer->Resource->SetName(L"EmissionBuffer");

		CreateDepthTexture(device, srvAllocator);
	}

	void RenderTargetManager::InitGBuffers(ID3D12Device* device, DescriptorAllocator& srvAllocator, DescriptorAllocator& rtvAllocator)
	{
		CreateGBuffers(device, srvAllocator, rtvAllocator);

		// 描画側は RENDER_TARGET 状態を前提にする（RenderManager::ResolveDeferredLighting）ので、その状態で作る
		m_LightedColorBuffer = RenderTargetFactory::Create(device, srvAllocator, rtvAllocator, 1920, 1080, DXGI_FORMAT_R16G16B16A16_FLOAT, nullptr, 1, D3D12_RESOURCE_STATE_RENDER_TARGET);
		m_LightedColorBuffer->Resource->SetName(L"LightedColorBuffer");

        // R=1（最も奥）でクリアし、何も描かれていない所を影にしない。RenderManager::DrawGeometryBegin のクリア値と揃える
        FLOAT clearColor[4] = {1.0f, 1.0f, 0.0f, 1.0f};
		// カスケードアトラス（2x2グリッドに最大4カスケードを敷き詰める）
		m_ShadowMapBuffer = RenderTargetFactory::Create(device, srvAllocator, rtvAllocator, SHADOW_ATLAS_SIZE, SHADOW_ATLAS_SIZE, DXGI_FORMAT_R16G16B16A16_FLOAT, clearColor);
		m_ShadowMapBuffer->Resource->SetName(L"ShadowMapBuffer");

		// ブルーム用ミップピラミッド（半解像度から半分ずつ、MipUp/MipDown の 2 本）
		{
			unsigned int w = 1920 / 2;
			unsigned int h = 1080 / 2;
			m_BloomMipCount = 0;
			for (unsigned int i = 0; i < BLOOM_MAX_MIPS; ++i) {
				// 2px を切るとブラーのタップが意味を成さないので打ち切る
				if (w < 2 || h < 2) break;

				m_BloomMipDown[i] = RenderTargetFactory::Create(device, srvAllocator, rtvAllocator, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT);
				m_BloomMipUp[i]   = RenderTargetFactory::Create(device, srvAllocator, rtvAllocator, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT);

				wchar_t nameDown[32];
				wchar_t nameUp[32];
				swprintf_s(nameDown, L"BloomMipDown%u", i);
				swprintf_s(nameUp,   L"BloomMipUp%u",   i);
				m_BloomMipDown[i]->Resource->SetName(nameDown);
				m_BloomMipUp[i]->Resource->SetName(nameUp);

				++m_BloomMipCount;

				// 奇数解像度は切り捨てで縮む。テクセルサイズは必ず RENDER_TARGET::Size から引くこと
				w = (w > 1) ? (w / 2) : 1;
				h = (h > 1) ? (h / 2) : 1;
			}
		}

		m_PostProcessBuffer1 = RenderTargetFactory::Create(device, srvAllocator, rtvAllocator, 1920, 1080, DXGI_FORMAT_R16G16B16A16_FLOAT);
		m_PostProcessBuffer1->Resource->SetName(L"PostProcessBuffer1");
	}

	void RenderTargetManager::CreateBackBufferTargets(ID3D12Device* device, IDXGISwapChain3* swapChain)
	{
		for (UINT i = 0; i < 2; i++) {
			ComPtr<ID3D12Resource> backBuffer;
			HRESULT hr = swapChain->GetBuffer(i, IID_PPV_ARGS(&backBuffer));
			Log::ThrowIfFailed(hr, "GetBuffer of the swap chain failed");

			device->CreateRenderTargetView(backBuffer.Get(), nullptr, m_BackBufferHandle[i]);
			m_BackBuffer[i] = backBuffer;
		}
	}

	void RenderTargetManager::CreateDepthResource(ID3D12Device* device, unsigned int width, unsigned int height, ComPtr<ID3D12Resource>& outBuffer, D3D12_CPU_DESCRIPTOR_HANDLE dsvHandle)
	{
		D3D12_RESOURCE_DESC resourceDesc{};
		resourceDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
		resourceDesc.Width = width;
		resourceDesc.Height = height;
		resourceDesc.DepthOrArraySize = 1;
		resourceDesc.MipLevels = 1;
		resourceDesc.Format = DXGI_FORMAT_R32_TYPELESS;
		resourceDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
		resourceDesc.SampleDesc.Count = 1;
		resourceDesc.SampleDesc.Quality = 0;
		resourceDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

		D3D12_CLEAR_VALUE clearValue{};
		clearValue.Format = DXGI_FORMAT_D32_FLOAT;
		clearValue.DepthStencil.Depth = 1.0f;
		clearValue.DepthStencil.Stencil = 0;

		auto prop = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);

		HRESULT hr = device->CreateCommittedResource(&prop,
			D3D12_HEAP_FLAG_NONE,
			&resourceDesc,
			D3D12_RESOURCE_STATE_DEPTH_WRITE,
			&clearValue,
			IID_PPV_ARGS(&outBuffer));
		Log::ThrowIfFailed(hr, "CreateCommittedResource of the depth buffer failed");

		D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
		dsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
		dsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
		dsvDesc.Texture2D.MipSlice = 0;
		dsvDesc.Flags = D3D12_DSV_FLAG_NONE;

		device->CreateDepthStencilView(outBuffer.Get(), &dsvDesc, dsvHandle);
	}

	void RenderTargetManager::CreateDepthBuffer(ID3D12Device* device, unsigned int width, unsigned int height)
	{
		m_DepthBufferHandle = m_DepthBufferDescriptorHeap->GetCPUDescriptorHandleForHeapStart();
		CreateDepthResource(device, width, height, m_DepthBuffer, m_DepthBufferHandle);
		m_DepthBuffer->SetName(L"DepthBuffer");

		// ヒープ2番: 同じ深度の読み取り専用DSV
		// 半透明パスで、深度テストをしながら同じ深度をSRVとしても読むために使う（状態は DEPTH_READ | PIXEL_SHADER_RESOURCE）
		// 深度を作り直すとき（初期化・スワップチェーンのリサイズ）は必ずここを通るので、一緒に作り直される
		unsigned int increment = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
		m_ReadOnlyDepthBufferHandle = m_DepthBufferDescriptorHeap->GetCPUDescriptorHandleForHeapStart();
		m_ReadOnlyDepthBufferHandle.ptr += increment * 2;

		D3D12_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
		dsvDesc.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
		dsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
		dsvDesc.Texture2D.MipSlice = 0;
		dsvDesc.Flags = D3D12_DSV_FLAG_READ_ONLY_DEPTH; // D32_FLOAT はステンシルがないので READ_ONLY_STENCIL は不要
		device->CreateDepthStencilView(m_DepthBuffer.Get(), &dsvDesc, m_ReadOnlyDepthBufferHandle);
	}

	void RenderTargetManager::CreateDepthTexture(ID3D12Device* device, DescriptorAllocator& srvAllocator)
	{
		// 先に古いSRV番号を返す（呼び出し元はGPUの完了を待っている）
		m_DepthTexture.reset();

		auto depthTexture = std::make_unique<Types::RENDER_TARGET>();
		depthTexture->Resource = m_DepthBuffer;

		D3D12_RESOURCE_DESC desc = m_DepthBuffer->GetDesc();
		depthTexture->Size = Vector2((float)desc.Width, (float)desc.Height);

		depthTexture->SRVIndex = srvAllocator.Allocate();
		{
			// リソースは R32_TYPELESS（DSVは D32_FLOAT）なので、SRVは R32_FLOAT で読む
			D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
			srvDesc.Format = DXGI_FORMAT_R32_FLOAT;
			srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
			srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
			srvDesc.Texture2D.MipLevels = 1;
			device->CreateShaderResourceView(m_DepthBuffer.Get(), &srvDesc, srvAllocator.GetCPUHandle(depthTexture->SRVIndex));
		}
		depthTexture->SRVHandle = srvAllocator.GetGPUHandle(depthTexture->SRVIndex);
		// RTVは持たない（RTVIndex は INVALID のまま。デストラクタでRTVを解放しない）
		depthTexture->RTVHandle = {};

		m_DepthTexture = std::move(depthTexture);
	}

	void RenderTargetManager::CreateShadowDepthBuffer(ID3D12Device* device)
	{
		unsigned int increment = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
		m_ShadowDepthBufferHandle = m_DepthBufferDescriptorHeap->GetCPUDescriptorHandleForHeapStart();
		m_ShadowDepthBufferHandle.ptr += increment; // ヒープ1番: シャドウアトラス深度
		CreateDepthResource(device, SHADOW_ATLAS_SIZE, SHADOW_ATLAS_SIZE, m_ShadowDepthBuffer, m_ShadowDepthBufferHandle);
	}

	void RenderTargetManager::ResetBackBuffer()
	{
		if (m_BackBuffer[0]) {
			m_BackBuffer[0].Reset();
		}
		if (m_BackBuffer[1]) {
			m_BackBuffer[1].Reset();
		}
	}

	void RenderTargetManager::GetActiveTargetSize(unsigned int& width, unsigned int& height, int backBufferWidth, int backBufferHeight) const
	{
		if (m_CurrentTargetType == RenderTargetType::BACK_BUFFER) {
			width = backBufferWidth;
			height = backBufferHeight;
		}
		else {
			Types::RENDER_TARGET* target = (m_CurrentTargetType == RenderTargetType::GAME_VIEW) ? m_GameViewTarget.get() : m_SceneViewTarget.get();
			if (target && target->Resource) {
				D3D12_RESOURCE_DESC desc = target->Resource->GetDesc();
				width = static_cast<unsigned int>(desc.Width);
				height = static_cast<unsigned int>(desc.Height);
			}
			else {
				width = backBufferWidth;
				height = backBufferHeight;
			}
		}
	}

	void RenderTargetManager::Resize(unsigned int width, unsigned int height)
	{
		if (width == 0 || height == 0) {
			return;
		}
		m_SwapChainResizePending = true;
		m_SwapChainPendingWidth = width;
		m_SwapChainPendingHeight = height;
	}

	void RenderTargetManager::ResizeTarget(RenderTargetType type, unsigned int width, unsigned int height)
	{
		if (width == 0 || height == 0) return;

		if (type == RenderTargetType::GAME_VIEW) {
			m_GameViewResizePending = true;
			m_GameViewPendingWidth = width;
			m_GameViewPendingHeight = height;
		}
		else if (type == RenderTargetType::SCENE_VIEW) {
			m_SceneViewResizePending = true;
			m_SceneViewPendingWidth = width;
			m_SceneViewPendingHeight = height;
		}
	}

	void RenderTargetManager::ApplyPendingResizes(ID3D12Device* device, IDXGISwapChain3* swapChain, DescriptorAllocator& srvAllocator, DescriptorAllocator& rtvAllocator, int& backBufferWidth, int& backBufferHeight)
	{
		if (m_SwapChainResizePending) {
			m_BackBuffer[0].Reset();
			m_BackBuffer[1].Reset();
			m_DepthTexture.reset(); // 深度リソースへの参照を持っているので一緒に手放す
			m_DepthBuffer.Reset();

			DXGI_SWAP_CHAIN_DESC1 desc = {};
			HRESULT hr = swapChain->GetDesc1(&desc);
			Log::ThrowIfFailed(hr, "GetDesc1 of the swap chain failed");

			hr = swapChain->ResizeBuffers(0, m_SwapChainPendingWidth, m_SwapChainPendingHeight, desc.Format, desc.Flags);
			Log::ThrowIfFailed(hr, "ResizeBuffers failed");

			backBufferWidth = static_cast<int>(m_SwapChainPendingWidth);
			backBufferHeight = static_cast<int>(m_SwapChainPendingHeight);

			m_Viewport.TopLeftX = 0.0f;
			m_Viewport.TopLeftY = 0.0f;
			m_Viewport.Width = static_cast<FLOAT>(m_SwapChainPendingWidth);
			m_Viewport.Height = static_cast<FLOAT>(m_SwapChainPendingHeight);
			m_Viewport.MinDepth = 0.0f;
			m_Viewport.MaxDepth = 1.0f;

			m_ScissorRect.left = 0;
			m_ScissorRect.top = 0;
			m_ScissorRect.right = static_cast<LONG>(m_SwapChainPendingWidth);
			m_ScissorRect.bottom = static_cast<LONG>(m_SwapChainPendingHeight);

			CreateBackBufferTargets(device, swapChain);

			CreateDepthBuffer(device, 1920, 1080);

			CreateGBuffers(device, srvAllocator, rtvAllocator);

			m_LightedColorBuffer.reset();
			m_LightedColorBuffer = RenderTargetFactory::Create(device, srvAllocator, rtvAllocator, 1920, 1080, DXGI_FORMAT_R16G16B16A16_FLOAT, nullptr, 1, D3D12_RESOURCE_STATE_RENDER_TARGET);
			m_LightedColorBuffer->Resource->SetName(L"LightedColorBuffer");

			m_GameViewTarget.reset();
			m_GameViewTarget = RenderTargetFactory::Create(device, srvAllocator, rtvAllocator, m_SwapChainPendingWidth, m_SwapChainPendingHeight, DXGI_FORMAT_R16G16B16A16_FLOAT);
			m_GameViewTarget->Resource->SetName(L"GameViewTarget");

			m_SceneViewTarget.reset();
			m_SceneViewTarget = RenderTargetFactory::Create(device, srvAllocator, rtvAllocator, m_SwapChainPendingWidth, m_SwapChainPendingHeight, DXGI_FORMAT_R16G16B16A16_FLOAT);
			m_SceneViewTarget->Resource->SetName(L"SceneViewTarget");

			m_SwapChainResizePending = false;
			m_GameViewResizePending = false;
			m_SceneViewResizePending = false;
		}
		else {
			// ビューの作り直しに失敗したら（メモリ不足など）、元のサイズのまま続ける。
			// 新しいものを作れてから差し替える（呼び出し元が GPU の完了を待っているので、古いものはすぐ破棄してよい）
			auto resizeView = [&](std::unique_ptr<Types::RENDER_TARGET>& target, unsigned int width, unsigned int height, const wchar_t* name, const char* label) {
				try {
					auto newTarget = RenderTargetFactory::Create(device, srvAllocator, rtvAllocator, width, height, DXGI_FORMAT_R16G16B16A16_FLOAT);
					newTarget->Resource->SetName(name);
					target = std::move(newTarget);
				}
				catch (const std::exception& error) {
					Log::Write(Log::Level::Error, std::string("Failed to resize ") + label + " to " + std::to_string(width) + "x" + std::to_string(height) + ": " + error.what());
				}
			};

			if (m_GameViewResizePending) {
				resizeView(m_GameViewTarget, m_GameViewPendingWidth, m_GameViewPendingHeight, L"GameViewTarget", "GameView");
				m_GameViewResizePending = false;
			}

			if (m_SceneViewResizePending) {
				resizeView(m_SceneViewTarget, m_SceneViewPendingWidth, m_SceneViewPendingHeight, L"SceneViewTarget", "SceneView");
				m_SceneViewResizePending = false;
			}
		}
	}

}
