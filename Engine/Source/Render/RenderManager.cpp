#include "Engine/Source/Manager/Main.h"
#include "RenderManager.h"

#include "D3DX12.h"
#include "ShaderIncludeHandler.h"
#include "Engine/Source/Utility/DDSTextureLoader12.h"
#include "Engine/Source/Utility/Log.h"
#include "Engine/Source/Utility/ResourcePath.h"
#include "Engine/Source/Utility/FrameTime.h"
#include "Engine/Source/Utility/Profiler.h"
#include "dxgiformat.h"
#include <d3dcompiler.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <numeric>
#include <random>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <vector>
#pragma comment(lib, "d3dcompiler.lib")
using namespace DirectX;

using namespace EngineCore;
using namespace EngineCore::Render;


RenderManager* RenderManager::m_Instance = nullptr;




RenderManager::RenderManager(HWND hWnd)
{
	m_Instance = this;

	try {
		Init(hWnd);
	}
	catch (...) {
		// 構築に失敗するとデストラクタは呼ばれないので、破棄後のポインタを残さない
		m_Instance = nullptr;
		throw;
	}
}




RenderManager::~RenderManager()
{
	WaitGPU();
	m_GpuProfiler.Shutdown();
/*
#if defined(_DEBUG)
	//ReportLiveDeviceObjects
	{
		ComPtr<ID3D12DebugDevice> debugInterface;

		if (SUCCEEDED(m_Device->QueryInterface(IID_PPV_ARGS(&debugInterface))))
		{
			debugInterface->ReportLiveDeviceObjects(D3D12_RLDO_DETAIL | D3D12_RLDO_IGNORE_INTERNAL);
		}
	}
#endif
*/
}



//==================================================
// DirectX 12 Initialization
//==================================================

void RenderManager::Init(HWND hWnd)
{
    // Window and BackBuffer settings

	m_WindowMode = true;

	m_BackBufferWidth = 1280;
	m_BackBufferHeight = 720;



	m_WindowHandle = hWnd;
	m_Frame[0] = 0;
	m_Frame[1] = 0;
	m_FenceValue = 0;
	m_RTIndex = 0;




	HRESULT hr;



	m_GraphicsDevice.Init(m_WindowHandle, m_WindowMode, m_BackBufferWidth, m_BackBufferHeight);

	m_Factory = m_GraphicsDevice.GetFactory();
	m_Adapter = m_GraphicsDevice.GetAdapter();
	m_Device = m_GraphicsDevice.GetDevice();
	m_CommandQueue = m_GraphicsDevice.GetCommandQueue();
	m_Fence = m_GraphicsDevice.GetFence();
	m_FenceEvent = m_GraphicsDevice.GetFenceEvent();
	m_SwapChain = m_GraphicsDevice.GetSwapChain();
	m_GraphicsCommandList = m_GraphicsDevice.GetGraphicsCommandList();
	m_GraphicsCommandAllocator[0] = m_GraphicsDevice.GetCommandAllocator(0);
	m_GraphicsCommandAllocator[1] = m_GraphicsDevice.GetCommandAllocator(1);
	// CreateCommandList は記録可能（オープン）状態で返る
	m_IsCommandListOpen = true;

	m_RTIndex = m_SwapChain->GetCurrentBackBufferIndex();





	m_RenderTargetManager.InitBackBufferAndDepth(m_Device.Get(), m_SwapChain.Get(), m_BackBufferWidth, m_BackBufferHeight);






	// ShaderVisibleDescriptorHeap
	{
		// 汎用プールは予約領域(MATERIAL_BLOCK_REGION_BASE)の手前まで
		m_SRVAllocator.Init(m_Device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, SRV_DESCRIPTOR_MAX, MATERIAL_BLOCK_REGION_BASE, true);

		// マテリアルブロック専用領域を8枠刻みでブロックプールへ
		for (unsigned int b = 0; b < MATERIAL_BLOCK_MAX; b++)
			m_MaterialBlockPool.push_back(MATERIAL_BLOCK_REGION_BASE + b * MATERIAL_TEX_SLOTS);
	}

	{
		m_RTVAllocator.Init(m_Device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_RTV, RTV_DESCRIPTOR_MAX, RTV_DESCRIPTOR_MAX, false);
	}




	// ConstantBuffer
	m_ConstantBufferRing.Init(m_Device.Get(), m_SRVAllocator);





	// RootSignature
	{

		D3D12_ROOT_PARAMETER		rootParameters[17]{};
		D3D12_DESCRIPTOR_RANGE		range[17]{};


		// ConstantBuffer
		for (unsigned int i = 0; i < 4; i++)
		{
			range[i].NumDescriptors = 1;
			range[i].BaseShaderRegister = i;
			range[i].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_CBV;
			range[i].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

			rootParameters[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
			rootParameters[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
			rootParameters[i].DescriptorTable.NumDescriptorRanges = 1;
			rootParameters[i].DescriptorTable.pDescriptorRanges = &range[i];
		}


		// SRV
		for (unsigned int i = 4; i < 12; i++)
		{
			range[i].NumDescriptors = 1;
			range[i].BaseShaderRegister = i - 4;
			range[i].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
			range[i].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

			rootParameters[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
			rootParameters[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
			rootParameters[i].DescriptorTable.NumDescriptorRanges = 1;
			rootParameters[i].DescriptorTable.pDescriptorRanges = &range[i];
		}


		// MaterialTexture (register space1, t0..t7 を1つの連続テーブルとして)
		{
			unsigned int i = MATERIAL_TEX_ROOT_PARAM; // = 12
			range[i].NumDescriptors = MATERIAL_TEX_SLOTS; // 8
			range[i].BaseShaderRegister = 0;
			range[i].RegisterSpace = 1;                   // ← space1
			range[i].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
			range[i].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

			rootParameters[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
			rootParameters[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
			rootParameters[i].DescriptorTable.NumDescriptorRanges = 1;
			rootParameters[i].DescriptorTable.pDescriptorRanges = &range[i];
		}


		// FrameConstantBuffer (b4)。既存の番号をずらさないよう末尾に置く（CONSTANT_TYPE::FRAME = 13）
		{
			unsigned int i = (unsigned int)CONSTANT_TYPE::FRAME;
			range[i].NumDescriptors = 1;
			range[i].BaseShaderRegister = 4;
			range[i].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_CBV;
			range[i].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

			rootParameters[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
			rootParameters[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
			rootParameters[i].DescriptorTable.NumDescriptorRanges = 1;
			rootParameters[i].DescriptorTable.pDescriptorRanges = &range[i];
		}
		static_assert((unsigned int)CONSTANT_TYPE::FRAME == MATERIAL_TEX_ROOT_PARAM + 1, "FRAME はルートパラメータの末尾に置く");


		// 3D ノイズ (t8)。FRAME の次に置く（TEXTURE_TYPE::NOISE_3D = 14）
		{
			unsigned int i = (unsigned int)TEXTURE_TYPE::NOISE_3D;
			range[i].NumDescriptors = 1;
			range[i].BaseShaderRegister = 8;
			range[i].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
			range[i].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

			rootParameters[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
			rootParameters[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
			rootParameters[i].DescriptorTable.NumDescriptorRanges = 1;
			rootParameters[i].DescriptorTable.pDescriptorRanges = &range[i];
		}
		static_assert((unsigned int)TEXTURE_TYPE::NOISE_3D == (unsigned int)CONSTANT_TYPE::FRAME + 1, "NOISE_3D は FRAME の次に置く");


		// MeshField 用ハイトマップ (t9)。VS/PS 両方から参照するため VISIBILITY_ALL（TEXTURE_TYPE::FIELD_HEIGHT = 15）
		{
			unsigned int i = (unsigned int)TEXTURE_TYPE::FIELD_HEIGHT;
			range[i].NumDescriptors = 1;
			range[i].BaseShaderRegister = 9;
			range[i].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
			range[i].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

			rootParameters[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
			rootParameters[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
			rootParameters[i].DescriptorTable.NumDescriptorRanges = 1;
			rootParameters[i].DescriptorTable.pDescriptorRanges = &range[i];
		}
		static_assert((unsigned int)TEXTURE_TYPE::FIELD_HEIGHT == (unsigned int)TEXTURE_TYPE::NOISE_3D + 1, "FIELD_HEIGHT は NOISE_3D の次に置く");


		// MeshField 用ローカル法線マップ (t10)。PS から参照するため VISIBILITY_PIXEL（TEXTURE_TYPE::FIELD_NORMAL = 16）
		{
			unsigned int i = (unsigned int)TEXTURE_TYPE::FIELD_NORMAL;
			range[i].NumDescriptors = 1;
			range[i].BaseShaderRegister = 10;
			range[i].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
			range[i].OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

			rootParameters[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
			rootParameters[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
			rootParameters[i].DescriptorTable.NumDescriptorRanges = 1;
			rootParameters[i].DescriptorTable.pDescriptorRanges = &range[i];
		}
		static_assert((unsigned int)TEXTURE_TYPE::FIELD_NORMAL == (unsigned int)TEXTURE_TYPE::FIELD_HEIGHT + 1, "FIELD_NORMAL は FIELD_HEIGHT の次に置く");
		static_assert((unsigned int)TEXTURE_TYPE::FIELD_NORMAL + 1 == 17, "rootParameters の要素数と合わせる");


		// StaticSampler
		D3D12_STATIC_SAMPLER_DESC	samplerDesc[2]{};
		//samplerDesc[0].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
		samplerDesc[0].Filter = D3D12_FILTER_ANISOTROPIC;
		samplerDesc[0].AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
		samplerDesc[0].AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
		samplerDesc[0].AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
		samplerDesc[0].MipLODBias = 0.0f;
		samplerDesc[0].MaxAnisotropy = 4;
		samplerDesc[0].ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
		samplerDesc[0].BorderColor = D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
		samplerDesc[0].MinLOD = 0.0f;
		samplerDesc[0].MaxLOD = D3D12_FLOAT32_MAX;
		samplerDesc[0].ShaderRegister = 0;
		samplerDesc[0].RegisterSpace = 0;
		samplerDesc[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

		samplerDesc[1].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
		samplerDesc[1].AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
		samplerDesc[1].AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
		samplerDesc[1].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
		samplerDesc[1].MipLODBias = 0.0f;
		samplerDesc[1].MaxAnisotropy = 16;
		samplerDesc[1].ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
		samplerDesc[1].BorderColor = D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
		samplerDesc[1].MinLOD = 0.0f;
		samplerDesc[1].MaxLOD = D3D12_FLOAT32_MAX;
		samplerDesc[1].ShaderRegister = 1;
		samplerDesc[1].RegisterSpace = 0;
		samplerDesc[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;



		D3D12_ROOT_SIGNATURE_DESC	rootSignatureDesc{};
		rootSignatureDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
		rootSignatureDesc.NumParameters = _countof(rootParameters);
		rootSignatureDesc.pParameters = rootParameters;
		rootSignatureDesc.NumStaticSamplers = 2;
		rootSignatureDesc.pStaticSamplers = samplerDesc;


		HRESULT hr;
		ComPtr<ID3DBlob> blob{};
		hr = D3D12SerializeRootSignature(&rootSignatureDesc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, nullptr);
		Log::ThrowIfFailed(hr, "D3D12SerializeRootSignature failed");

		hr = m_Device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&m_RootSignature));
		Log::ThrowIfFailed(hr, "CreateRootSignature failed");
	}





	// VertexBuffer
	{
		m_VertexBuffer = CreateVertexBuffer(sizeof(VERTEX), 4);
		if (!m_VertexBuffer) {
			throw std::runtime_error("Failed to create the screen vertex buffer");
		}

		// Map
		VERTEX* buffer{};
		hr = m_VertexBuffer->Resource->Map(0, nullptr, (void**)&buffer);
		Log::ThrowIfFailed(hr, "Map of the screen vertex buffer failed");

		buffer[0].Position = Vector3(-1.0f,  1.0f,  0.0f);
		buffer[1].Position = Vector3(1.0f,  1.0f, 0.0f);
		buffer[2].Position = Vector3(-1.0f,  -1.0f, 0.0f);
		buffer[3].Position = Vector3(1.0f,  -1.0f, 0.0f);

		buffer[0].Color = Vector4(1.0f,  1.0f,  1.0f, 1.0f);
		buffer[1].Color = Vector4(1.0f,  1.0f,  1.0f, 1.0f);
		buffer[2].Color = Vector4(1.0f,  1.0f,  1.0f, 1.0f);
		buffer[3].Color = Vector4(1.0f,  1.0f,  1.0f, 1.0f);

		buffer[0].Normal = Vector3(0.0f, 1.0f, 0.0f);
		buffer[1].Normal = Vector3(0.0f, 1.0f, 0.0f);
		buffer[2].Normal = Vector3(0.0f, 1.0f, 0.0f);
		buffer[3].Normal = Vector3(0.0f, 1.0f, 0.0f);

		buffer[0].TexCoord = Vector2(0.0f, 0.0f);
		buffer[1].TexCoord = Vector2(1.0f, 0.0f);
		buffer[2].TexCoord = Vector2(0.0f, 1.0f);
		buffer[3].TexCoord = Vector2(1.0f, 1.0f);

		m_VertexBuffer->Resource->Unmap(0, nullptr);
	}

	// PipelineState（エンジン内部パス用のみ。マテリアル用は GetOrCreatePipeline で初回要求時に作る）
	{
		DXGI_FORMAT RTVFormats[] = { DXGI_FORMAT_R16G16B16A16_FLOAT };

		m_PipelineState["Screen"] = CreatePipeline(EngineCore::ResourcePath::Shader("Screen.hlsl").c_str(), RTVFormats, _countof(RTVFormats), RenderPassType::PostProcess);

	}

	// Screen と同じシェーダーで、バックバッファ（スワップチェーンの形式）へ描く版。製品 exe が GameView をそのまま表示するのに使う
	{
		DXGI_FORMAT RTVFormats[] = { DXGI_FORMAT_R8G8B8A8_UNORM };

		m_PipelineState["ScreenToBackBuffer"] = CreatePipeline(EngineCore::ResourcePath::Shader("Screen.hlsl").c_str(), RTVFormats, _countof(RTVFormats), RenderPassType::PostProcess);
	}


	{
		DXGI_FORMAT RTVFormats[] = { DXGI_FORMAT_R16G16B16A16_FLOAT };
		m_PipelineState["Deferred"] = CreatePipeline(EngineCore::ResourcePath::Shader("Deferred.hlsl").c_str(), RTVFormats, _countof(RTVFormats), RenderPassType::PostProcess);
	}

	{
        DXGI_FORMAT RTVFormats[] = {DXGI_FORMAT_R16G16B16A16_FLOAT};
		// 深度テスト必須（PostProcessだとDepthEnable=FALSEになり、描画順で深度が上書きされる）
		m_PipelineState["Shadow"] = CreatePipeline(EngineCore::ResourcePath::Shader("Shadow.hlsl").c_str(), RTVFormats, _countof(RTVFormats), RenderPassType::DeferredOpaque);
	}

	{
		DXGI_FORMAT RTVFormats[] = { DXGI_FORMAT_R16G16B16A16_FLOAT };
		m_PipelineState["PostProcess"] = CreatePipeline(EngineCore::ResourcePath::Shader("PostProcess.hlsl").c_str(), RTVFormats, _countof(RTVFormats), RenderPassType::PostProcess);
	}

	// Bloom : 1ファイル5エントリポイント。エントリ名だけ変えて PSO を作り分ける。
	{
		DXGI_FORMAT RTVFormats[] = { DXGI_FORMAT_R16G16B16A16_FLOAT };
		const std::string bloomShader = EngineCore::ResourcePath::Shader("Bloom.hlsl");

		m_PipelineState["BloomPrefilter"] = CreatePipeline(bloomShader.c_str(), RTVFormats, _countof(RTVFormats), RenderPassType::PostProcess, "vtx", "pixPrefilter");
		m_PipelineState["BloomBlurH"]     = CreatePipeline(bloomShader.c_str(), RTVFormats, _countof(RTVFormats), RenderPassType::PostProcess, "vtx", "pixBlurH");
		m_PipelineState["BloomBlurV"]     = CreatePipeline(bloomShader.c_str(), RTVFormats, _countof(RTVFormats), RenderPassType::PostProcess, "vtx", "pixBlurV");
		m_PipelineState["BloomUpsample"]  = CreatePipeline(bloomShader.c_str(), RTVFormats, _countof(RTVFormats), RenderPassType::PostProcess, "vtx", "pixUpsample");
		m_PipelineState["BloomComposite"] = CreatePipeline(bloomShader.c_str(), RTVFormats, _countof(RTVFormats), RenderPassType::PostProcess, "vtx", "pixComposite");
	}

	// SkyCloud : 空の雲層の事前ノイズ生成（RGBA8）＋半解像度レイマーチ（MRT: RGBA16F + RG32F）＋時間蓄積＋合成
	{
		DXGI_FORMAT noiseFormats[] = { DXGI_FORMAT_R8G8B8A8_UNORM };
		const std::string noiseShader = EngineCore::ResourcePath::Shader("SkyCloudNoise.hlsl");
		m_PipelineState["SkyCloudNoiseShape"]   = CreatePipeline(noiseShader.c_str(), noiseFormats, _countof(noiseFormats), RenderPassType::PostProcess, "vtx", "pixShape");
		m_PipelineState["SkyCloudNoiseDetail"]  = CreatePipeline(noiseShader.c_str(), noiseFormats, _countof(noiseFormats), RenderPassType::PostProcess, "vtx", "pixDetail");
		m_PipelineState["SkyCloudNoiseWeather"] = CreatePipeline(noiseShader.c_str(), noiseFormats, _countof(noiseFormats), RenderPassType::PostProcess, "vtx", "pixWeather");

		DXGI_FORMAT raymarchFormats[] = { DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R32G32_FLOAT };
		const std::string cloudShader = EngineCore::ResourcePath::Shader("SkyCloud.hlsl");
		m_PipelineState["SkyCloudRaymarch"] = CreatePipeline(cloudShader.c_str(), raymarchFormats, _countof(raymarchFormats), RenderPassType::PostProcess, "vtx", "pix");

		DXGI_FORMAT hdrFormats[] = { DXGI_FORMAT_R16G16B16A16_FLOAT };
		const std::string temporalShader  = EngineCore::ResourcePath::Shader("SkyCloudTemporal.hlsl");
		const std::string compositeShader = EngineCore::ResourcePath::Shader("SkyCloudComposite.hlsl");
		m_PipelineState["SkyCloudTemporal"]  = CreatePipeline(temporalShader.c_str(),  hdrFormats, _countof(hdrFormats), RenderPassType::PostProcess, "vtx", "pix");
		m_PipelineState["SkyCloudComposite"] = CreatePipeline(compositeShader.c_str(), hdrFormats, _countof(hdrFormats), RenderPassType::PostProcess, "vtx", "pix");
	}

	// FieldBake : MeshField 用ハイトマップ(R32F)・法線マップ(RGBA8)・縮小 min/max(RG32F) の GPU ベイク用 PSO
	{
		const std::string fieldBakeShader = EngineCore::ResourcePath::Shader("FieldBake.hlsl");
		DXGI_FORMAT heightFormats[] = { DXGI_FORMAT_R32_FLOAT };
		DXGI_FORMAT normalFormats[] = { DXGI_FORMAT_R8G8B8A8_UNORM };
		DXGI_FORMAT minMaxFormats[] = { DXGI_FORMAT_R32G32_FLOAT };

		m_PipelineState["FieldBakeHeight"]      = CreatePipeline(fieldBakeShader.c_str(), heightFormats, _countof(heightFormats), RenderPassType::PostProcess, "vtx", "pixHeight");
		m_PipelineState["FieldBakeNormal"]      = CreatePipeline(fieldBakeShader.c_str(), normalFormats, _countof(normalFormats), RenderPassType::PostProcess, "vtx", "pixNormal");
		m_PipelineState["FieldBakeMinMaxMid"]   = CreatePipeline(fieldBakeShader.c_str(), minMaxFormats, _countof(minMaxFormats), RenderPassType::PostProcess, "vtx", "pixMinMaxMid");
		m_PipelineState["FieldBakeMinMaxFinal"] = CreatePipeline(fieldBakeShader.c_str(), minMaxFormats, _countof(minMaxFormats), RenderPassType::PostProcess, "vtx", "pixMinMaxFinal");
	}

	// 製品はログウィンドウがなく、GameView をこの PSO でしか表示できない。作れなければ何も映らないので終了する
	if (EngineCore::ResourcePath::GetLayout() == EngineCore::ResourcePath::Layout::Distribution && !m_PipelineState["ScreenToBackBuffer"]) {
		throw std::runtime_error("Failed to create the ScreenToBackBuffer pipeline (Screen.hlsl)");
	}

	m_RenderTargetManager.InitGBuffers(m_Device.Get(), m_SRVAllocator, m_RTVAllocator);

	m_EnvTexture = LoadTexture(EngineCore::ResourcePath::Asset("charolettenbrunn_park_2k.dds").c_str());
}






//==================================================
// Wait for GPU completion
//==================================================

void RenderManager::WaitGPU()
{
	m_FenceValue++;

	m_CommandQueue->Signal(m_Fence.Get(), m_FenceValue);

	m_Fence->SetEventOnCompletion(m_FenceValue, m_FenceEvent);
	WaitForSingleObjectEx(m_FenceEvent, INFINITE, FALSE);
}









//==================================================
// Begin drawing
//==================================================


void RenderManager::DrawGeometryBegin() {
    // Descriptor heaps
    ID3D12DescriptorHeap *dh[] = {m_SRVAllocator.GetHeap()};
    m_GraphicsCommandList->SetDescriptorHeaps(_countof(dh), dh);

	// Root signature
    m_GraphicsCommandList->SetGraphicsRootSignature(m_RootSignature.Get());

	// フレーム単位の定数（b4）。ルートシグネチャを設定し直すとバインドが消えるので、パスごとにここで書く
	{
		FRAME_CONSTANT frameConstant{};
		frameConstant.Time = static_cast<float>(Time::GetTime());
		frameConstant.DeltaTime = Time::GetDeltaTime();
		frameConstant.FrameIndex = static_cast<unsigned int>(Time::GetFrameCount());
		frameConstant.ScreenSize[0] = 1920.0f;
		frameConstant.ScreenSize[1] = 1080.0f;
		frameConstant.InvScreenSize[0] = 1.0f / 1920.0f;
		frameConstant.InvScreenSize[1] = 1.0f / 1080.0f;
		SetConstant(CONSTANT_TYPE::FRAME, &frameConstant, sizeof(frameConstant));
	}

	// マテリアルテクスチャ（space1）の初期化を保証（初回のみ実行）
	EnsureMaterialTextureSetup();

	// コマンドリスト未オープン時に積まれた静的 VB/IB の転送を、描画前に一括記録する
	FlushPendingBufferUploads();

	// 完了済みのハイトマップ min/max リードバックがあれば CPU キャッシュへ反映する
	PollFieldBakeReadbacks();

	// 保留中の MeshField GPU ベイクがあれば、メインパスの RTV/Viewport 設定前に実行する
	ExecutePendingFieldBakes();

	// 3D ノイズ（t8）。ルートシグネチャを設定し直すとバインドが消えるので、b4 と同じくパスごとにここでバインドする
	if (m_NoiseTexture3D) {
		SetTexture(TEXTURE_TYPE::NOISE_3D, m_NoiseTexture3D.get());
	}

	// MeshField 用ベイク済みハイトマップ（t9）・法線マップ（t10）。既定として直近アクティブサイズまたはダミーをバインドする
	// （個別の MeshField 描画時は MeshRenderer 側から BindBakedFieldTextures で対応サイズを再バインドする）
	if (m_FieldBakeLastActiveKey != 0) {
		auto it = m_FieldBakeCache.find(m_FieldBakeLastActiveKey);
		if (it != m_FieldBakeCache.end()) {
			BindBakedFieldTextures(it->second.numVertexX, it->second.numVertexY, it->second.params);
		} else {
			BindBakedFieldTextures(0, 0);
		}
	} else {
		BindBakedFieldTextures(0, 0);
	}

	// 定数バッファリングのリセットはここでは行わない。
	// 1フレームに複数パス（シャドウ→GameView→SceneView→BackBuffer）が
	// 同じコマンドリストへ記録され、GPU実行はFrameEnd後のため、
	// パスごとにリセットすると後のパスが前のパスの定数を上書きしてしまう。
	// リセットはFrameEndでフェンス通過後に1回だけ行う。

	if (m_RenderTargetManager.GetCurrentTarget() == RENDER_TARGET_TYPE::BACK_BUFFER) {
		D3D12_VIEWPORT viewport = m_RenderTargetManager.GetViewport();
		D3D12_RECT scissorRect = m_RenderTargetManager.GetScissorRect();
		m_GraphicsCommandList->RSSetViewports(1, &viewport);
		m_GraphicsCommandList->RSSetScissorRects(1, &scissorRect);

		// Transition back buffer: PRESENT -> RENDER_TARGET
		{
			auto trans = CD3DX12_RESOURCE_BARRIER::Transition(
				m_RenderTargetManager.GetBackBufferResource(m_RTIndex),
				D3D12_RESOURCE_STATE_PRESENT,
				D3D12_RESOURCE_STATE_RENDER_TARGET);
			m_GraphicsCommandList->ResourceBarrier(1, &trans);
		}

		D3D12_CPU_DESCRIPTOR_HANDLE backBufferHandle = m_RenderTargetManager.GetBackBufferHandle(m_RTIndex);
		D3D12_CPU_DESCRIPTOR_HANDLE depthBufferHandle = m_RenderTargetManager.GetDepthBufferHandle();
		m_GraphicsCommandList->OMSetRenderTargets(1, &backBufferHandle, TRUE, &depthBufferHandle);

		FLOAT clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		m_GraphicsCommandList->ClearRenderTargetView(backBufferHandle, clearColor, 0, nullptr);
		m_GraphicsCommandList->ClearDepthStencilView(depthBufferHandle, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

    } else if (m_RenderTargetManager.GetCurrentTarget() == RENDER_TARGET_TYPE::SHADOW_BUFFER) {
        RENDER_TARGET *shadowMapBuffer =
            m_RenderTargetManager.GetShadowMapBuffer();

        // シャドウアトラス専用の深度バッファ（メイン深度は1920x1080でアトラスに足りない）
        D3D12_CPU_DESCRIPTOR_HANDLE depthBufferHandle =
            m_RenderTargetManager.GetShadowDepthBufferHandle();

        // クリア用にアトラス全面のビューポート/シザーを設定
        // （カスケードごとの枠は BeginShadowCascade で改めて設定する）
        const float atlasSize = (float)RenderTargetManager::SHADOW_ATLAS_SIZE;
        D3D12_VIEWPORT atlasViewport{};
        atlasViewport.TopLeftX = 0.0f;
        atlasViewport.TopLeftY = 0.0f;
        atlasViewport.Width = atlasSize;
        atlasViewport.Height = atlasSize;
        atlasViewport.MinDepth = 0.0f;
        atlasViewport.MaxDepth = 1.0f;

        D3D12_RECT atlasScissor{};
        atlasScissor.left = 0;
        atlasScissor.top = 0;
        atlasScissor.right = (LONG)RenderTargetManager::SHADOW_ATLAS_SIZE;
        atlasScissor.bottom = (LONG)RenderTargetManager::SHADOW_ATLAS_SIZE;

        m_GraphicsCommandList->RSSetViewports(1, &atlasViewport);
        m_GraphicsCommandList->RSSetScissorRects(1, &atlasScissor);

        // Transition G-Buffer: PIXEL_SHADER_RESOURCE -> RENDER_TARGET
        {
            D3D12_RESOURCE_BARRIER barriers[1];
            barriers[0] = CD3DX12_RESOURCE_BARRIER::Transition(
                shadowMapBuffer->Resource.Get(),
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                D3D12_RESOURCE_STATE_RENDER_TARGET);
            m_GraphicsCommandList->ResourceBarrier(1, barriers);
        }

        D3D12_CPU_DESCRIPTOR_HANDLE renderTargets[] = {
            shadowMapBuffer->RTVHandle};
        m_GraphicsCommandList->OMSetRenderTargets(
            _countof(renderTargets), renderTargets, false, &depthBufferHandle);

        // R はライト空間の深度（0..1）。何も描かれていない所は「最も奥（=光が当たる）」にするため 1 でクリアする。
        // G=1 は Graphics Debug Window で「未書き込み」を見分けるための印（書き込まれた所は G=0）。
        // RenderTargetManager::InitGBuffers の最適化クリア値と同じ値にすること
        FLOAT clearColor[4] = {1.0f, 1.0f, 0.0f, 1.0f};
        m_GraphicsCommandList->ClearRenderTargetView(shadowMapBuffer->RTVHandle, clearColor, 0, nullptr);

        m_GraphicsCommandList->ClearDepthStencilView(
            depthBufferHandle, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

		m_IsShadowPass = true;
		BeginGpuScope("ShadowPass");
	}
	else {
		RENDER_TARGET* colorBuffer = m_RenderTargetManager.GetColorBuffer();
		RENDER_TARGET* normalBuffer = m_RenderTargetManager.GetNormalBuffer();
		RENDER_TARGET* materialBuffer = m_RenderTargetManager.GetMaterialBuffer();
		RENDER_TARGET* emissionBuffer = m_RenderTargetManager.GetEmissionBuffer();
		D3D12_CPU_DESCRIPTOR_HANDLE depthBufferHandle = m_RenderTargetManager.GetDepthBufferHandle();

		// Set G-Buffer pass viewports and scissors to fixed 1920x1080 size
		D3D12_VIEWPORT gbufferViewport{};
		gbufferViewport.TopLeftX = 0.0f;
		gbufferViewport.TopLeftY = 0.0f;
		gbufferViewport.Width = 1920.0f;
		gbufferViewport.Height = 1080.0f;
		gbufferViewport.MinDepth = 0.0f;
		gbufferViewport.MaxDepth = 1.0f;

		D3D12_RECT gbufferScissor{};
		gbufferScissor.left = 0;
		gbufferScissor.top = 0;
		gbufferScissor.right = 1920;
		gbufferScissor.bottom = 1080;

		m_GraphicsCommandList->RSSetViewports(1, &gbufferViewport);
		m_GraphicsCommandList->RSSetScissorRects(1, &gbufferScissor);

		// Resource barriers for G-Buffer transition
		// Transition G-Buffer: PIXEL_SHADER_RESOURCE -> RENDER_TARGET
		{
			D3D12_RESOURCE_BARRIER barriers[4];
			barriers[0] = CD3DX12_RESOURCE_BARRIER::Transition(
				colorBuffer->Resource.Get(),
				D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
				D3D12_RESOURCE_STATE_RENDER_TARGET);
			barriers[1] = CD3DX12_RESOURCE_BARRIER::Transition(
				normalBuffer->Resource.Get(),
				D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
				D3D12_RESOURCE_STATE_RENDER_TARGET);
			barriers[2] = CD3DX12_RESOURCE_BARRIER::Transition(
				materialBuffer->Resource.Get(),
				D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
				D3D12_RESOURCE_STATE_RENDER_TARGET);
			barriers[3] = CD3DX12_RESOURCE_BARRIER::Transition(
				emissionBuffer->Resource.Get(),
				D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
				D3D12_RESOURCE_STATE_RENDER_TARGET);
			m_GraphicsCommandList->ResourceBarrier(4, barriers);
		}

		D3D12_CPU_DESCRIPTOR_HANDLE renderTargets[] =
		{
			colorBuffer->RTVHandle,
			normalBuffer->RTVHandle,
			materialBuffer->RTVHandle,
			emissionBuffer->RTVHandle
		};
		m_GraphicsCommandList->OMSetRenderTargets(_countof(renderTargets), renderTargets, false, &depthBufferHandle);

		FLOAT clearColor[4] = { 0.0f, 1.0f, 0.0f, 1.0f };
		FLOAT clearNormal[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
		m_GraphicsCommandList->ClearRenderTargetView(colorBuffer->RTVHandle, clearColor, 0, nullptr);
		m_GraphicsCommandList->ClearRenderTargetView(normalBuffer->RTVHandle, clearNormal, 0, nullptr);
		m_GraphicsCommandList->ClearRenderTargetView(materialBuffer->RTVHandle, clearNormal, 0, nullptr);
		m_GraphicsCommandList->ClearRenderTargetView(emissionBuffer->RTVHandle, clearNormal, 0, nullptr);
		m_GraphicsCommandList->ClearDepthStencilView(depthBufferHandle, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
	}
}

// カスケードの枠（アトラス2x2グリッドのcascadeIndex番）へ描画先を切り替える。
// DrawGeometryBegin(SHADOW_BUFFER)の後、カスケードごとに呼ぶ。
void RenderManager::BeginShadowCascade(unsigned int cascadeIndex)
{
	m_CurrentShadowCascade = cascadeIndex;

	RENDER_TARGET* shadowMapBuffer = m_RenderTargetManager.GetShadowMapBuffer();
	D3D12_CPU_DESCRIPTOR_HANDLE shadowDepthHandle = m_RenderTargetManager.GetShadowDepthBufferHandle();

	// DrawObjects中にRTVが差し替わる可能性があるので、カスケードごとに再バインドする
	m_GraphicsCommandList->OMSetRenderTargets(1, &shadowMapBuffer->RTVHandle, FALSE, &shadowDepthHandle);

	// 2x2グリッドの cascadeIndex 枠へビューポートを移す
	const float tile = (float)RenderTargetManager::SHADOW_CASCADE_TILE;
	D3D12_VIEWPORT viewport{};
	viewport.TopLeftX = (cascadeIndex % 2) * tile;
	viewport.TopLeftY = (cascadeIndex / 2) * tile;
	viewport.Width = tile;
	viewport.Height = tile;
	viewport.MinDepth = 0.0f;
	viewport.MaxDepth = 1.0f;

	D3D12_RECT scissor{};
	scissor.left   = (LONG)viewport.TopLeftX;
	scissor.top    = (LONG)viewport.TopLeftY;
	scissor.right  = (LONG)(viewport.TopLeftX + tile);
	scissor.bottom = (LONG)(viewport.TopLeftY + tile);

	m_GraphicsCommandList->RSSetViewports(1, &viewport);
	m_GraphicsCommandList->RSSetScissorRects(1, &scissor);
}

//==================================================
// End drawing
//==================================================

void RenderManager::DrawEnd()
{
	if (m_RenderTargetManager.GetCurrentTarget() == RENDER_TARGET_TYPE::BACK_BUFFER) {
		// BackBuffer path: the caller (e.g. the editor UI) keeps rendering onto it, so we do nothing here.
    } else if (m_RenderTargetManager.GetCurrentTarget() ==
               RENDER_TARGET_TYPE::SHADOW_BUFFER) {
        // Transition back buffer: PRESENT -> PIXEL_SHADER_RESOURCE
        {
            auto trans = CD3DX12_RESOURCE_BARRIER::Transition(
                GetShadowMapBuffer()->Resource.Get(),
                D3D12_RESOURCE_STATE_RENDER_TARGET,
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE
                );
            m_GraphicsCommandList->ResourceBarrier(1, &trans);
        }

		m_IsShadowPass = false;
		EndGpuScope();
    }
	else {
		RENDER_TARGET* lightedColorBuffer = m_RenderTargetManager.GetLightedColorBuffer();
		RENDER_TARGET* target = (m_RenderTargetManager.GetCurrentTarget() == RENDER_TARGET_TYPE::GAME_VIEW) ? m_RenderTargetManager.GetGameViewTarget() : m_RenderTargetManager.GetSceneViewTarget();
		if (target) {
			PROFILE_CPU_SCOPE("BlitToViewTarget");
			BeginGpuScope("BlitToTarget");
			// 1) Transition m_LightedColorBuffer: RENDER_TARGET -> PIXEL_SHADER_RESOURCE
			{
				auto trans = CD3DX12_RESOURCE_BARRIER::Transition(
					lightedColorBuffer->Resource.Get(),
					D3D12_RESOURCE_STATE_RENDER_TARGET,
					D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
				m_GraphicsCommandList->ResourceBarrier(1, &trans);
			}

			// 2) Transition target: PIXEL_SHADER_RESOURCE -> RENDER_TARGET
			{
				auto trans = CD3DX12_RESOURCE_BARRIER::Transition(
					target->Resource.Get(),
					D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
					D3D12_RESOURCE_STATE_RENDER_TARGET);
				m_GraphicsCommandList->ResourceBarrier(1, &trans);
			}

			// 3) Set target RTV and clear it
			m_GraphicsCommandList->OMSetRenderTargets(1, &target->RTVHandle, TRUE, nullptr);

			FLOAT clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
			m_GraphicsCommandList->ClearRenderTargetView(target->RTVHandle, clearColor, 0, nullptr);

			// 4) Set dynamic viewport for aspect ratio / scale copy
			D3D12_VIEWPORT targetViewport = m_RenderTargetManager.GetViewport();
			D3D12_RECT targetScissorRect = m_RenderTargetManager.GetScissorRect();
			if (target->Resource) {
				D3D12_RESOURCE_DESC desc = target->Resource->GetDesc();
				targetViewport.Width = static_cast<FLOAT>(desc.Width);
				targetViewport.Height = static_cast<FLOAT>(desc.Height);
				targetScissorRect.right = static_cast<LONG>(desc.Width);
				targetScissorRect.bottom = static_cast<LONG>(desc.Height);
			}
			m_GraphicsCommandList->RSSetViewports(1, &targetViewport);
			m_GraphicsCommandList->RSSetScissorRects(1, &targetScissorRect);

			// 5) Render screen copy with scaling (1920x1080 lighted buffer -> target resolution)
			// PSO がなければ黒くクリアしたまま（シェーダーの失敗はログに記録済み）
			RENDER_TARGET* sourceTex = lightedColorBuffer;
			if (m_RenderTargetManager.GetCurrentTarget() == RENDER_TARGET_TYPE::SCENE_VIEW) {
				switch (m_SceneDebugMode) {
				case SceneDebugMode::ColorBuffer:    sourceTex = m_RenderTargetManager.GetColorBuffer(); break;
				case SceneDebugMode::NormalBuffer:   sourceTex = m_RenderTargetManager.GetNormalBuffer(); break;
				case SceneDebugMode::MaterialBuffer: sourceTex = m_RenderTargetManager.GetMaterialBuffer(); break;
				case SceneDebugMode::EmissionBuffer: sourceTex = m_RenderTargetManager.GetEmissionBuffer(); break;
				case SceneDebugMode::ShadowMap:      sourceTex = m_RenderTargetManager.GetShadowMapBuffer(); break;
				default: break;
				}
				if (!sourceTex) {
					sourceTex = lightedColorBuffer;
				}
			}

			if (SetPipelineState("Screen")) {
				SetTexture(RenderManager::TEXTURE_TYPE::BASE_COLOR, sourceTex);
				DrawScreen();
			}

			// 6) Transition target: RENDER_TARGET -> PIXEL_SHADER_RESOURCE
			{
				auto trans = CD3DX12_RESOURCE_BARRIER::Transition(
					target->Resource.Get(),
					D3D12_RESOURCE_STATE_RENDER_TARGET,
					D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
				m_GraphicsCommandList->ResourceBarrier(1, &trans);
			}

			// 7) Transition m_LightedColorBuffer: PIXEL_SHADER_RESOURCE -> RENDER_TARGET
			{
				auto trans = CD3DX12_RESOURCE_BARRIER::Transition(
					lightedColorBuffer->Resource.Get(),
					D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
					D3D12_RESOURCE_STATE_RENDER_TARGET);
				m_GraphicsCommandList->ResourceBarrier(1, &trans);
			}
			EndGpuScope();
		}
	}
}

//==================================================
// Deferred Lighting Pass
//==================================================

void RenderManager::ResolveDeferredLighting()
{
	if (m_RenderTargetManager.GetCurrentTarget() == RENDER_TARGET_TYPE::BACK_BUFFER) {
		return;
	}

	RENDER_TARGET* colorBuffer = m_RenderTargetManager.GetColorBuffer();
	RENDER_TARGET* normalBuffer = m_RenderTargetManager.GetNormalBuffer();
	RENDER_TARGET* depthTexture = m_RenderTargetManager.GetDepthTexture();
	RENDER_TARGET* materialBuffer = m_RenderTargetManager.GetMaterialBuffer();
	RENDER_TARGET* emissionBuffer = m_RenderTargetManager.GetEmissionBuffer();
	RENDER_TARGET* lightedColorBuffer = m_RenderTargetManager.GetLightedColorBuffer();

	// 1) Transit G-Buffer: RENDER_TARGET -> PIXEL_SHADER_RESOURCE
	//    深度も DEPTH_WRITE -> PIXEL_SHADER_RESOURCE（ワールド座標の復元に読む）。
	//    フォワードパスで深度を書くので、このパスの最後で DEPTH_WRITE に戻す
	{
		D3D12_RESOURCE_BARRIER barriers[5];
		barriers[0] = CD3DX12_RESOURCE_BARRIER::Transition(
			colorBuffer->Resource.Get(),
			D3D12_RESOURCE_STATE_RENDER_TARGET,
			D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		barriers[1] = CD3DX12_RESOURCE_BARRIER::Transition(
			normalBuffer->Resource.Get(),
			D3D12_RESOURCE_STATE_RENDER_TARGET,
			D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		barriers[2] = CD3DX12_RESOURCE_BARRIER::Transition(
			depthTexture->Resource.Get(),
			D3D12_RESOURCE_STATE_DEPTH_WRITE,
			D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		barriers[3] = CD3DX12_RESOURCE_BARRIER::Transition(
			materialBuffer->Resource.Get(),
			D3D12_RESOURCE_STATE_RENDER_TARGET,
			D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		barriers[4] = CD3DX12_RESOURCE_BARRIER::Transition(
			emissionBuffer->Resource.Get(),
			D3D12_RESOURCE_STATE_RENDER_TARGET,
			D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		m_GraphicsCommandList->ResourceBarrier(5, barriers);
	}

	// 2) Render deferred lighting directly into m_LightedColorBuffer (1920x1080).
	//    Post-process is applied later in ApplyPostProcess(), after the forward pass,
	//    so that both deferred and forward geometry receive the post effects.
	//    m_LightedColorBuffer is already in RENDER_TARGET state (steady-state contract).
	{
		m_GraphicsCommandList->OMSetRenderTargets(1, &lightedColorBuffer->RTVHandle, TRUE, nullptr);

		FLOAT clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		m_GraphicsCommandList->ClearRenderTargetView(lightedColorBuffer->RTVHandle, clearColor, 0, nullptr);

		// Set G-Buffer pass viewports and scissors to fixed 1920x1080 size
		D3D12_VIEWPORT gbufferViewport{};
		gbufferViewport.TopLeftX = 0.0f;
		gbufferViewport.TopLeftY = 0.0f;
		gbufferViewport.Width = 1920.0f;
		gbufferViewport.Height = 1080.0f;
		gbufferViewport.MinDepth = 0.0f;
		gbufferViewport.MaxDepth = 1.0f;

		D3D12_RECT gbufferScissor{};
		gbufferScissor.left = 0;
		gbufferScissor.top = 0;
		gbufferScissor.right = 1920;
		gbufferScissor.bottom = 1080;

		m_GraphicsCommandList->RSSetViewports(1, &gbufferViewport);
		m_GraphicsCommandList->RSSetScissorRects(1, &gbufferScissor);

		// Deferred Shading / Lighting
		// PSO がなければ黒くクリアしたまま（シェーダーの失敗はログに記録済み）
		if (SetPipelineState("Deferred")) {
			SetTexture(RenderManager::TEXTURE_TYPE::BASE_COLOR, colorBuffer);
			SetTexture(RenderManager::TEXTURE_TYPE::NORMAL, normalBuffer);
			SetTexture(RenderManager::TEXTURE_TYPE::DEPTH, depthTexture);
			SetTexture(RenderManager::TEXTURE_TYPE::MATERIAL, materialBuffer);
			SetTexture(RenderManager::TEXTURE_TYPE::EMISSION, emissionBuffer);
			SetTexture(RenderManager::TEXTURE_TYPE::ENVIRONMENT, m_EnvTexture ? m_EnvTexture.get() : m_BlackTexture.get());
			SetTexture(RenderManager::TEXTURE_TYPE::SHADOW, m_RenderTargetManager.GetShadowMapBuffer());
			DrawScreen();
		}
	}

	// 3) 深度を DEPTH_WRITE に戻す（BeginForwardPass と次フレームの G-Buffer パスが DSV として使う）
	{
		auto trans = CD3DX12_RESOURCE_BARRIER::Transition(
			depthTexture->Resource.Get(),
			D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
			D3D12_RESOURCE_STATE_DEPTH_WRITE);
		m_GraphicsCommandList->ResourceBarrier(1, &trans);
	}
}

//==================================================
// Apply Post-Process Passes
//==================================================

void RenderManager::ApplyPostProcess()
{
	if (m_RenderTargetManager.GetCurrentTarget() == RENDER_TARGET_TYPE::BACK_BUFFER) {
		return;
	}

	// At this point m_LightedColorBuffer holds the fully composited scene
	// (deferred lighting + forward geometry) and is in RENDER_TARGET state.
	// With no passes registered there is nothing to do: DrawEnd() will copy it as-is.
	if (m_ActivePostProcessPasses.empty()) {
		return;
	}

	RENDER_TARGET* lightedColorBuffer = m_RenderTargetManager.GetLightedColorBuffer();
	RENDER_TARGET* postProcessBuffer = m_RenderTargetManager.GetPostProcessBuffer();

	// Set 1920x1080 viewport / scissor for the full-screen passes.
	D3D12_VIEWPORT ppViewport{};
	ppViewport.TopLeftX = 0.0f;
	ppViewport.TopLeftY = 0.0f;
	ppViewport.Width = 1920.0f;
	ppViewport.Height = 1080.0f;
	ppViewport.MinDepth = 0.0f;
	ppViewport.MaxDepth = 1.0f;

	D3D12_RECT ppScissor{};
	ppScissor.left = 0;
	ppScissor.top = 0;
	ppScissor.right = 1920;
	ppScissor.bottom = 1080;

	m_GraphicsCommandList->RSSetViewports(1, &ppViewport);
	m_GraphicsCommandList->RSSetScissorRects(1, &ppScissor);

	// Ping-pong between m_LightedColorBuffer (source/result) and m_PostProcessBuffer1 (scratch).
	RENDER_TARGET* currentInput = lightedColorBuffer;
	RENDER_TARGET* currentOutput = postProcessBuffer;

	// Transition the composited image (input): RENDER_TARGET -> PIXEL_SHADER_RESOURCE
	{
		auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(
			currentInput->Resource.Get(),
			D3D12_RESOURCE_STATE_RENDER_TARGET,
			D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		m_GraphicsCommandList->ResourceBarrier(1, &barrier);
	}

	for (size_t i = 0; i < m_ActivePostProcessPasses.size(); ++i) {
		const auto& pass = m_ActivePostProcessPasses[i];

		// コンパイル失敗中のパスは飛ばす（入力をそのまま次へ渡す）
		ID3D12PipelineState* pipeline = GetOrCreatePipeline(pass.shaderFile, RenderPassType::PostProcess);
		if (!pipeline) continue;
		// 定数が大きすぎるパスも同様（Material::SetShader でログに記録済み）
		if (!pass.propertyBuffer.empty() && !IsValidConstantSize(pass.propertyBuffer.size())) continue;

		// Output must be in RENDER_TARGET state (both buffers rest in PIXEL_SHADER_RESOURCE).
		{
			auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(
				currentOutput->Resource.Get(),
				D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
				D3D12_RESOURCE_STATE_RENDER_TARGET);
			m_GraphicsCommandList->ResourceBarrier(1, &barrier);
		}

		m_GraphicsCommandList->OMSetRenderTargets(1, &currentOutput->RTVHandle, TRUE, nullptr);
		FLOAT clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		m_GraphicsCommandList->ClearRenderTargetView(currentOutput->RTVHandle, clearColor, 0, nullptr);

		SetPipelineState(pipeline);
		SetTexture(RenderManager::TEXTURE_TYPE::BASE_COLOR, currentInput);
		// パス独自のマテリアルプロパティ(b3)があればバインド
		if (!pass.propertyBuffer.empty()) {
			SetConstant(RenderManager::CONSTANT_TYPE::SUBSET,
				pass.propertyBuffer.data(),
				static_cast<unsigned int>(pass.propertyBuffer.size()));
		}
		DrawScreen();

		// This pass's output becomes the next pass's input.
		{
			auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(
				currentOutput->Resource.Get(),
				D3D12_RESOURCE_STATE_RENDER_TARGET,
				D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
			m_GraphicsCommandList->ResourceBarrier(1, &barrier);
		}

		std::swap(currentInput, currentOutput);
	}

	// After the loop the final result is in currentInput (PIXEL_SHADER_RESOURCE state).
	// DrawEnd() expects the result in m_LightedColorBuffer in RENDER_TARGET state.
	if (currentInput == lightedColorBuffer) {
		// Even number of passes: result already lives in m_LightedColorBuffer.
		auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(
			lightedColorBuffer->Resource.Get(),
			D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
			D3D12_RESOURCE_STATE_RENDER_TARGET);
		m_GraphicsCommandList->ResourceBarrier(1, &barrier);
	}
	else {
		// Odd number of passes: result lives in m_PostProcessBuffer1; copy it back.
		{
			auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(
				lightedColorBuffer->Resource.Get(),
				D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
				D3D12_RESOURCE_STATE_RENDER_TARGET);
			m_GraphicsCommandList->ResourceBarrier(1, &barrier);
		}

		// PSO がなければコピーせず、ポストプロセス前の絵（最初のパスの入力）をそのまま残す
		if (SetPipelineState("PostProcess")) {
			m_GraphicsCommandList->OMSetRenderTargets(1, &lightedColorBuffer->RTVHandle, TRUE, nullptr);
			FLOAT clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
			m_GraphicsCommandList->ClearRenderTargetView(lightedColorBuffer->RTVHandle, clearColor, 0, nullptr);

			SetTexture(RenderManager::TEXTURE_TYPE::BASE_COLOR, currentInput);
			DrawScreen();
		}
		// m_PostProcessBuffer1 remains in PIXEL_SHADER_RESOURCE (its resting state).
	}
}

//==================================================
// Full-screen pass helper
//==================================================

void RenderManager::DrawFullScreenPass(const char* psoName,
                                       const RENDER_TARGET* input,
                                       const RENDER_TARGET* inputLow,
                                       RENDER_TARGET* output,
                                       const void* constantData,
                                       unsigned int constantSize)
{
	// 全レンダーターゲットの待機状態は PIXEL_SHADER_RESOURCE。描く直前だけ上げて、描き終えたら戻す。
	{
		auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(
			output->Resource.Get(),
			D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
			D3D12_RESOURCE_STATE_RENDER_TARGET);
		m_GraphicsCommandList->ResourceBarrier(1, &barrier);
	}

	// ビューポートは出力RTの実サイズから引く（ミップごとに変わるので固定値にできない）
	D3D12_VIEWPORT viewport{};
	viewport.TopLeftX = 0.0f;
	viewport.TopLeftY = 0.0f;
	viewport.Width    = output->Size.x;
	viewport.Height   = output->Size.y;
	viewport.MinDepth = 0.0f;
	viewport.MaxDepth = 1.0f;

	D3D12_RECT scissor{};
	scissor.left   = 0;
	scissor.top    = 0;
	scissor.right  = (LONG)output->Size.x;
	scissor.bottom = (LONG)output->Size.y;

	m_GraphicsCommandList->RSSetViewports(1, &viewport);
	m_GraphicsCommandList->RSSetScissorRects(1, &scissor);

	m_GraphicsCommandList->OMSetRenderTargets(1, &output->RTVHandle, TRUE, nullptr);

	FLOAT clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	m_GraphicsCommandList->ClearRenderTargetView(output->RTVHandle, clearColor, 0, nullptr);

	// PSO がなければ黒くクリアしたまま。リソースの状態は下で戻す
	if (SetPipelineState(psoName)) {
		if (input)    SetTexture(RenderManager::TEXTURE_TYPE::BASE_COLOR,  input);
		if (inputLow) SetTexture(RenderManager::TEXTURE_TYPE::SCENE_COLOR, inputLow);

		if (constantData && constantSize > 0) {
			SetConstant(RenderManager::CONSTANT_TYPE::SUBSET, constantData, constantSize);
		}

		DrawScreen();
	}

	{
		auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(
			output->Resource.Get(),
			D3D12_RESOURCE_STATE_RENDER_TARGET,
			D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		m_GraphicsCommandList->ResourceBarrier(1, &barrier);
	}
}



//==================================================
// Apply Bloom
//==================================================

namespace {

	// Bloom.hlsl の cbuffer BloomConstantBuffer (b3) と同じレイアウト。
	// float4 境界を跨がないよう 32 バイトぴったりに収めてある。
	struct BloomConstants {
		float Threshold;
		float Knee;
		float Intensity;
		float Scatter;
		float InputTexel[2];
		float LowMipTexel[2];
	};

	// テクセルサイズは必ず「入力側」かつ「実際に確保したサイズ」から引く。
	// 奇数解像度は切り捨てで縮むので、2の累乗で割った想定値を使うとズレる。
	inline void SetTexel(float (&dst)[2], const Types::RENDER_TARGET* rt)
	{
		dst[0] = 1.0f / ((rt->Size.x > 0.0f) ? rt->Size.x : 1.0f);
		dst[1] = 1.0f / ((rt->Size.y > 0.0f) ? rt->Size.y : 1.0f);
	}

}

void RenderManager::ApplyBloom()
{
	if (m_RenderTargetManager.GetCurrentTarget() == RENDER_TARGET_TYPE::BACK_BUFFER) {
		return;
	}
	if (!m_BloomSettings.Enabled) {
		return;
	}

	const unsigned int mipCount = m_RenderTargetManager.GetBloomMipCount();
	if (mipCount == 0) {
		return;
	}

	// 1つでも欠けると合成結果が黒になり、元の絵を上書きしてしまう。その場合はブルームごと飛ばす
	for (const char* name : { "BloomPrefilter", "BloomBlurH", "BloomBlurV", "BloomUpsample", "BloomComposite" }) {
		auto it = m_PipelineState.find(name);
		if (it == m_PipelineState.end() || !it->second) {
			return;
		}
	}

	RENDER_TARGET* lightedColorBuffer = m_RenderTargetManager.GetLightedColorBuffer();
	RENDER_TARGET* postProcessBuffer  = m_RenderTargetManager.GetPostProcessBuffer();

	// 入口契約: lightedColorBuffer は RENDER_TARGET 状態で合成済みの絵を持っている。
	// Prefilter と Composite の2回サンプルするので、ここで PSR に落として最後まで維持する。
	// ブルームチェーンは lightedColorBuffer に一度も書き込まないため、元絵の退避コピーは不要。
	{
		auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(
			lightedColorBuffer->Resource.Get(),
			D3D12_RESOURCE_STATE_RENDER_TARGET,
			D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		m_GraphicsCommandList->ResourceBarrier(1, &barrier);
	}

	BloomConstants cb{};
	cb.Threshold = m_BloomSettings.Threshold;
	cb.Knee      = (m_BloomSettings.Knee > 1e-4f) ? m_BloomSettings.Knee : 1e-4f;  // 0除算回避
	cb.Intensity = m_BloomSettings.Intensity;
	cb.Scatter   = m_BloomSettings.Scatter;

	// --- 1) Prefilter : LightedColor -> MipDown[0] (1/2) ---
	{
		RENDER_TARGET* dst = m_RenderTargetManager.GetBloomMipDown(0);
		SetTexel(cb.InputTexel,  lightedColorBuffer);
		SetTexel(cb.LowMipTexel, lightedColorBuffer);
		DrawFullScreenPass("BloomPrefilter", lightedColorBuffer, nullptr, dst, &cb, (unsigned int)sizeof(cb));
	}

	// --- 2) 下り : BlurH で半分に縮めつつ横ブラー、BlurV で縦ブラー ---
	for (unsigned int i = 1; i < mipCount; ++i) {
		RENDER_TARGET* src = m_RenderTargetManager.GetBloomMipDown(i - 1);
		RENDER_TARGET* mid = m_RenderTargetManager.GetBloomMipUp(i);
		RENDER_TARGET* dst = m_RenderTargetManager.GetBloomMipDown(i);

		SetTexel(cb.InputTexel, src);
		DrawFullScreenPass("BloomBlurH", src, nullptr, mid, &cb, (unsigned int)sizeof(cb));

		SetTexel(cb.InputTexel, mid);
		DrawFullScreenPass("BloomBlurV", mid, nullptr, dst, &cb, (unsigned int)sizeof(cb));
	}

	// --- 3) 上り : 低ミップを tent で拡大しながら1段上へ混ぜる ---
	for (int i = (int)mipCount - 2; i >= 0; --i) {
		RENDER_TARGET* high = m_RenderTargetManager.GetBloomMipDown(i);
		RENDER_TARGET* low  = (i == (int)mipCount - 2)
			? m_RenderTargetManager.GetBloomMipDown(i + 1)   // 最下段だけ MipDown を読む
			: m_RenderTargetManager.GetBloomMipUp(i + 1);
		RENDER_TARGET* dst  = m_RenderTargetManager.GetBloomMipUp(i);

		SetTexel(cb.InputTexel,  high);
		SetTexel(cb.LowMipTexel, low);
		DrawFullScreenPass("BloomUpsample", high, low, dst, &cb, (unsigned int)sizeof(cb));
	}

	// mipCount == 1 のときは上りループが回らないので Prefilter の結果がそのまま最終になる
	RENDER_TARGET* bloomResult = (mipCount >= 2)
		? m_RenderTargetManager.GetBloomMipUp(0)
		: m_RenderTargetManager.GetBloomMipDown(0);

	// --- デバッグ表示 : 中間バッファをそのまま画面に出して確認する ---
	if (m_BloomSettings.DebugView != 0) {
		RENDER_TARGET* debugSrc = bloomResult;
		switch (m_BloomSettings.DebugView) {
		case 1:  debugSrc = m_RenderTargetManager.GetBloomMipDown(0); break;             // Prefilter の結果
		case 2:  debugSrc = m_RenderTargetManager.GetBloomMipDown(mipCount - 1); break;  // 最小ミップ
		default: debugSrc = bloomResult; break;                                          // 合成前の最終ブルーム
		}

		// lightedColorBuffer は PSR。中身を捨てて上書きするので、そのまま出力先に使える。
		DrawFullScreenPass("PostProcess", debugSrc, nullptr, lightedColorBuffer);

		// 出口契約に合わせて RENDER_TARGET へ戻す
		{
			auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(
				lightedColorBuffer->Resource.Get(),
				D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
				D3D12_RESOURCE_STATE_RENDER_TARGET);
			m_GraphicsCommandList->ResourceBarrier(1, &barrier);
		}
		return;
	}

	// --- 4) Composite : LightedColor(t0) + bloom(t7) -> PostProcessBuffer1 ---
	// 読みながら同じバッファには書けないので PostProcessBuffer1 を経由する。
	// ApplyPostProcess がこの後 PostProcessBuffer1 を scratch に使うが、時間的に重ならない。
	SetTexel(cb.InputTexel,  lightedColorBuffer);
	SetTexel(cb.LowMipTexel, bloomResult);
	DrawFullScreenPass("BloomComposite", lightedColorBuffer, bloomResult, postProcessBuffer, &cb, (unsigned int)sizeof(cb));

	// --- 5) 結果を LightedColor へ戻す ---
	{
		D3D12_RESOURCE_BARRIER barriers[2];
		barriers[0] = CD3DX12_RESOURCE_BARRIER::Transition(
			lightedColorBuffer->Resource.Get(),
			D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
			D3D12_RESOURCE_STATE_COPY_DEST);
		barriers[1] = CD3DX12_RESOURCE_BARRIER::Transition(
			postProcessBuffer->Resource.Get(),
			D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
			D3D12_RESOURCE_STATE_COPY_SOURCE);
		m_GraphicsCommandList->ResourceBarrier(2, barriers);
	}

	m_GraphicsCommandList->CopyResource(lightedColorBuffer->Resource.Get(), postProcessBuffer->Resource.Get());

	// 出口契約: LightedColor は RENDER_TARGET、PostProcessBuffer1 は PSR（待機状態）
	{
		D3D12_RESOURCE_BARRIER barriers[2];
		barriers[0] = CD3DX12_RESOURCE_BARRIER::Transition(
			lightedColorBuffer->Resource.Get(),
			D3D12_RESOURCE_STATE_COPY_DEST,
			D3D12_RESOURCE_STATE_RENDER_TARGET);
		barriers[1] = CD3DX12_RESOURCE_BARRIER::Transition(
			postProcessBuffer->Resource.Get(),
			D3D12_RESOURCE_STATE_COPY_SOURCE,
			D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		m_GraphicsCommandList->ResourceBarrier(2, barriers);
	}
}


//==================================================
// Begin Forward Pass
//==================================================

void RenderManager::BeginForwardPass()
{
	if (m_RenderTargetManager.GetCurrentTarget() == RENDER_TARGET_TYPE::BACK_BUFFER) {
		return;
	}

	RENDER_TARGET* lightedColorBuffer = m_RenderTargetManager.GetLightedColorBuffer();
	D3D12_CPU_DESCRIPTOR_HANDLE depthBufferHandle = m_RenderTargetManager.GetDepthBufferHandle();

	// Set m_LightedColorBuffer RTV and preserve existing 1920x1080 depth buffer (DSV)
	m_GraphicsCommandList->OMSetRenderTargets(1, &lightedColorBuffer->RTVHandle, TRUE, &depthBufferHandle);

	// Set G-Buffer pass viewports and scissors to fixed 1920x1080 size
	D3D12_VIEWPORT gbufferViewport{};
	gbufferViewport.TopLeftX = 0.0f;
	gbufferViewport.TopLeftY = 0.0f;
	gbufferViewport.Width = 1920.0f;
	gbufferViewport.Height = 1080.0f;
	gbufferViewport.MinDepth = 0.0f;
	gbufferViewport.MaxDepth = 1.0f;

	D3D12_RECT gbufferScissor{};
	gbufferScissor.left = 0;
	gbufferScissor.top = 0;
	gbufferScissor.right = 1920;
	gbufferScissor.bottom = 1080;

	m_GraphicsCommandList->RSSetViewports(1, &gbufferViewport);
	m_GraphicsCommandList->RSSetScissorRects(1, &gbufferScissor);
}

void EngineCore::Render::RenderManager::BeginForwardOpaquePass() {
    if (m_RenderTargetManager.GetCurrentTarget() ==
        RENDER_TARGET_TYPE::BACK_BUFFER) {
        return;
    }

    RENDER_TARGET *lightedColorBuffer =
        m_RenderTargetManager.GetLightedColorBuffer();
    D3D12_CPU_DESCRIPTOR_HANDLE depthBufferHandle =
        m_RenderTargetManager.GetDepthBufferHandle();

    // Set m_LightedColorBuffer RTV and preserve existing 1920x1080 depth buffer
    // (DSV)
    m_GraphicsCommandList->OMSetRenderTargets(1, &lightedColorBuffer->RTVHandle,
                                              TRUE, &depthBufferHandle);

    // Set G-Buffer pass viewports and scissors to fixed 1920x1080 size
    D3D12_VIEWPORT gbufferViewport{};
    gbufferViewport.TopLeftX = 0.0f;
    gbufferViewport.TopLeftY = 0.0f;
    gbufferViewport.Width = 1920.0f;
    gbufferViewport.Height = 1080.0f;
    gbufferViewport.MinDepth = 0.0f;
    gbufferViewport.MaxDepth = 1.0f;

    D3D12_RECT gbufferScissor{};
    gbufferScissor.left = 0;
    gbufferScissor.top = 0;
    gbufferScissor.right = 1920;
    gbufferScissor.bottom = 1080;

    m_GraphicsCommandList->RSSetViewports(1, &gbufferViewport);
    m_GraphicsCommandList->RSSetScissorRects(1, &gbufferScissor);
}

void EngineCore::Render::RenderManager::BeginForwardTransparentPass() {
    // EndForwardTransparentPass と同じ条件にする（深度の遷移の行き帰りをそろえる）
    if (m_RenderTargetManager.GetCurrentTarget() ==
        RENDER_TARGET_TYPE::BACK_BUFFER) {
        return;
    }
    RENDER_TARGET *lightedColorBuffer =
        m_RenderTargetManager.GetLightedColorBuffer();
    RENDER_TARGET *depthTexture = m_RenderTargetManager.GetDepthTexture();
    D3D12_CPU_DESCRIPTOR_HANDLE depthBufferHandle =
        m_RenderTargetManager.GetDepthBufferHandle();

    // 深度: DEPTH_WRITE -> DEPTH_READ | PIXEL_SHADER_RESOURCE
    // 深度テストをしながら、半透明シェーダーから TextureDepth (t2) として読めるようにする。
    // LightedColorBuffer は RENDER_TARGET のまま（遷移しない）
    {
        auto trans = CD3DX12_RESOURCE_BARRIER::Transition(
            depthTexture->Resource.Get(), D3D12_RESOURCE_STATE_DEPTH_WRITE,
            D3D12_RESOURCE_STATE_DEPTH_READ |
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        m_GraphicsCommandList->ResourceBarrier(1, &trans);
    }

    // 読み取り専用DSVでバインドする（半透明のPSOは DepthWriteMask = ZERO なので書き込みは起きない）
    D3D12_CPU_DESCRIPTOR_HANDLE readOnlyDepthHandle =
        m_RenderTargetManager.GetReadOnlyDepthBufferHandle();
    m_GraphicsCommandList->OMSetRenderTargets(1, &lightedColorBuffer->RTVHandle,
                                              TRUE, &readOnlyDepthHandle);

    // Set G-Buffer pass viewports and scissors to fixed 1920x1080 size
    D3D12_VIEWPORT gbufferViewport{};
    gbufferViewport.TopLeftX = 0.0f;
    gbufferViewport.TopLeftY = 0.0f;
    gbufferViewport.Width = 1920.0f;
    gbufferViewport.Height = 1080.0f;
    gbufferViewport.MinDepth = 0.0f;
    gbufferViewport.MaxDepth = 1.0f;

    D3D12_RECT gbufferScissor{};
    gbufferScissor.left = 0;
    gbufferScissor.top = 0;
    gbufferScissor.right = 1920;
    gbufferScissor.bottom = 1080;

    m_GraphicsCommandList->RSSetViewports(1, &gbufferViewport);
    m_GraphicsCommandList->RSSetScissorRects(1, &gbufferScissor);

    // 深度は G-Buffer と同じ 1920x1080 なので、シェーダーでは
    // TextureDepth.Load(int3(input.Position.xy, 0)) でその画素の深度を読める
    SetTexture(RenderManager::TEXTURE_TYPE::DEPTH, depthTexture);
}

void EngineCore::Render::RenderManager::EndForwardTransparentPass() {
    // BeginForwardTransparentPass と同じ条件にする
    if (m_RenderTargetManager.GetCurrentTarget() ==
        RENDER_TARGET_TYPE::BACK_BUFFER) {
        return;
    }

    // 深度を DEPTH_WRITE に戻す（次のフレームの G-Buffer パスが DSV として使う）
    auto trans = CD3DX12_RESOURCE_BARRIER::Transition(
        m_RenderTargetManager.GetDepthTexture()->Resource.Get(),
        D3D12_RESOURCE_STATE_DEPTH_READ |
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
        D3D12_RESOURCE_STATE_DEPTH_WRITE);
    m_GraphicsCommandList->ResourceBarrier(1, &trans);
}

void RenderManager::FrameEnd() {
	PROFILE_CPU_SCOPE("FrameEnd");

	// Transition back buffer: RENDER_TARGET -> PRESENT
	{
		auto trans = CD3DX12_RESOURCE_BARRIER::Transition(
			m_RenderTargetManager.GetBackBufferResource(m_RTIndex),
			D3D12_RESOURCE_STATE_RENDER_TARGET,
			D3D12_RESOURCE_STATE_PRESENT);
		m_GraphicsCommandList->ResourceBarrier(1, &trans);
	}

	if (m_GpuProfilerEnabled) {
		m_GpuProfiler.EndFrame(m_GraphicsCommandList.Get());
	}

	// Execute command lists
	{
		PROFILE_CPU_SCOPE("ExecuteCommandList");
		HRESULT hr = m_GraphicsCommandList->Close();
		Log::ThrowIfFailed(hr, "Command list Close failed");
		m_IsCommandListOpen = false;

		ID3D12CommandList* const command_lists[1] = { m_GraphicsCommandList.Get() };
		m_CommandQueue->ExecuteCommandLists(1, command_lists);
		m_HasRecordedUploads = false;

		// Increment global fence value and signal it for the current back buffer
		m_FenceValue++;
		m_CommandQueue->Signal(m_Fence.Get(), m_FenceValue);
		m_Frame[m_RTIndex] = m_FenceValue;

		// このフレームで記録したハイトマップ min/max リードバックに完了待ちフェンス値を紐付ける
		for (auto& kv : m_FieldBakeCache) {
			FieldBakeEntry& entry = kv.second;
			if (entry.readbackState == FieldReadbackState::Recording) {
				entry.readbackFenceValue = m_FenceValue;
				entry.readbackState = FieldReadbackState::Submitted;
			}
		}
	}

	// Swap buffers and wait for the target back buffer's GPU completion
	{
		{
			PROFILE_CPU_SCOPE("Present");
			HRESULT hr = m_SwapChain->Present(0, 0);
			if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
				Log::ThrowIfFailed(hr, "Device lost on Present, removed reason: " + Log::FormatHresult(m_Device->GetDeviceRemovedReason()));
			}
			Log::ThrowIfFailed(hr, "Present failed");
		}

		m_RTIndex = m_SwapChain->GetCurrentBackBufferIndex();

		{
			PROFILE_CPU_SCOPE("WaitFence");
			if (m_Fence->GetCompletedValue() < m_Frame[m_RTIndex]) {
				m_Fence->SetEventOnCompletion(m_Frame[m_RTIndex], m_FenceEvent);
				WaitForSingleObjectEx(m_FenceEvent, INFINITE, FALSE);
			}
		}

		// GPU側で実行が完了したPSO/テクスチャ/その他を解放する
		UINT64 completedValue = m_Fence->GetCompletedValue();
		m_PendingReleasePSOs.ReleaseCompleted(completedValue);
		m_PendingReleaseTextures.ReleaseCompleted(completedValue);
		m_PendingReleaseObjects.ReleaseCompleted(completedValue);

		// 完了済みのハイトマップ min/max リードバックを CPU キャッシュへ取り込む
		PollFieldBakeReadbacks();

		if (m_GpuProfilerEnabled) {
			m_GpuProfiler.CollectResults(m_RTIndex);
		}
	}




	HRESULT hr = m_GraphicsCommandAllocator[m_RTIndex]->Reset();
	Log::ThrowIfFailed(hr, "Command allocator Reset failed");

	hr = m_GraphicsCommandList->Reset(m_GraphicsCommandAllocator[m_RTIndex].Get(), m_PipelineState["Deferred"].Get());
	Log::ThrowIfFailed(hr, "Command list Reset failed");
	m_IsCommandListOpen = true;
	m_LastBoundPSO = m_PipelineState["Deferred"].Get();

	// このバッファ(m_RTIndex)を使う前フレームのGPU実行はフェンスで完了済みなので、
	// ここで1回だけ定数バッファリングを巻き戻す（フレーム内の全パスで共有）
	m_ConstantBufferRing.ResetFrame(m_RTIndex);

	// コマンドリスト未オープン時に積まれた静的 VB/IB の転送を Reset 直後に消化する
	FlushPendingBufferUploads();
}

// source（GAME_VIEW / SCENE_VIEW）の内容をバックバッファ全面に拡縮して描く。
// SetCurrentTarget(BACK_BUFFER) → DrawGeometryBegin() の後に呼ぶ（エディタの UI と同じく、バックバッファへの描画の一部）
void RenderManager::DrawTargetToBackBuffer(RENDER_TARGET_TYPE source)
{
	RENDER_TARGET* target = (source == RENDER_TARGET_TYPE::GAME_VIEW) ? m_RenderTargetManager.GetGameViewTarget() : m_RenderTargetManager.GetSceneViewTarget();
	if (!target) {
		return;
	}

	if (!SetPipelineState("ScreenToBackBuffer")) {
		return;
	}
	SetTexture(RenderManager::TEXTURE_TYPE::BASE_COLOR, target);
	DrawScreen();
}

void RenderManager::DrawScreen()
{



	//頂点バッファ設定
	SetVertexBuffer(m_VertexBuffer.get());


	//トポロジー設定
	m_GraphicsCommandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);


	//描画
	m_GraphicsCommandList->DrawInstanced(4, 1, 0, 0);
	RecordDrawCall(4, D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP, true);


}





std::unique_ptr<TEXTURE> RenderManager::LoadTexture(const char* FileName)
{
	auto texture = TextureLoader::Load(m_Device.Get(), m_GraphicsCommandList.Get(), m_SRVAllocator, FileName);
	if (texture && m_IsCommandListOpen) {
		m_HasRecordedUploads = true;
	}
	return texture;
}






ComPtr<ID3D12PipelineState> RenderManager::CreatePipeline(const char* ShaderFile, const DXGI_FORMAT* RTVFormats, unsigned int NumRenderTargets, RenderPassType passType, const char* vsEntry, const char* psEntry, CullMode cullMode, bool wireframe)
{

	D3D12_GRAPHICS_PIPELINE_STATE_DESC pipelineStateDesc{};

	auto compileShader = [](const char* filename, const char* entrypoint, const char* target, ID3DBlob** blob) -> bool {
		// 製品では .hlsl を配布しないので、ShaderCompiler.exe が事前にコンパイルした .cso を読む
		if (EngineCore::ResourcePath::GetLayout() == EngineCore::ResourcePath::Layout::Distribution) {
			const std::string csoPath = EngineCore::ResourcePath::CompiledShader(filename, entrypoint);
			const std::filesystem::path fsCsoPath(reinterpret_cast<const char8_t*>(csoPath.c_str()));
			if (FAILED(D3DReadFileToBlob(fsCsoPath.c_str(), blob))) {
				Log::Write(Log::Level::Error, "Compiled shader not found: " + csoPath);
				return false;
			}
			return true;
		}

		const std::filesystem::path fsShaderPath(reinterpret_cast<const char8_t*>(filename));
		ShaderIncludeHandler includeHandler(fsShaderPath.parent_path());

		UINT compileFlags = 0;
#if defined(_DEBUG)
		compileFlags = D3DCOMPILE_DEBUG | D3DCOMPILE_SKIP_OPTIMIZATION;
#else
		compileFlags = D3DCOMPILE_OPTIMIZATION_LEVEL3;
#endif

		ComPtr<ID3DBlob> errorBlob;
		HRESULT hr = D3DCompileFromFile(
			fsShaderPath.c_str(),
			nullptr,
			&includeHandler,
			entrypoint,
			target,
			compileFlags,
			0,
			blob,
			&errorBlob
		);

		if (FAILED(hr)) {
			// 一覧には 1 行目だけが出るので、1 行目に最初のエラーを入れ、コンパイラの出力全文は 2 行目以降に付ける
			std::string summary = filename;
			std::string details;
			if (errorBlob) {
				details = (char*)errorBlob->GetBufferPointer();
				// エラー行は "C:\...\Foo.hlsl(12,5-10): error X3004: ..." の形。include 先のファイルのこともあるので、
				// ファイル名はエラー行から取り、ディレクトリだけ落とす
				std::istringstream lines(details);
				std::string line;
				while (std::getline(lines, line)) {
					const size_t errorPos = line.find(": error ");
					if (errorPos == std::string::npos) continue;
					if (!line.empty() && line.back() == '\r') line.pop_back();
					const size_t paren = line.rfind('(', errorPos);
					const size_t slash = (paren == std::string::npos) ? std::string::npos : line.find_last_of("\\/", paren);
					summary = (slash == std::string::npos) ? line : line.substr(slash + 1);
					break;
				}
			}
			std::string message = std::string("Failed to compile shader (") + entrypoint + ", " + target + "): " + summary;
			if (!details.empty()) {
				message += "\n" + details;
			}
			else {
				message += " " + Log::FormatHresult(hr); // ファイルがないときなど
			}
			Log::Write(Log::Level::Error, message);
			return false;
		}
		return true;
	};

	ComPtr<ID3DBlob> vsBlob;
	ComPtr<ID3DBlob> psBlob;

	// register space を使うため Shader Model 5.1 でコンパイル（5.0の上位互換）
    bool vsSuccess = compileShader(ShaderFile, vsEntry, "vs_5_1", &vsBlob);
	if (!vsSuccess) return nullptr;
	bool psSuccess = compileShader(ShaderFile, psEntry, "ps_5_1", &psBlob);
	if (!psSuccess) return nullptr;

	pipelineStateDesc.VS.pShaderBytecode = vsBlob->GetBufferPointer();
	pipelineStateDesc.VS.BytecodeLength = vsBlob->GetBufferSize();

	pipelineStateDesc.PS.pShaderBytecode = psBlob->GetBufferPointer();
	pipelineStateDesc.PS.BytecodeLength = psBlob->GetBufferSize();


	//インプットレイアウト
	D3D12_INPUT_ELEMENT_DESC InputElementDesc[] =
	{
		{ "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,		0,  0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
		{ "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT,		0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
		{ "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,			0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
		{ "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT,    0, 32, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
	};
	pipelineStateDesc.InputLayout.pInputElementDescs = InputElementDesc;
	pipelineStateDesc.InputLayout.NumElements = _countof(InputElementDesc);



	pipelineStateDesc.SampleDesc.Count = 1;
	pipelineStateDesc.SampleDesc.Quality = 0;
	pipelineStateDesc.SampleMask = UINT_MAX;



	pipelineStateDesc.NumRenderTargets = NumRenderTargets;
	for (UINT i = 0; i < NumRenderTargets; i++)
		pipelineStateDesc.RTVFormats[i] = RTVFormats[i];



	pipelineStateDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;

	pipelineStateDesc.pRootSignature = m_RootSignature.Get();


	//ラスタライザステート
	switch (cullMode) {
	case CullMode::None:  pipelineStateDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;  break;
	case CullMode::Front: pipelineStateDesc.RasterizerState.CullMode = D3D12_CULL_MODE_FRONT; break;
	case CullMode::Back:
	default:              pipelineStateDesc.RasterizerState.CullMode = D3D12_CULL_MODE_BACK;  break;
	}
	pipelineStateDesc.RasterizerState.FillMode = (wireframe && passType != RenderPassType::PostProcess) ? D3D12_FILL_MODE_WIREFRAME : D3D12_FILL_MODE_SOLID;
	pipelineStateDesc.RasterizerState.FrontCounterClockwise = FALSE;
	pipelineStateDesc.RasterizerState.DepthBias = 0;
	pipelineStateDesc.RasterizerState.DepthBiasClamp = 0;
	pipelineStateDesc.RasterizerState.SlopeScaledDepthBias = 0;
	pipelineStateDesc.RasterizerState.DepthClipEnable = FALSE;
	pipelineStateDesc.RasterizerState.ConservativeRaster = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;
	pipelineStateDesc.RasterizerState.AntialiasedLineEnable = FALSE;
	pipelineStateDesc.RasterizerState.MultisampleEnable = FALSE;


	//ブレンドステート
	for (int i = 0; i < _countof(pipelineStateDesc.BlendState.RenderTarget); ++i)
	{	
		if (passType == RenderPassType::ForwardTransparent) {
			pipelineStateDesc.BlendState.RenderTarget[i].BlendEnable = TRUE;
			pipelineStateDesc.BlendState.RenderTarget[i].SrcBlend = D3D12_BLEND_SRC_ALPHA;
			pipelineStateDesc.BlendState.RenderTarget[i].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
			pipelineStateDesc.BlendState.RenderTarget[i].BlendOp = D3D12_BLEND_OP_ADD;
			pipelineStateDesc.BlendState.RenderTarget[i].SrcBlendAlpha = D3D12_BLEND_ONE;
			pipelineStateDesc.BlendState.RenderTarget[i].DestBlendAlpha = D3D12_BLEND_ZERO;
			pipelineStateDesc.BlendState.RenderTarget[i].BlendOpAlpha = D3D12_BLEND_OP_ADD;
		} else if (passType == RenderPassType::PostProcess) {
			pipelineStateDesc.BlendState.RenderTarget[i].BlendEnable = FALSE;
			pipelineStateDesc.BlendState.RenderTarget[i].SrcBlend = D3D12_BLEND_ONE;
			pipelineStateDesc.BlendState.RenderTarget[i].DestBlend = D3D12_BLEND_ZERO;
			pipelineStateDesc.BlendState.RenderTarget[i].BlendOp = D3D12_BLEND_OP_ADD;
			pipelineStateDesc.BlendState.RenderTarget[i].SrcBlendAlpha = D3D12_BLEND_ONE;
			pipelineStateDesc.BlendState.RenderTarget[i].DestBlendAlpha = D3D12_BLEND_ZERO;
			pipelineStateDesc.BlendState.RenderTarget[i].BlendOpAlpha = D3D12_BLEND_OP_ADD;
		} else {
			pipelineStateDesc.BlendState.RenderTarget[i].BlendEnable = TRUE;
			pipelineStateDesc.BlendState.RenderTarget[i].SrcBlend = D3D12_BLEND_ONE;
			pipelineStateDesc.BlendState.RenderTarget[i].DestBlend = D3D12_BLEND_ZERO;
			pipelineStateDesc.BlendState.RenderTarget[i].BlendOp = D3D12_BLEND_OP_ADD;
			pipelineStateDesc.BlendState.RenderTarget[i].SrcBlendAlpha = D3D12_BLEND_ONE;
			pipelineStateDesc.BlendState.RenderTarget[i].DestBlendAlpha = D3D12_BLEND_ZERO;
			pipelineStateDesc.BlendState.RenderTarget[i].BlendOpAlpha = D3D12_BLEND_OP_ADD;
		}
		pipelineStateDesc.BlendState.RenderTarget[i].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
		pipelineStateDesc.BlendState.RenderTarget[i].LogicOpEnable = FALSE;
		pipelineStateDesc.BlendState.RenderTarget[i].LogicOp = D3D12_LOGIC_OP_CLEAR;
		
	}
	pipelineStateDesc.BlendState.AlphaToCoverageEnable = FALSE;
	pipelineStateDesc.BlendState.IndependentBlendEnable = FALSE;


	//デプスステンシルステート
	if (passType == RenderPassType::PostProcess) {
		pipelineStateDesc.DepthStencilState.DepthEnable = FALSE;
		pipelineStateDesc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
	} else {
		pipelineStateDesc.DepthStencilState.DepthEnable = TRUE;
		pipelineStateDesc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
		pipelineStateDesc.DepthStencilState.DepthWriteMask = (passType == RenderPassType::ForwardTransparent) ? D3D12_DEPTH_WRITE_MASK_ZERO : D3D12_DEPTH_WRITE_MASK_ALL;
	}
	pipelineStateDesc.DepthStencilState.StencilEnable = FALSE;
	pipelineStateDesc.DepthStencilState.StencilReadMask = D3D12_DEFAULT_STENCIL_READ_MASK;
	pipelineStateDesc.DepthStencilState.StencilWriteMask = D3D12_DEFAULT_STENCIL_WRITE_MASK;

	pipelineStateDesc.DepthStencilState.FrontFace.StencilFailOp = D3D12_STENCIL_OP_KEEP;
	pipelineStateDesc.DepthStencilState.FrontFace.StencilDepthFailOp = D3D12_STENCIL_OP_KEEP;
	pipelineStateDesc.DepthStencilState.FrontFace.StencilPassOp = D3D12_STENCIL_OP_KEEP;
	pipelineStateDesc.DepthStencilState.FrontFace.StencilFunc = D3D12_COMPARISON_FUNC_ALWAYS;

	pipelineStateDesc.DepthStencilState.BackFace.StencilFailOp = D3D12_STENCIL_OP_KEEP;
	pipelineStateDesc.DepthStencilState.BackFace.StencilDepthFailOp = D3D12_STENCIL_OP_KEEP;
	pipelineStateDesc.DepthStencilState.BackFace.StencilPassOp = D3D12_STENCIL_OP_KEEP;
	pipelineStateDesc.DepthStencilState.BackFace.StencilFunc = D3D12_COMPARISON_FUNC_ALWAYS;

	pipelineStateDesc.DSVFormat = DXGI_FORMAT_D32_FLOAT;




	ComPtr<ID3D12PipelineState> pipelineState;
	HRESULT hr = m_Device->CreateGraphicsPipelineState(&pipelineStateDesc, IID_PPV_ARGS(&pipelineState));
	if (FAILED(hr)) {
		// ルートシグネチャと合わないレジスタを使ったシェーダーなど。呼び出し側は nullptr なら描画を飛ばす
		Log::Write(Log::Level::Error, std::string("Failed to create pipeline state: ") + ShaderFile + " (" + vsEntry + ", " + psEntry + ") " + Log::FormatHresult(hr));
		return nullptr;
	}

	// 自動的にHLSLのメタデータをパースして登録する
	if (pipelineState) {
		ShaderMetadata meta = ParseShaderMetadata(ShaderFile);
		m_ShaderMetadataMap[meta.shaderName] = meta;
	}

	return pipelineState;
}








unsigned int RenderManager::CreateShaderResourceView(ID3D12Resource* Resource)
{

	unsigned int index = m_SRVAllocator.Allocate();



	D3D12_CPU_DESCRIPTOR_HANDLE handle = m_SRVAllocator.GetHeap()->GetCPUDescriptorHandleForHeapStart();
	unsigned int size = m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
	handle.ptr += size * index;

	if (!Resource)
	{
		return index;
	}

	D3D12_RESOURCE_DESC resDesc = Resource->GetDesc();

	D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
	srvDesc.Format = resDesc.Format;
	srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
	srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
	srvDesc.Texture2D.MipLevels = resDesc.MipLevels;


	m_Device->CreateShaderResourceView(Resource, &srvDesc, handle);


	return index;
}


// 指定indexにSRVを作る（プールを消費しない。ブロックスロット用）
void RenderManager::CreateShaderResourceViewAt(unsigned int index, ID3D12Resource* Resource)
{
	if (!Resource) return;

	D3D12_CPU_DESCRIPTOR_HANDLE handle = m_SRVAllocator.GetHeap()->GetCPUDescriptorHandleForHeapStart();
	unsigned int size = m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
	handle.ptr += size * index;

	D3D12_RESOURCE_DESC resDesc = Resource->GetDesc();

	D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
	srvDesc.Format = resDesc.Format;
	srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
	srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
	srvDesc.Texture2D.MipLevels = resDesc.MipLevels;

	m_Device->CreateShaderResourceView(Resource, &srvDesc, handle);
}

// 指定indexに3DテクスチャのSRVを作る（space1 の 3D ノイズスロット用）
void RenderManager::CreateShaderResourceView3DAt(unsigned int index, ID3D12Resource* Resource)
{
	if (!Resource) return;

	D3D12_CPU_DESCRIPTOR_HANDLE handle = m_SRVAllocator.GetHeap()->GetCPUDescriptorHandleForHeapStart();
	unsigned int size = m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
	handle.ptr += size * index;

	D3D12_RESOURCE_DESC resDesc = Resource->GetDesc();

	D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
	srvDesc.Format = resDesc.Format;
	srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
	srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
	srvDesc.Texture3D.MipLevels = resDesc.MipLevels;
	srvDesc.Texture3D.MostDetailedMip = 0;
	srvDesc.Texture3D.ResourceMinLODClamp = 0.0f;

	m_Device->CreateShaderResourceView(Resource, &srvDesc, handle);
}

// 連続8枠を確保し、全スロットをダミーSRVで初期化。先頭indexを返す
unsigned int RenderManager::AllocateMaterialTextureBlock()
{
	if (m_MaterialBlockPool.empty()) {
		// 呼び出し側はブロックを持たず、既定ブロック（全スロット白）で描く
		Log::Write(Log::Level::Error, "Material texture block pool exhausted (max " + std::to_string(MATERIAL_BLOCK_MAX) + " materials with textures)");
		return Types::INVALID_DESCRIPTOR_INDEX;
	}
	unsigned int base = m_MaterialBlockPool.front();
	m_MaterialBlockPool.pop_front();

	// 全スロットをダミーで埋める（未割当スロットを安全にサンプルできるように）
	for (unsigned int s = 0; s < MATERIAL_TEX_SLOTS; s++) {
		// 初回の描画前は白がまだない。そのときは何もしない（CreateShaderResourceViewAt が null を無視する）
		CreateShaderResourceViewAt(base + s, m_WhiteTexture ? m_WhiteTexture->Resource.Get() : nullptr);
	}
	return base;
}

void RenderManager::FreeMaterialTextureBlock(unsigned int blockBase)
{
	m_MaterialBlockPool.push_back(blockBase);
}

// ブロックの指定スロットを実テクスチャのSRVで上書き
void RenderManager::SetMaterialBlockSlot(unsigned int blockBase, unsigned int slot, ID3D12Resource* Resource)
{
	if (slot >= MATERIAL_TEX_SLOTS) return;
	ID3D12Resource* res = Resource ? Resource : (m_WhiteTexture ? m_WhiteTexture->Resource.Get() : nullptr);
	CreateShaderResourceViewAt(blockBase + slot, res);
}

// space1テーブルをバインド（ブロック先頭ハンドルを丸ごと）
void RenderManager::SetMaterialTextureTable(unsigned int blockBase)
{
	D3D12_GPU_DESCRIPTOR_HANDLE handle = m_SRVAllocator.GetHeap()->GetGPUDescriptorHandleForHeapStart();
	unsigned int size = m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
	handle.ptr += size * blockBase;

	m_GraphicsCommandList->SetGraphicsRootDescriptorTable(MATERIAL_TEX_ROOT_PARAM, handle);
}

// 1x1 RGBA8 の単色テクスチャを作る（コマンドリスト記録中に呼ぶ）
std::unique_ptr<TEXTURE> RenderManager::CreateSolidTexture(const uint8_t (&pixel)[4], ComPtr<ID3D12Resource>& upload)
{
	auto texture = std::make_unique<TEXTURE>();

	// DEFAULTヒープのテクスチャ本体（COPY_DEST）
	auto texProp = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
	auto texDesc = CD3DX12_RESOURCE_DESC::Tex2D(DXGI_FORMAT_R8G8B8A8_UNORM, 1, 1, 1, 1);

	HRESULT hr = m_Device->CreateCommittedResource(&texProp, D3D12_HEAP_FLAG_NONE, &texDesc,
		D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&texture->Resource));
	Log::ThrowIfFailed(hr, "CreateCommittedResource of the solid texture failed");

	// アップロードバッファ（GPUがコピーを消費するまで保持する必要があるため呼び出し側のメンバに保存）
	UINT64 reqSize = GetRequiredIntermediateSize(texture->Resource.Get(), 0, 1);
	auto upProp = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD);
	auto upDesc = CD3DX12_RESOURCE_DESC::Buffer(reqSize);
	hr = m_Device->CreateCommittedResource(&upProp, D3D12_HEAP_FLAG_NONE, &upDesc,
		D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&upload));
	Log::ThrowIfFailed(hr, "CreateCommittedResource of the solid texture upload buffer failed");

	D3D12_SUBRESOURCE_DATA sub{};
	sub.pData = pixel;
	sub.RowPitch = 4;   // 1px * 4byte
	sub.SlicePitch = 4;

	UpdateSubresources(m_GraphicsCommandList.Get(), texture->Resource.Get(), upload.Get(),
		0, 0, 1, &sub);

	// VS（t9 未ベイク時のダミー等）からも安全にサンプルできるよう ALL_SHADER_RESOURCE へ遷移する
	auto trans = CD3DX12_RESOURCE_BARRIER::Transition(
		texture->Resource.Get(),
		D3D12_RESOURCE_STATE_COPY_DEST,
		D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);
	m_GraphicsCommandList->ResourceBarrier(1, &trans);

	texture->SRVIndex = CreateShaderResourceView(texture->Resource.Get());
	return texture;
}

namespace {
	// 3D ノイズテクスチャの大きさと、ノイズの周期（格子の数）。Common.hlsli の NOISE_3D_PERIOD と一致させること
	constexpr unsigned int kNoise3DSize = 128;
	constexpr int kNoise3DPeriod = 32;

	// improved Perlin の補間曲線 6t^5 - 15t^4 + 10t^3
	float NoiseFade(float t) {
		return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
	}

	// improved Perlin の 12 方向の勾配と (x, y, z) の内積
	float NoiseGrad(int hash, float x, float y, float z) {
		const int h = hash & 15;
		const float u = (h < 8) ? x : y;
		const float v = (h < 4) ? y : ((h == 12 || h == 14) ? x : z);
		return ((h & 1) ? -u : u) + ((h & 2) ? -v : v);
	}

	// period 格子ごとにくり返すグラディエントノイズ（おおむね -1..1）
	float TileablePerlin(float x, float y, float z, int period, const int (&perm)[256]) {
		const int xi = static_cast<int>(std::floor(x));
		const int yi = static_cast<int>(std::floor(y));
		const int zi = static_cast<int>(std::floor(z));
		const float xf = x - xi;
		const float yf = y - yi;
		const float zf = z - zi;

		auto wrap = [period](int i) { const int r = i % period; return (r < 0) ? r + period : r; };
		const int x0 = wrap(xi), x1 = wrap(xi + 1);
		const int y0 = wrap(yi), y1 = wrap(yi + 1);
		const int z0 = wrap(zi), z1 = wrap(zi + 1);
		auto hash = [&perm](int a, int b, int c) { return perm[(perm[(perm[a & 255] + b) & 255] + c) & 255]; };

		const float u = NoiseFade(xf);
		const float v = NoiseFade(yf);
		const float w = NoiseFade(zf);

		auto lerp = [](float a, float b, float t) { return a + (b - a) * t; };
		const float x00 = lerp(NoiseGrad(hash(x0, y0, z0), xf, yf, zf),        NoiseGrad(hash(x1, y0, z0), xf - 1, yf, zf),        u);
		const float x10 = lerp(NoiseGrad(hash(x0, y1, z0), xf, yf - 1, zf),    NoiseGrad(hash(x1, y1, z0), xf - 1, yf - 1, zf),    u);
		const float x01 = lerp(NoiseGrad(hash(x0, y0, z1), xf, yf, zf - 1),    NoiseGrad(hash(x1, y0, z1), xf - 1, yf, zf - 1),    u);
		const float x11 = lerp(NoiseGrad(hash(x0, y1, z1), xf, yf - 1, zf - 1), NoiseGrad(hash(x1, y1, z1), xf - 1, yf - 1, zf - 1), u);
		return lerp(lerp(x00, x10, v), lerp(x01, x11, v), w);
	}

	// セルごとの乱数（0..1 を3つ）。Worley の特徴点の位置に使う
	void CellRandom3(int x, int y, int z, float (&out)[3]) {
		uint32_t h = static_cast<uint32_t>(x) * 73856093u ^ static_cast<uint32_t>(y) * 19349663u ^ static_cast<uint32_t>(z) * 83492791u;
		for (float& o : out) {
			// PCG の出力関数で混ぜる
			h = h * 747796405u + 2891336453u;
			uint32_t word = ((h >> ((h >> 28u) + 4u)) ^ h) * 277803737u;
			word = (word >> 22u) ^ word;
			o = static_cast<float>(word) * (1.0f / 4294967296.0f);
		}
	}

	// period セルごとにくり返す Worley（セル）ノイズ。各セルに特徴点を1つ置き、最も近い特徴点までの距離（F1）を
	// 反転して返す（特徴点の上で 1、セルの境目に近いほど 0 に近い）。距離はセル単位で、1 を超えたら 0
	float TileableWorley(float x, float y, float z, int period) {
		const int xi = static_cast<int>(std::floor(x));
		const int yi = static_cast<int>(std::floor(y));
		const int zi = static_cast<int>(std::floor(z));
		auto wrap = [period](int i) { const int r = i % period; return (r < 0) ? r + period : r; };

		float best = 1e9f;
		for (int dz = -1; dz <= 1; ++dz) {
			for (int dy = -1; dy <= 1; ++dy) {
				for (int dx = -1; dx <= 1; ++dx) {
					const int cx = xi + dx, cy = yi + dy, cz = zi + dz;
					// 乱数は周期で折り返したセル番号から引く（くり返しの継ぎ目をなくす）。位置は折り返さない
					float r[3];
					CellRandom3(wrap(cx), wrap(cy), wrap(cz), r);
					const float px = cx + r[0] - x;
					const float py = cy + r[1] - y;
					const float pz = cz + r[2] - z;
					best = (std::min)(best, px * px + py * py + pz * pz); // Windows.h の min マクロを避けるため括弧で囲む
				}
			}
		}
		return 1.0f - (std::min)(std::sqrt(best), 1.0f);
	}
}

// タイル可能なノイズの 3D テクスチャ（R16G16_UNORM）
//   R: グラディエントノイズ（improved Perlin。-1..1 を 0..1 にして保存）
//   G: Worley（反転した F1。0..1）
// kNoise3DSize^3 テクセルに kNoise3DPeriod 格子（セル）を入れる（1 格子 = 4 テクセル）。WRAP でサンプルすると継ぎ目なくくり返す
std::unique_ptr<TEXTURE> RenderManager::CreateNoiseTexture3D(ComPtr<ID3D12Resource>& upload)
{
	// 毎回同じ模様になるよう、乱数の種は固定する
	int perm[256];
	std::iota(std::begin(perm), std::end(perm), 0);
	std::mt19937 rng(20261116u);
	std::shuffle(std::begin(perm), std::end(perm), rng);

	const unsigned int size = kNoise3DSize;
	std::vector<uint16_t> texels(static_cast<size_t>(size) * size * size * 2); // RG
	const float toLattice = static_cast<float>(kNoise3DPeriod) / static_cast<float>(size);

	// z の層ごとに複数スレッドで分けて計算する（Worley は1テクセルで27セルを調べるので重い）
	auto fillSlices = [&](unsigned int firstZ, unsigned int strideZ) {
		for (unsigned int z = firstZ; z < size; z += strideZ) {
			for (unsigned int y = 0; y < size; ++y) {
				for (unsigned int x = 0; x < size; ++x) {
					// テクセルの中心で求める（シェーダーは uv = 格子座標 / 周期 でサンプルする）
					const float lx = (x + 0.5f) * toLattice;
					const float ly = (y + 0.5f) * toLattice;
					const float lz = (z + 0.5f) * toLattice;
					const float perlin = std::clamp(TileablePerlin(lx, ly, lz, kNoise3DPeriod, perm) * 0.5f + 0.5f, 0.0f, 1.0f);
					const float worley = TileableWorley(lx, ly, lz, kNoise3DPeriod);
					const size_t index = ((static_cast<size_t>(z) * size + y) * size + x) * 2;
					texels[index + 0] = static_cast<uint16_t>(perlin * 65535.0f + 0.5f);
					texels[index + 1] = static_cast<uint16_t>(worley * 65535.0f + 0.5f);
				}
			}
		}
	};

	const unsigned int threadCount = std::clamp(std::thread::hardware_concurrency(), 1u, 16u);
	std::vector<std::thread> threads;
	threads.reserve(threadCount - 1);
	for (unsigned int t = 1; t < threadCount; ++t) {
		threads.emplace_back(fillSlices, t, threadCount);
	}
	fillSlices(0, threadCount); // このスレッドも1本分を受け持つ
	for (auto& thread : threads) {
		thread.join();
	}

	auto texture = std::make_unique<TEXTURE>();

	auto texProp = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
	auto texDesc = CD3DX12_RESOURCE_DESC::Tex3D(DXGI_FORMAT_R16G16_UNORM, size, size, static_cast<UINT16>(size), 1);
	HRESULT hr = m_Device->CreateCommittedResource(&texProp, D3D12_HEAP_FLAG_NONE, &texDesc,
		D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&texture->Resource));
	Log::ThrowIfFailed(hr, "CreateCommittedResource of the 3D noise texture failed");
	texture->Resource->SetName(L"NoiseTexture3D");

	// アップロードバッファ（GPUがコピーを消費するまで保持する必要があるため呼び出し側のメンバに保存）
	UINT64 reqSize = GetRequiredIntermediateSize(texture->Resource.Get(), 0, 1);
	auto upProp = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD);
	auto upDesc = CD3DX12_RESOURCE_DESC::Buffer(reqSize);
	hr = m_Device->CreateCommittedResource(&upProp, D3D12_HEAP_FLAG_NONE, &upDesc,
		D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&upload));
	Log::ThrowIfFailed(hr, "CreateCommittedResource of the 3D noise texture upload buffer failed");

	D3D12_SUBRESOURCE_DATA sub{};
	sub.pData = texels.data();
	sub.RowPitch = static_cast<LONG_PTR>(size) * sizeof(uint16_t) * 2;       // RG
	sub.SlicePitch = static_cast<LONG_PTR>(size) * size * sizeof(uint16_t) * 2;
	// UpdateSubresources はここでアップロードバッファへ書き写すので、texels はこの関数を抜けたら捨ててよい
	UpdateSubresources(m_GraphicsCommandList.Get(), texture->Resource.Get(), upload.Get(), 0, 0, 1, &sub);

	auto trans = CD3DX12_RESOURCE_BARRIER::Transition(
		texture->Resource.Get(),
		D3D12_RESOURCE_STATE_COPY_DEST,
		D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
	m_GraphicsCommandList->ResourceBarrier(1, &trans);

	// CreateShaderResourceView は Texture2D 用なので、3D の SRV はここで作る
	texture->SRVIndex = m_SRVAllocator.Allocate();
	D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
	srvDesc.Format = DXGI_FORMAT_R16G16_UNORM;
	srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
	srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
	srvDesc.Texture3D.MipLevels = 1;
	m_Device->CreateShaderResourceView(texture->Resource.Get(), &srvDesc, m_SRVAllocator.GetCPUHandle(texture->SRVIndex));

	return texture;
}

// フォールバックテクスチャ＆既定ブロックを遅延生成（コマンドリスト記録中に呼ぶ）
void RenderManager::EnsureMaterialTextureSetup()
{
	if (m_MaterialTexInitialized) return;
	m_MaterialTexInitialized = true;

	// 白（中立。未割当スロットはサンプルしても見た目を変えない）
	const uint8_t white[4] = { 255, 255, 255, 255 };
	m_WhiteTexture = CreateSolidTexture(white, m_WhiteUpload);

	// 黒（環境マップがないときに環境光を足さない・未ベイクハイトマップの 0.0 ダミー兼用）
	const uint8_t black[4] = { 0, 0, 0, 255 };
	m_BlackTexture = CreateSolidTexture(black, m_BlackUpload);

	// フラット上向き法線 (0, 1, 0) を N*0.5+0.5 で格納したダミー（未ベイク法線マップ用）
	const uint8_t flatNormal[4] = { 128, 255, 128, 255 };
	m_FlatNormalTexture = CreateSolidTexture(flatNormal, m_FlatNormalUpload);

	// 3D ノイズ（t8）
	m_NoiseTexture3D = CreateNoiseTexture3D(m_NoiseUpload);

	// 既定ブロックを確保（全スロット=白）
	m_DefaultMaterialBlock = AllocateMaterialTextureBlock();
	if (m_DefaultMaterialBlock == Types::INVALID_DESCRIPTOR_INDEX) {
		// 枯渇時の代わりに使うブロックなので、これがないと続けられない
		throw std::runtime_error("Failed to allocate the default material texture block");
	}
}

// GPU使用中の可能性があるテクスチャをフェンス通過まで保持してから解放する
void RenderManager::DeferReleaseTexture(std::shared_ptr<Types::TEXTURE> tex)
{
	if (!tex) return;
	// 記録中フレーム＋飛行中フレームをまたいで安全に保持するため +2 のマージン
	m_PendingReleaseTextures.Push(std::move(tex), m_FenceValue + 2);
}

void RenderManager::DeferRelease(std::shared_ptr<void> object)
{
	if (!object) return;
	// DeferReleaseTexture と同じマージン
	m_PendingReleaseObjects.Push(std::move(object), m_FenceValue + 2);
}


D3D12_GPU_DESCRIPTOR_HANDLE RenderManager::GetShaderResourceViewHandle(unsigned int SRVIndex)
{
	D3D12_GPU_DESCRIPTOR_HANDLE handle = m_SRVAllocator.GetHeap()->GetGPUDescriptorHandleForHeapStart();
	unsigned int size = m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
	handle.ptr += size * SRVIndex;

	return handle;
}


void RenderManager::ReleaseShaderResourceView(unsigned int SRVIndex)
{
	m_SRVAllocator.Free(SRVIndex);
}





unsigned int RenderManager::CreateRenderTargetView(ID3D12Resource* Resource, unsigned int MipLevel)
{
	unsigned int index = m_RTVAllocator.Allocate();



	D3D12_CPU_DESCRIPTOR_HANDLE handle = m_RTVAllocator.GetHeap()->GetCPUDescriptorHandleForHeapStart();
	unsigned int size = m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
	handle.ptr += size * index;


	m_Device->CreateRenderTargetView(Resource, nullptr, handle);


	return index;
}


D3D12_CPU_DESCRIPTOR_HANDLE RenderManager::GetRenderTargetViewHandle(unsigned int RTVIndex)
{

	D3D12_CPU_DESCRIPTOR_HANDLE handle = m_RTVAllocator.GetHeap()->GetCPUDescriptorHandleForHeapStart();
	unsigned int size = m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
	handle.ptr += size * RTVIndex;

	return handle;
}



void RenderManager::ReleaseRenderTargetView(unsigned int SRVIndex)
{
	m_RTVAllocator.Free(SRVIndex);
}





std::unique_ptr<RENDER_TARGET> RenderManager::CreateRenderTarget(unsigned int Width, unsigned int Height, DXGI_FORMAT Format, const FLOAT* ClearColor, unsigned int MipLeve)
{
	return RenderTargetFactory::Create(m_Device.Get(), m_SRVAllocator, m_RTVAllocator, Width, Height, Format, ClearColor, MipLeve);
}

void EngineCore::Render::RenderManager::CreateRenderTarget() {
	m_RenderTargetManager.CreateBackBufferTargets(m_Device.Get(), m_SwapChain.Get());
}







bool RenderManager::IsValidConstantSize(size_t Size)
{
	return Size > 0 && Size <= ConstantBufferRing::SLOT_SIZE;
}

// 大きさが不正なら false を返し、何もしない。毎フレーム呼ばれるのでログは出さない
// （マテリアルの定数は Material::SetShader で記録する）
bool RenderManager::SetConstant(CONSTANT_TYPE Type, const void* Constant, unsigned int Size)
{
	if (!Constant || !IsValidConstantSize(Size)) {
		return false;
	}

	// 現在描画中のビュー／ライト行列を保存する（定数バッファには HLSL 用に転置済み行列が入るため、転置を戻して標準規約で保持）
	if (Type == CONSTANT_TYPE::CAMERA && Size >= sizeof(CAMERA_CONSTANT)) {
		const auto* cam = static_cast<const CAMERA_CONSTANT*>(Constant);
		// SpriteRenderer 等の 2D 正射影カメラ（Position.w == 0）で 3D カメラ状態を上書きしない
		if (cam->Position.w != 0.0f) {
			XMStoreFloat4x4(&m_CurrentViewMatrix, XMMatrixTranspose(XMLoadFloat4x4(&cam->View)));
			XMStoreFloat4x4(&m_CurrentProjectionMatrix, XMMatrixTranspose(XMLoadFloat4x4(&cam->Projection)));
			m_CurrentCameraPosition = DirectX::XMFLOAT3(cam->Position.x, cam->Position.y, cam->Position.z);
		}
	} else if (Type == CONSTANT_TYPE::ENV && Size >= sizeof(ENV_CONSTANT)) {
		const auto* env = static_cast<const ENV_CONSTANT*>(Constant);
		XMStoreFloat4x4(&m_CurrentLightViewMatrix, XMMatrixTranspose(XMLoadFloat4x4(&env->LightView)));
		XMStoreFloat4x4(&m_CurrentLightProjectionMatrix, XMMatrixTranspose(XMLoadFloat4x4(&env->LightProjection)));
	}

	D3D12_GPU_DESCRIPTOR_HANDLE handle = m_ConstantBufferRing.Write(m_RTIndex, Constant, Size);
	m_GraphicsCommandList->SetGraphicsRootDescriptorTable((unsigned int)Type, handle);
	return true;
}

DirectX::XMMATRIX RenderManager::GetCurrentViewProjection() const
{
	return DirectX::XMMatrixMultiply(
		DirectX::XMLoadFloat4x4(&m_CurrentViewMatrix),
		DirectX::XMLoadFloat4x4(&m_CurrentProjectionMatrix));
}

DirectX::XMFLOAT3 RenderManager::GetCurrentCameraPosition() const
{
	return m_CurrentCameraPosition;
}

DirectX::XMMATRIX RenderManager::GetCurrentLightViewProjection() const
{
	return DirectX::XMMatrixMultiply(
		DirectX::XMLoadFloat4x4(&m_CurrentLightViewMatrix),
		DirectX::XMLoadFloat4x4(&m_CurrentLightProjectionMatrix));
}

unsigned int RenderManager::GetCurrentShadowCascade() const
{
	return m_CurrentShadowCascade;
}





void RenderManager::SetTexture(TEXTURE_TYPE Type, const TEXTURE* Texture)
{

	D3D12_GPU_DESCRIPTOR_HANDLE handle = m_SRVAllocator.GetHeap()->GetGPUDescriptorHandleForHeapStart();
	unsigned int size = m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
	handle.ptr += size * Texture->SRVIndex;

	m_GraphicsCommandList->SetGraphicsRootDescriptorTable((unsigned int)Type, handle);

}



void RenderManager::SetTexture(TEXTURE_TYPE Type, const RENDER_TARGET* Texture)
{

	D3D12_GPU_DESCRIPTOR_HANDLE handle = m_SRVAllocator.GetHeap()->GetGPUDescriptorHandleForHeapStart();
	unsigned int size = m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
	handle.ptr += size * Texture->SRVIndex;

	m_GraphicsCommandList->SetGraphicsRootDescriptorTable((unsigned int)Type, handle);

}




// 失敗したら（頂点 0 個を含む）ログに記録して nullptr を返す
std::unique_ptr<VERTEX_BUFFER> RenderManager::CreateVertexBuffer(unsigned int Stride, unsigned int Size)
{
	if (Stride == 0 || Size == 0) {
		Log::Write(Log::Level::Error, "Failed to create vertex buffer: empty (stride " + std::to_string(Stride) + ", count " + std::to_string(Size) + ")");
		return nullptr;
	}

	std::unique_ptr<VERTEX_BUFFER> vertexBuffer = std::make_unique<VERTEX_BUFFER>();

	auto prop = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD);
	auto buf = CD3DX12_RESOURCE_DESC::Buffer(Stride * Size);
	HRESULT hr = m_Device->CreateCommittedResource(&prop,
													D3D12_HEAP_FLAG_NONE,
													&buf,
													D3D12_RESOURCE_STATE_GENERIC_READ,
													nullptr,
													IID_PPV_ARGS(&vertexBuffer->Resource));
	if (FAILED(hr)) {
		Log::Write(Log::Level::Error, "Failed to create vertex buffer (count " + std::to_string(Size) + ") " + Log::FormatHresult(hr));
		return nullptr;
	}


	vertexBuffer->Stride = Stride;
	vertexBuffer->Size = Size;


	return std::move(vertexBuffer);
}

void RenderManager::RecordBufferUploadNow(ID3D12Resource* dstResource, ComPtr<ID3D12Resource> stagingResource, UINT64 byteSize, D3D12_RESOURCE_STATES afterState)
{
	// DEFAULT バッファは COMMON で作成されており、CopyBufferRegion により暗黙的に COPY_DEST へ昇格する
	m_GraphicsCommandList->CopyBufferRegion(dstResource, 0, stagingResource.Get(), 0, byteSize);

	auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(
		dstResource,
		D3D12_RESOURCE_STATE_COPY_DEST,
		afterState);
	m_GraphicsCommandList->ResourceBarrier(1, &barrier);

	// GPU がコピーを完了するまで転送元・転送先リソースの両方を保持する
	struct UploadResourcesHolder {
		ComPtr<ID3D12Resource> dst;
		ComPtr<ID3D12Resource> staging;
	};
	auto holder = std::make_shared<UploadResourcesHolder>();
	holder->dst = dstResource;
	holder->staging = std::move(stagingResource);
	DeferRelease(std::move(holder));
	m_HasRecordedUploads = true;
}

void RenderManager::FlushPendingBufferUploads()
{
	if (!m_IsCommandListOpen || m_PendingBufferUploads.empty()) {
		return;
	}

	auto uploads = std::move(m_PendingBufferUploads);
	m_PendingBufferUploads.clear();

	for (auto& upload : uploads) {
		if (!upload.dstResource || !upload.stagingResource || upload.size == 0) {
			continue;
		}
		RecordBufferUploadNow(upload.dstResource.Get(), std::move(upload.stagingResource), upload.size, upload.afterState);
	}
}

std::unique_ptr<VERTEX_BUFFER> RenderManager::CreateStaticVertexBuffer(unsigned int Stride, unsigned int Count, const void* Data)
{
	if (Stride == 0 || Count == 0 || !Data) {
		Log::Write(Log::Level::Error, "Failed to create static vertex buffer: invalid arguments (stride " + std::to_string(Stride) + ", count " + std::to_string(Count) + ")");
		return nullptr;
	}

	const UINT64 byteSize = static_cast<UINT64>(Stride) * static_cast<UINT64>(Count);
	auto vertexBuffer = std::make_unique<VERTEX_BUFFER>();

	auto defaultProp = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
	auto bufDesc = CD3DX12_RESOURCE_DESC::Buffer(byteSize);
	HRESULT hr = m_Device->CreateCommittedResource(
		&defaultProp,
		D3D12_HEAP_FLAG_NONE,
		&bufDesc,
		D3D12_RESOURCE_STATE_COMMON,
		nullptr,
		IID_PPV_ARGS(&vertexBuffer->Resource));
	if (FAILED(hr)) {
		Log::Write(Log::Level::Error, "Failed to create static vertex buffer (count " + std::to_string(Count) + ") " + Log::FormatHresult(hr));
		return nullptr;
	}

	ComPtr<ID3D12Resource> staging;
	auto uploadProp = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD);
	hr = m_Device->CreateCommittedResource(
		&uploadProp,
		D3D12_HEAP_FLAG_NONE,
		&bufDesc,
		D3D12_RESOURCE_STATE_GENERIC_READ,
		nullptr,
		IID_PPV_ARGS(&staging));
	if (FAILED(hr)) {
		Log::Write(Log::Level::Error, "Failed to create static vertex staging buffer (count " + std::to_string(Count) + ") " + Log::FormatHresult(hr));
		return nullptr;
	}

	void* mapped = nullptr;
	D3D12_RANGE readRange{ 0, 0 };
	hr = staging->Map(0, &readRange, &mapped);
	if (FAILED(hr)) {
		Log::Write(Log::Level::Error, "Failed to map static vertex staging buffer " + Log::FormatHresult(hr));
		return nullptr;
	}
	memcpy(mapped, Data, static_cast<size_t>(byteSize));
	staging->Unmap(0, nullptr);

	if (m_IsCommandListOpen) {
		RecordBufferUploadNow(vertexBuffer->Resource.Get(), std::move(staging), byteSize, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
	} else {
		m_PendingBufferUploads.push_back(PendingBufferUpload{
			vertexBuffer->Resource,
			std::move(staging),
			byteSize,
			D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER
		});
	}

	vertexBuffer->Stride = Stride;
	vertexBuffer->Size = Count;
	return vertexBuffer;
}

void RenderManager::SetVertexBuffer(const VERTEX_BUFFER* VertexBuffer)
{

	D3D12_VERTEX_BUFFER_VIEW vertexView{};
	vertexView.BufferLocation = VertexBuffer->Resource->GetGPUVirtualAddress();
	vertexView.StrideInBytes = VertexBuffer->Stride;
	vertexView.SizeInBytes = VertexBuffer->Stride * VertexBuffer->Size;

	m_GraphicsCommandList->IASetVertexBuffers(0, 1, &vertexView);
}






// 失敗したら（インデックス 0 個を含む）ログに記録して nullptr を返す
std::unique_ptr<INDEX_BUFFER> RenderManager::CreateIndexBuffer(unsigned int Size)
{
	if (Size == 0) {
		Log::Write(Log::Level::Error, "Failed to create index buffer: empty");
		return nullptr;
	}

	std::unique_ptr<INDEX_BUFFER> indexBuffer = std::make_unique<INDEX_BUFFER>();

	auto prop = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD);
	auto buf = CD3DX12_RESOURCE_DESC::Buffer(sizeof(unsigned int) * Size);
	HRESULT hr = m_Device->CreateCommittedResource(&prop,
		D3D12_HEAP_FLAG_NONE,
		&buf,
		D3D12_RESOURCE_STATE_GENERIC_READ,
		nullptr,
		IID_PPV_ARGS(&indexBuffer->Resource));
	if (FAILED(hr)) {
		Log::Write(Log::Level::Error, "Failed to create index buffer (count " + std::to_string(Size) + ") " + Log::FormatHresult(hr));
		return nullptr;
	}


	indexBuffer->Size = Size;


	return std::move(indexBuffer);
}

std::unique_ptr<INDEX_BUFFER> RenderManager::CreateStaticIndexBuffer(unsigned int Count, const unsigned int* Data)
{
	if (Count == 0 || !Data) {
		Log::Write(Log::Level::Error, "Failed to create static index buffer: invalid arguments (count " + std::to_string(Count) + ")");
		return nullptr;
	}

	const UINT64 byteSize = static_cast<UINT64>(sizeof(unsigned int)) * static_cast<UINT64>(Count);
	auto indexBuffer = std::make_unique<INDEX_BUFFER>();

	auto defaultProp = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);
	auto bufDesc = CD3DX12_RESOURCE_DESC::Buffer(byteSize);
	HRESULT hr = m_Device->CreateCommittedResource(
		&defaultProp,
		D3D12_HEAP_FLAG_NONE,
		&bufDesc,
		D3D12_RESOURCE_STATE_COMMON,
		nullptr,
		IID_PPV_ARGS(&indexBuffer->Resource));
	if (FAILED(hr)) {
		Log::Write(Log::Level::Error, "Failed to create static index buffer (count " + std::to_string(Count) + ") " + Log::FormatHresult(hr));
		return nullptr;
	}

	ComPtr<ID3D12Resource> staging;
	auto uploadProp = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD);
	hr = m_Device->CreateCommittedResource(
		&uploadProp,
		D3D12_HEAP_FLAG_NONE,
		&bufDesc,
		D3D12_RESOURCE_STATE_GENERIC_READ,
		nullptr,
		IID_PPV_ARGS(&staging));
	if (FAILED(hr)) {
		Log::Write(Log::Level::Error, "Failed to create static index staging buffer (count " + std::to_string(Count) + ") " + Log::FormatHresult(hr));
		return nullptr;
	}

	void* mapped = nullptr;
	D3D12_RANGE readRange{ 0, 0 };
	hr = staging->Map(0, &readRange, &mapped);
	if (FAILED(hr)) {
		Log::Write(Log::Level::Error, "Failed to map static index staging buffer " + Log::FormatHresult(hr));
		return nullptr;
	}
	memcpy(mapped, Data, static_cast<size_t>(byteSize));
	staging->Unmap(0, nullptr);

	if (m_IsCommandListOpen) {
		RecordBufferUploadNow(indexBuffer->Resource.Get(), std::move(staging), byteSize, D3D12_RESOURCE_STATE_INDEX_BUFFER);
	} else {
		m_PendingBufferUploads.push_back(PendingBufferUpload{
			indexBuffer->Resource,
			std::move(staging),
			byteSize,
			D3D12_RESOURCE_STATE_INDEX_BUFFER
		});
	}

	indexBuffer->Size = Count;
	return indexBuffer;
}

void RenderManager::SetIndexBuffer(const INDEX_BUFFER* IndexBuffer)
{

	D3D12_INDEX_BUFFER_VIEW indexView{};
	indexView.BufferLocation = IndexBuffer->Resource->GetGPUVirtualAddress();
	indexView.SizeInBytes = sizeof(unsigned int) * IndexBuffer->Size;
	indexView.Format = DXGI_FORMAT_R32_UINT;
	m_GraphicsCommandList->IASetIndexBuffer(&indexView);

}







// PSO がない（シェーダーの失敗など）ときは false を返し、何もしない。失敗は作成時にログへ記録済みなので、ここでは記録しない
bool RenderManager::SetPipelineState(const char* PiplineName)
{
	auto it = m_PipelineState.find(PiplineName);
	if (it == m_PipelineState.end()) {
		return false;
	}
	return SetPipelineState(it->second.Get());
}

bool RenderManager::SetPipelineState(ID3D12PipelineState* pipeline)
{
	if (!pipeline) {
		return false;
	}

	if (m_LastBoundPSO != pipeline) {
		m_LastBoundPSO = pipeline;
		m_RenderStats.RecordPsoBind();
	}

	m_GraphicsCommandList->SetPipelineState(pipeline);
	return true;
}

std::string RenderManager::MakePipelineKey(const std::string& shaderFile, RenderPassType passType, const char* vsEntry, const char* psEntry, CullMode cullMode, bool wireframe)
{
	// 先頭は "shaderFile|" のまま（ReloadPipeline が前方一致で同じファイルの PSO を全部捨てる）
	return shaderFile + "|" + std::to_string(static_cast<int>(passType)) + "|" + vsEntry + "|" + psEntry + "|" + std::to_string(static_cast<int>(cullMode)) + "|" + (wireframe ? "1" : "0");
}

ComPtr<ID3D12PipelineState> RenderManager::CreatePipelineForPass(const std::string& shaderFile, RenderPassType passType, const char* vsEntry, const char* psEntry, CullMode cullMode, bool wireframe)
{
	// G-Buffer へ書くパスだけMRT4枚（Color/Normal/Material/Emission）、それ以外は1枚
	if (passType == RenderPassType::DeferredOpaque) {
		return CreatePipeline(shaderFile.c_str(), RenderTargetManager::GBUFFER_FORMATS, RenderTargetManager::GBUFFER_COUNT, passType, vsEntry, psEntry, cullMode, wireframe);
	}

	DXGI_FORMAT RTVFormats[] = { DXGI_FORMAT_R16G16B16A16_FLOAT };
	return CreatePipeline(shaderFile.c_str(), RTVFormats, _countof(RTVFormats), passType, vsEntry, psEntry, cullMode, wireframe);
}

ID3D12PipelineState* RenderManager::GetOrCreatePipeline(const std::string& shaderFile, RenderPassType passType, const char* vsEntry, const char* psEntry, CullMode cullMode, bool wireframe)
{
	const bool effectiveWireframe = wireframe || (m_SceneDebugMode == SceneDebugMode::Wireframe && passType != RenderPassType::PostProcess);
	std::string key = MakePipelineKey(shaderFile, passType, vsEntry, psEntry, cullMode, effectiveWireframe);
	auto it = m_PipelineCache.find(key);
	if (it != m_PipelineCache.end()) {
		return it->second.Get();
	}

	// 失敗(nullptr)もキャッシュして、毎フレームのコンパイルエラー連発を防ぐ
	ComPtr<ID3D12PipelineState> pipeline = CreatePipelineForPass(shaderFile, passType, vsEntry, psEntry, cullMode, effectiveWireframe);
	m_PipelineCache[key] = pipeline;
	return pipeline.Get();
}

bool RenderManager::HasShadowEntry(const std::string& shaderFile)
{
	// 製品では .hlsl が無いので、ShaderCompiler.exe がエントリごとに書き出した .cso があるかで判断する
	if (EngineCore::ResourcePath::GetLayout() == EngineCore::ResourcePath::Layout::Distribution) {
		std::error_code ec;
		return std::filesystem::exists(EngineCore::ResourcePath::CompiledShader(shaderFile, "vtxShadow"), ec)
			&& std::filesystem::exists(EngineCore::ResourcePath::CompiledShader(shaderFile, "pixShadow"), ec);
	}

	std::ifstream file(std::filesystem::path(reinterpret_cast<const char8_t*>(shaderFile.c_str())));
	if (!file) {
		return false;
	}

	// 識別子として現れればよい（コメント内の言及まで厳密には除かない。誤検出してもコンパイル失敗→共通の Shadow PSO に戻るだけ）
	auto isIdentChar = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
	auto containsWord = [&](const std::string& line, const char* word) {
		const size_t length = std::char_traits<char>::length(word);
		for (size_t pos = line.find(word); pos != std::string::npos; pos = line.find(word, pos + 1)) {
			const bool startOk = pos == 0 || !isIdentChar(line[pos - 1]);
			const bool endOk = pos + length >= line.size() || !isIdentChar(line[pos + length]);
			if (startOk && endOk) return true;
		}
		return false;
	};

	bool hasVertex = false;
	bool hasPixel = false;
	std::string line;
	while (std::getline(file, line) && !(hasVertex && hasPixel)) {
		hasVertex = hasVertex || containsWord(line, "vtxShadow");
		hasPixel = hasPixel || containsWord(line, "pixShadow");
	}
	return hasVertex && hasPixel;
}

ID3D12PipelineState* RenderManager::GetOrCreateShadowPipeline(const std::string& shaderFile)
{
	if (shaderFile.empty()) {
		return nullptr;
	}

	auto it = m_ShadowEntryCache.find(shaderFile);
	if (it == m_ShadowEntryCache.end()) {
		it = m_ShadowEntryCache.emplace(shaderFile, HasShadowEntry(shaderFile)).first;
	}
	if (!it->second) {
		return nullptr;
	}

	// シャドウアトラスは R16G16B16A16_FLOAT 1枚・深度テストと書き込みあり・ブレンドなし。
	// ForwardOpaque の PSO 設定がこれと一致するので、パス種別はそれを使う（エントリ名が違うのでキャッシュのキーは別になる）。
	// カリングは共通の "Shadow" PSO と同じ Back
	return GetOrCreatePipeline(shaderFile, RenderPassType::ForwardOpaque, "vtxShadow", "pixShadow", CullMode::Back);
}

bool RenderManager::ReloadPipeline(const std::string& shaderFile, RenderPassType passType, CullMode cullMode)
{
	// 失敗したときは既存PSOを残す（直すまで前の見た目で描き続ける）
	ComPtr<ID3D12PipelineState> pipeline = CreatePipelineForPass(shaderFile, passType, "vtx", "pix", cullMode);
	if (!pipeline) {
		return false;
	}

	// 同じファイルの他のパス種別・CullMode も古いので捨てる。次の要求時に作り直される
	// 影用の入口の有無も変わり得るので調べ直す（影用 PSO も下のループで捨てられる）
	m_ShadowEntryCache.erase(shaderFile);
	const std::string prefix = shaderFile + "|";
	for (auto it = m_PipelineCache.begin(); it != m_PipelineCache.end();) {
		if (it->first.compare(0, prefix.size(), prefix) == 0) {
			// 次に提出される予定のフェンス値を紐付けて退避させる
			if (it->second) {
				m_PendingReleasePSOs.Push(it->second, m_FenceValue + 1);
			}
			it = m_PipelineCache.erase(it);
		} else {
			++it;
		}
	}

	m_PipelineCache[MakePipelineKey(shaderFile, passType, "vtx", "pix", cullMode)] = pipeline;
	return true;
}

void RenderManager::ClearCustomPipelines()
{
	m_PipelineCache.clear();
	m_ShaderMetadataMap.clear();
	m_ShadowEntryCache.clear();
	m_PendingReleasePSOs.ReleaseCompleted(UINT64_MAX);
	m_LastBoundPSO = nullptr;
}

const ShaderMetadata* RenderManager::EnsureShaderMetadata(const std::string& shaderFile)
{
	const std::string name = std::filesystem::path(shaderFile).stem().string();
	auto it = m_ShaderMetadataMap.find(name);
	if (it != m_ShaderMetadataMap.end()) {
		return &it->second;
	}

	ShaderMetadata meta = ParseShaderMetadata(shaderFile);
	auto& slot = m_ShaderMetadataMap[meta.shaderName];
	slot = std::move(meta);
	return &slot;
}

void RenderManager::CleanUpRenderTarget() {
	WaitGPU();
	m_RenderTargetManager.ResetBackBuffer();
}

void RenderManager::Resize(unsigned int Width, unsigned int Height) {
	m_RenderTargetManager.Resize(Width, Height);
}

void EngineCore::Render::RenderManager::ResizeTarget(RENDER_TARGET_TYPE type, unsigned int width, unsigned int height) {
	m_RenderTargetManager.ResizeTarget(type, width, height);
}

void EngineCore::Render::RenderManager::ApplyPendingResizes() {
	if (!m_RenderTargetManager.HasPendingResize()) return;

	m_GpuProfiler.InvalidateAllSlots();

	bool wasSwapChainResize = m_RenderTargetManager.HasPendingSwapChainResize();

	// Close command list first to release all state cache references
	HRESULT closeHr = m_GraphicsCommandList->Close();
	Log::ThrowIfFailed(closeHr, "Command list Close before resize failed");
	m_IsCommandListOpen = false;

	// Update 中などに静的 VB/IB のコピーが記録されていた場合、破棄せず実行して GPU 完了を待つ
	if (m_HasRecordedUploads) {
		ID3D12CommandList* const commandLists[1] = { m_GraphicsCommandList.Get() };
		m_CommandQueue->ExecuteCommandLists(1, commandLists);
		m_HasRecordedUploads = false;
	}

	// Wait for GPU to ensure we can safely reset and recreate swap chain / view resources
	WaitGPU();

	m_RenderTargetManager.ApplyPendingResizes(m_Device.Get(), m_SwapChain.Get(), m_SRVAllocator, m_RTVAllocator, m_BackBufferWidth, m_BackBufferHeight);

	if (wasSwapChainResize) {
		m_RTIndex = m_SwapChain->GetCurrentBackBufferIndex();

		// Force reset all command allocators to ensure they are 100% clean and free of pending graphics commands
		for (int i = 0; i < 2; i++) {
			m_GraphicsCommandAllocator[i]->Reset();
			m_Frame[i] = 0; // Clear recorded GPU fence targets
		}
	}
	else {
		// Reset command allocator under current RT index to start recording cleanly
		m_GraphicsCommandAllocator[m_RTIndex]->Reset();
	}

	// Re-reset the command list under the current back buffer index with clean allocator
	HRESULT hr = m_GraphicsCommandList->Reset(m_GraphicsCommandAllocator[m_RTIndex].Get(), m_PipelineState["Deferred"].Get());
	Log::ThrowIfFailed(hr, "Command list Reset after resize failed");
	m_IsCommandListOpen = true;
	m_LastBoundPSO = m_PipelineState["Deferred"].Get();
	FlushPendingBufferUploads();
}

void RenderManager::RecordDrawCall(uint32_t vertexOrIndexCount, D3D_PRIMITIVE_TOPOLOGY topology, bool isFullscreenPass)
{
	m_RenderStats.RecordDrawCall(vertexOrIndexCount, topology, GetCurrentTarget(), m_IsShadowPass, isFullscreenPass);
}

GpuMemoryInfo RenderManager::GetGpuMemoryInfo() const
{
	GpuMemoryInfo info{};
	if (!m_Adapter) {
		return info;
	}

	DXGI_ADAPTER_DESC1 desc{};
	if (SUCCEEDED(m_Adapter->GetDesc1(&desc))) {
		int len = WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, nullptr, 0, nullptr, nullptr);
		if (len > 1) {
			info.adapterName.resize(static_cast<size_t>(len - 1));
			WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, info.adapterName.data(), len, nullptr, nullptr);
		}
		info.dedicatedVideoMemoryBytes = static_cast<uint64_t>(desc.DedicatedVideoMemory);
	}

	DXGI_QUERY_VIDEO_MEMORY_INFO memInfo{};
	if (SUCCEEDED(m_Adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &memInfo))) {
		info.vramUsageBytes = static_cast<uint64_t>(memInfo.CurrentUsage);
		info.vramBudgetBytes = static_cast<uint64_t>(memInfo.Budget);
	}

	return info;
}

DescriptorStats RenderManager::GetDescriptorStats() const
{
	DescriptorStats stats{};
	stats.srvCapacity = m_SRVAllocator.GetPoolCapacity();
	const uint32_t srvAvail = static_cast<uint32_t>(m_SRVAllocator.GetAvailableCount());
	stats.srvUsed = (stats.srvCapacity >= srvAvail) ? (stats.srvCapacity - srvAvail) : 0;

	stats.rtvCapacity = m_RTVAllocator.GetPoolCapacity();
	const uint32_t rtvAvail = static_cast<uint32_t>(m_RTVAllocator.GetAvailableCount());
	stats.rtvUsed = (stats.rtvCapacity >= rtvAvail) ? (stats.rtvCapacity - rtvAvail) : 0;

	stats.materialBlockCapacity = MATERIAL_BLOCK_MAX;
	const uint32_t matAvail = static_cast<uint32_t>(m_MaterialBlockPool.size());
	stats.materialBlockUsed = (MATERIAL_BLOCK_MAX >= matAvail) ? (MATERIAL_BLOCK_MAX - matAvail) : 0;
	return stats;
}

void RenderManager::SetGpuProfilerEnabled(bool enabled)
{
	if (enabled && !m_GpuProfiler.IsInitialized()) {
		if (!m_GpuProfiler.Init(m_Device.Get(), m_CommandQueue.Get())) {
			m_GpuProfilerEnabled = false;
			return;
		}
	}
	m_GpuProfilerEnabled = enabled;
}

void RenderManager::BeginGpuFrame(uint64_t frameIndex)
{
	if (!m_GpuProfilerEnabled) {
		return;
	}
	m_GpuProfiler.BeginFrame(m_GraphicsCommandList.Get(), m_RTIndex, frameIndex);
}

void RenderManager::BeginGpuScope(const char* name)
{
	if (!m_GpuProfilerEnabled) {
		return;
	}
	m_GpuProfiler.BeginScope(m_GraphicsCommandList.Get(), name);
}

void RenderManager::EndGpuScope()
{
	if (!m_GpuProfilerEnabled) {
		return;
	}
	m_GpuProfiler.EndScope(m_GraphicsCommandList.Get());
}

void RenderManager::ClearViewTarget(RenderTargetType type)
{
	RENDER_TARGET* target = nullptr;
	if (type == RENDER_TARGET_TYPE::GAME_VIEW) {
		target = m_RenderTargetManager.GetGameViewTarget();
	} else if (type == RENDER_TARGET_TYPE::SCENE_VIEW) {
		target = m_RenderTargetManager.GetSceneViewTarget();
	}
	if (!target || !target->Resource) {
		return;
	}

	{
		auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(
			target->Resource.Get(),
			D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
			D3D12_RESOURCE_STATE_RENDER_TARGET);
		m_GraphicsCommandList->ResourceBarrier(1, &barrier);
	}

	FLOAT clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	m_GraphicsCommandList->ClearRenderTargetView(target->RTVHandle, clearColor, 0, nullptr);

	{
		auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(
			target->Resource.Get(),
			D3D12_RESOURCE_STATE_RENDER_TARGET,
			D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		m_GraphicsCommandList->ResourceBarrier(1, &barrier);
	}
}

void RenderManager::TransitionLightedColorToSRV()
{
	RENDER_TARGET* lighted = m_RenderTargetManager.GetLightedColorBuffer();
	if (!lighted || !lighted->Resource) {
		return;
	}
	auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(
		lighted->Resource.Get(),
		D3D12_RESOURCE_STATE_RENDER_TARGET,
		D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
	m_GraphicsCommandList->ResourceBarrier(1, &barrier);
}

void RenderManager::TransitionLightedColorToRT()
{
	RENDER_TARGET* lighted = m_RenderTargetManager.GetLightedColorBuffer();
	if (!lighted || !lighted->Resource) {
		return;
	}
	auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(
		lighted->Resource.Get(),
		D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
		D3D12_RESOURCE_STATE_RENDER_TARGET);
	m_GraphicsCommandList->ResourceBarrier(1, &barrier);
}







// RenderManager の構築に失敗したときは、メンバーの破棄中に GetInstance() が nullptr を返す
TEXTURE::~TEXTURE()
{
	if (auto* renderManager = RenderManager::GetInstance()) {
		if (SRVIndex != INVALID_DESCRIPTOR_INDEX) renderManager->ReleaseShaderResourceView(SRVIndex);
	}
}


RENDER_TARGET::~RENDER_TARGET()
{
	if (auto* renderManager = RenderManager::GetInstance()) {
		if (SRVIndex != INVALID_DESCRIPTOR_INDEX) renderManager->ReleaseShaderResourceView(SRVIndex);
		if (RTVIndex != INVALID_DESCRIPTOR_INDEX) renderManager->ReleaseRenderTargetView(RTVIndex);
	}
}

//==================================================
// Sky Clouds (空の雲層)
//==================================================

namespace {

	// SkyCloudCommon.hlsli の cbuffer SkyCloudConstantBuffer (b3) と一致する 256 バイト構造体
	struct SkyCloudConstants {
		DirectX::XMFLOAT4X4 PrevViewProjection;
		float CloudLayerParams[4];      // x: PlanetRadius, y: CloudBottom, z: CloudTop, w: MaxDistance
		float CloudShapeParams[4];      // x: Coverage, y: CloudTypeBias, z: Density, w: DetailErosion
		float CloudScaleParams[4];      // x: ShapeScale, y: DetailScale, z: WeatherScale, w: WindSkew
		float CloudWindParams[4];       // xy: WindDirXZ, z: WindSpeed, w: EvolveSpeed
		float CloudPhaseParams[4];      // x: ForwardG, y: BackG, z: PhaseBlend, w: SunIntensity
		float CloudScatterParams[4];    // x: MultiScatter, y: Powder, z: CirrusIntensity, w: BaseHeightVar
		float CloudAmbientTop[4];       // rgb: AmbientTop, w: AnvilAmount
		float CloudAmbientBottom[4];    // rgb: AmbientBottom, w: SkyBgIntensity
		float CloudHazeParams[4];       // rgb: HazeColor, w: HazeDistance
		float CloudMarchParams[4];      // x: MaxSteps, y: LightSteps, z: TemporalBlend, w: HistoryValid
		float CloudResolutionParams[4]; // xy: HalfTexelSize, zw: JitterUVOffset
		float CloudMiscParams[4];       // x: DebugView, y: NoiseSliceZ, z: NoisePeriod, w: RespectGBufferOnly
	};
	static_assert(sizeof(SkyCloudConstants) == 256, "SkyCloudConstants size must be 256 bytes");

	float HaltonSequence(unsigned int index, unsigned int base)
	{
		float result = 0.0f;
		float f = 1.0f / static_cast<float>(base);
		unsigned int i = index;
		while (i > 0) {
			result += f * static_cast<float>(i % base);
			i /= base;
			f /= static_cast<float>(base);
		}
		return result;
	}

}

void RenderManager::SetViewCamera(const CAMERA_CONSTANT& camera)
{
	RENDER_TARGET_TYPE current = m_RenderTargetManager.GetCurrentTarget();
	if (current == RENDER_TARGET_TYPE::GAME_VIEW) {
		m_ViewCamera[0] = camera;
		m_HasViewCamera[0] = true;
	}
	else if (current == RENDER_TARGET_TYPE::SCENE_VIEW) {
		m_ViewCamera[1] = camera;
		m_HasViewCamera[1] = true;
	}
}

void RenderManager::EnsureSkyCloudResources()
{
	if (m_SkyCloudResourcesCreated) {
		return;
	}

	EnsureMaterialTextureSetup();

	if (m_SkyCloudTextureBlock == Types::INVALID_DESCRIPTOR_INDEX) {
		m_SkyCloudTextureBlock = AllocateMaterialTextureBlock();
		if (m_SkyCloudTextureBlock == Types::INVALID_DESCRIPTOR_INDEX) {
			return;
		}
	}

	auto createTex3D = [this](unsigned int size) -> std::unique_ptr<TEXTURE> {
		auto tex = std::make_unique<TEXTURE>();
		auto heapProp = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_DEFAULT);

		D3D12_RESOURCE_DESC desc{};
		desc.Dimension          = D3D12_RESOURCE_DIMENSION_TEXTURE3D;
		desc.Alignment          = 0;
		desc.Width              = size;
		desc.Height             = size;
		desc.DepthOrArraySize   = static_cast<UINT16>(size);
		desc.MipLevels          = 1;
		desc.Format             = DXGI_FORMAT_R8G8B8A8_UNORM;
		desc.SampleDesc.Count   = 1;
		desc.SampleDesc.Quality = 0;
		desc.Layout             = D3D12_TEXTURE_LAYOUT_UNKNOWN;
		desc.Flags              = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;

		HRESULT hr = m_Device->CreateCommittedResource(
			&heapProp,
			D3D12_HEAP_FLAG_NONE,
			&desc,
			D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
			nullptr,
			IID_PPV_ARGS(&tex->Resource));
		Log::ThrowIfFailed(hr, "CreateCommittedResource for SkyCloud 3D texture failed");
		tex->SRVIndex = Types::INVALID_DESCRIPTOR_INDEX;
		return tex;
	};

	m_CloudShapeTex3D  = createTex3D(128);
	m_CloudDetailTex3D = createTex3D(32);

	const FLOAT clearZero[4]  = { 0.0f, 0.0f, 0.0f, 1.0f };
	m_CloudWeatherMap  = CreateRenderTarget(512, 512, DXGI_FORMAT_R8G8B8A8_UNORM, clearZero);
	m_CloudColorBuffer = CreateRenderTarget(960, 540, DXGI_FORMAT_R16G16B16A16_FLOAT, clearZero);
	m_CloudDistBuffer  = CreateRenderTarget(960, 540, DXGI_FORMAT_R32G32_FLOAT, clearZero);

	for (int t = 0; t < 2; ++t) {
		for (int p = 0; p < 2; ++p) {
			m_CloudHistoryBuffer[t][p] = CreateRenderTarget(960, 540, DXGI_FORMAT_R16G16B16A16_FLOAT, clearZero);
		}
		m_CloudHistoryPingPong[t] = 0;
		m_CloudHistoryValid[t]    = false;
	}

	// space1 ブロックの各スロット（t0..t4）へ SRV を書き込む
	CreateShaderResourceView3DAt(m_SkyCloudTextureBlock + 0, m_CloudShapeTex3D->Resource.Get());
	CreateShaderResourceView3DAt(m_SkyCloudTextureBlock + 1, m_CloudDetailTex3D->Resource.Get());
	CreateShaderResourceViewAt(m_SkyCloudTextureBlock + 2, m_CloudWeatherMap->Resource.Get());
	CreateShaderResourceViewAt(m_SkyCloudTextureBlock + 3, m_CloudDistBuffer->Resource.Get());
	CreateShaderResourceViewAt(m_SkyCloudTextureBlock + 4, m_CloudColorBuffer->Resource.Get());

	m_SkyCloudResourcesCreated = true;
	m_SkyCloudNoiseReady       = false;
}

void RenderManager::GenerateSkyCloudNoise()
{
	if (!m_SkyCloudResourcesCreated) {
		return;
	}

	// 128 + 32 = 160 スライス分の RTV を一時ヒープに作り、GPU 完了まで DeferRelease で保持する
	constexpr unsigned int kShapeSlices  = 128;
	constexpr unsigned int kDetailSlices = 32;
	constexpr unsigned int kTotalRTVs    = kShapeSlices + kDetailSlices;

	D3D12_DESCRIPTOR_HEAP_DESC heapDesc{};
	heapDesc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
	heapDesc.NumDescriptors = kTotalRTVs;
	heapDesc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;

	auto tempHeapHolder = std::make_shared<ComPtr<ID3D12DescriptorHeap>>();
	HRESULT hr = m_Device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&(*tempHeapHolder)));
	if (FAILED(hr)) {
		Log::Write(Log::Level::Error, "Failed to create temporary RTV heap for SkyCloud noise");
		return;
	}
	DeferRelease(tempHeapHolder);

	const unsigned int rtvStride = m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
	D3D12_CPU_DESCRIPTOR_HANDLE rtvBase = (*tempHeapHolder)->GetCPUDescriptorHandleForHeapStart();

	auto renderVolumeSlices = [&](ID3D12Resource* volumeRes, unsigned int size, unsigned int rtvOffset, const char* psoName, float basePeriod) {
		auto toRT = CD3DX12_RESOURCE_BARRIER::Transition(
			volumeRes,
			D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
			D3D12_RESOURCE_STATE_RENDER_TARGET);
		m_GraphicsCommandList->ResourceBarrier(1, &toRT);

		D3D12_VIEWPORT vp{ 0.0f, 0.0f, static_cast<float>(size), static_cast<float>(size), 0.0f, 1.0f };
		D3D12_RECT     sc{ 0, 0, static_cast<LONG>(size), static_cast<LONG>(size) };
		m_GraphicsCommandList->RSSetViewports(1, &vp);
		m_GraphicsCommandList->RSSetScissorRects(1, &sc);

		if (SetPipelineState(psoName)) {
			SkyCloudConstants cb{};
			cb.CloudMiscParams[2] = basePeriod;

			for (unsigned int z = 0; z < size; ++z) {
				D3D12_CPU_DESCRIPTOR_HANDLE sliceRTV = rtvBase;
				sliceRTV.ptr += static_cast<SIZE_T>(rtvOffset + z) * rtvStride;

				D3D12_RENDER_TARGET_VIEW_DESC rtvDesc{};
				rtvDesc.Format                = DXGI_FORMAT_R8G8B8A8_UNORM;
				rtvDesc.ViewDimension         = D3D12_RTV_DIMENSION_TEXTURE3D;
				rtvDesc.Texture3D.MipSlice    = 0;
				rtvDesc.Texture3D.FirstWSlice = z;
				rtvDesc.Texture3D.WSize       = 1;
				m_Device->CreateRenderTargetView(volumeRes, &rtvDesc, sliceRTV);

				m_GraphicsCommandList->OMSetRenderTargets(1, &sliceRTV, TRUE, nullptr);
				cb.CloudMiscParams[1] = (static_cast<float>(z) + 0.5f) / static_cast<float>(size);
				SetConstant(CONSTANT_TYPE::SUBSET, &cb, sizeof(cb));
				DrawScreen();
			}
		}

		auto toSRV = CD3DX12_RESOURCE_BARRIER::Transition(
			volumeRes,
			D3D12_RESOURCE_STATE_RENDER_TARGET,
			D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		m_GraphicsCommandList->ResourceBarrier(1, &toSRV);
	};

	renderVolumeSlices(m_CloudShapeTex3D->Resource.Get(),  kShapeSlices,  0,            "SkyCloudNoiseShape",  4.0f);
	renderVolumeSlices(m_CloudDetailTex3D->Resource.Get(), kDetailSlices, kShapeSlices, "SkyCloudNoiseDetail", 4.0f);

	// 2D Weather Map (512x512)
	SkyCloudConstants weatherCB{};
	weatherCB.CloudMiscParams[2] = 4.0f;
	DrawFullScreenPass("SkyCloudNoiseWeather", nullptr, nullptr, m_CloudWeatherMap.get(), &weatherCB, sizeof(weatherCB));

	m_SkyCloudNoiseReady     = true;
	m_CloudHistoryValid[0]   = false;
	m_CloudHistoryValid[1]   = false;
}

void RenderManager::RenderSkyClouds()
{
	RENDER_TARGET_TYPE currentTarget = m_RenderTargetManager.GetCurrentTarget();
	if (currentTarget == RENDER_TARGET_TYPE::BACK_BUFFER || currentTarget == RENDER_TARGET_TYPE::SHADOW_BUFFER) {
		return;
	}
	if (!m_SkyCloudSettings.Enabled) {
		return;
	}

	for (const char* psoName : { "SkyCloudNoiseShape", "SkyCloudNoiseDetail", "SkyCloudNoiseWeather", "SkyCloudRaymarch", "SkyCloudTemporal", "SkyCloudComposite" }) {
		auto it = m_PipelineState.find(psoName);
		if (it == m_PipelineState.end() || !it->second) {
			return;
		}
	}

	EnsureSkyCloudResources();
	if (!m_SkyCloudResourcesCreated || m_SkyCloudTextureBlock == Types::INVALID_DESCRIPTOR_INDEX) {
		return;
	}
	if (!m_SkyCloudNoiseReady) {
		GenerateSkyCloudNoise();
	}

	const unsigned int targetIdx = (currentTarget == RENDER_TARGET_TYPE::SCENE_VIEW) ? 1u : 0u;
	if (!m_HasViewCamera[targetIdx]) {
		return;
	}

	// SpriteRenderer 等が ForwardOpaque で b1 (CAMERA) を 2D 直交行列に上書きしている場合があるため、3D カメラを復元する
	const CAMERA_CONSTANT& cam = m_ViewCamera[targetIdx];
	SetConstant(CONSTANT_TYPE::CAMERA, &cam, sizeof(cam));

	// 今フレームの View * Projection（HLSL 側と同様に転置済み形式で保持）
	using namespace DirectX;
	XMMATRIX viewMat = XMMatrixTranspose(XMLoadFloat4x4(&cam.View));
	XMMATRIX projMat = XMMatrixTranspose(XMLoadFloat4x4(&cam.Projection));
	XMFLOAT4X4 currViewProj{};
	XMStoreFloat4x4(&currViewProj, XMMatrixTranspose(XMMatrixMultiply(viewMat, projMat)));

	// サブピクセルジッター（時間蓄積が有効なときのみ Halton(2,3) で ±0.5 フル解像度画素ぶん揺らす）
	const unsigned int frameIdx = static_cast<unsigned int>(Time::GetFrameCount()) % 16u;
	const bool useTemporal = (m_SkyCloudSettings.TemporalBlend > 0.001f);
	const float jitterX = useTemporal ? ((HaltonSequence(frameIdx + 1u, 2u) - 0.5f) / 1920.0f) : 0.0f;
	const float jitterY = useTemporal ? ((HaltonSequence(frameIdx + 1u, 3u) - 0.5f) / 1080.0f) : 0.0f;

	const float windRad = XMConvertToRadians(m_SkyCloudSettings.WindDirectionDeg);
	const float windDirX = std::cos(windRad);
	const float windDirZ = std::sin(windRad);

	SkyCloudConstants cb{};
	cb.PrevViewProjection = m_CloudHistoryValid[targetIdx] ? m_PrevViewProj[targetIdx] : currViewProj;

	cb.CloudLayerParams[0] = m_SkyCloudSettings.PlanetRadius;
	cb.CloudLayerParams[1] = m_SkyCloudSettings.CloudBottom;
	cb.CloudLayerParams[2] = m_SkyCloudSettings.CloudTop;
	cb.CloudLayerParams[3] = m_SkyCloudSettings.MaxDistance;

	cb.CloudShapeParams[0] = m_SkyCloudSettings.Coverage;
	cb.CloudShapeParams[1] = m_SkyCloudSettings.CloudTypeBias;
	cb.CloudShapeParams[2] = m_SkyCloudSettings.Density;
	cb.CloudShapeParams[3] = m_SkyCloudSettings.DetailErosion;

	cb.CloudScaleParams[0] = m_SkyCloudSettings.ShapeScale;
	cb.CloudScaleParams[1] = m_SkyCloudSettings.DetailScale;
	cb.CloudScaleParams[2] = m_SkyCloudSettings.WeatherScale;
	cb.CloudScaleParams[3] = m_SkyCloudSettings.WindSkew;

	cb.CloudWindParams[0] = windDirX;
	cb.CloudWindParams[1] = windDirZ;
	cb.CloudWindParams[2] = m_SkyCloudSettings.WindSpeed;
	cb.CloudWindParams[3] = m_SkyCloudSettings.EvolveSpeed;

	cb.CloudPhaseParams[0] = m_SkyCloudSettings.ForwardG;
	cb.CloudPhaseParams[1] = m_SkyCloudSettings.BackG;
	cb.CloudPhaseParams[2] = m_SkyCloudSettings.PhaseBlend;
	cb.CloudPhaseParams[3] = m_SkyCloudSettings.SunIntensity;

	cb.CloudScatterParams[0] = m_SkyCloudSettings.MultiScatter;
	cb.CloudScatterParams[1] = m_SkyCloudSettings.PowderStrength;
	cb.CloudScatterParams[2] = m_SkyCloudSettings.CirrusIntensity;
	cb.CloudScatterParams[3] = m_SkyCloudSettings.BaseHeightVar;

	cb.CloudAmbientTop[0] = m_SkyCloudSettings.AmbientTop[0];
	cb.CloudAmbientTop[1] = m_SkyCloudSettings.AmbientTop[1];
	cb.CloudAmbientTop[2] = m_SkyCloudSettings.AmbientTop[2];
	cb.CloudAmbientTop[3] = m_SkyCloudSettings.AnvilAmount;

	cb.CloudAmbientBottom[0] = m_SkyCloudSettings.AmbientBottom[0];
	cb.CloudAmbientBottom[1] = m_SkyCloudSettings.AmbientBottom[1];
	cb.CloudAmbientBottom[2] = m_SkyCloudSettings.AmbientBottom[2];
	cb.CloudAmbientBottom[3] = m_SkyCloudSettings.SkyBgIntensity;

	cb.CloudHazeParams[0] = m_SkyCloudSettings.HazeColor[0];
	cb.CloudHazeParams[1] = m_SkyCloudSettings.HazeColor[1];
	cb.CloudHazeParams[2] = m_SkyCloudSettings.HazeColor[2];
	cb.CloudHazeParams[3] = m_SkyCloudSettings.HazeDistance;

	cb.CloudMarchParams[0] = static_cast<float>(m_SkyCloudSettings.MaxSteps);
	cb.CloudMarchParams[1] = static_cast<float>(m_SkyCloudSettings.LightSteps);
	cb.CloudMarchParams[2] = m_SkyCloudSettings.TemporalBlend;
	cb.CloudMarchParams[3] = m_CloudHistoryValid[targetIdx] ? 1.0f : 0.0f;

	cb.CloudResolutionParams[0] = 1.0f / 960.0f;
	cb.CloudResolutionParams[1] = 1.0f / 540.0f;
	cb.CloudResolutionParams[2] = jitterX;
	cb.CloudResolutionParams[3] = jitterY;

	cb.CloudMiscParams[0] = static_cast<float>(m_SkyCloudSettings.DebugView);
	cb.CloudMiscParams[1] = 0.0f;
	cb.CloudMiscParams[2] = 4.0f;
	cb.CloudMiscParams[3] = m_SkyCloudSettings.RespectGBufferOnly ? 1.0f : 0.0f;

	RENDER_TARGET* lightedColorBuffer = m_RenderTargetManager.GetLightedColorBuffer();
	RENDER_TARGET* postProcessBuffer  = m_RenderTargetManager.GetPostProcessBuffer();
	RENDER_TARGET* depthTexture       = m_RenderTargetManager.GetDepthTexture();
	RENDER_TARGET* normalBuffer       = m_RenderTargetManager.GetNormalBuffer();
	RENDER_TARGET* materialBuffer     = m_RenderTargetManager.GetMaterialBuffer();

	// G-Buffer 法線・マテリアル・深度および space1 の雲テクスチャブロックをバインド
	SetTexture(TEXTURE_TYPE::NORMAL,   normalBuffer);
	SetTexture(TEXTURE_TYPE::DEPTH,    depthTexture);
	SetTexture(TEXTURE_TYPE::MATERIAL, materialBuffer);
	SetMaterialTextureTable(m_SkyCloudTextureBlock);

	// --- Pass 1: 半解像度 (960x540) レイマーチ (MRT: Color + Dist) ---
	{
		D3D12_RESOURCE_BARRIER toRT[2] = {
			CD3DX12_RESOURCE_BARRIER::Transition(m_CloudColorBuffer->Resource.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET),
			CD3DX12_RESOURCE_BARRIER::Transition(m_CloudDistBuffer->Resource.Get(),  D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET)
		};
		m_GraphicsCommandList->ResourceBarrier(2, toRT);

		D3D12_VIEWPORT vp{ 0.0f, 0.0f, 960.0f, 540.0f, 0.0f, 1.0f };
		D3D12_RECT     sc{ 0, 0, 960, 540 };
		m_GraphicsCommandList->RSSetViewports(1, &vp);
		m_GraphicsCommandList->RSSetScissorRects(1, &sc);

		D3D12_CPU_DESCRIPTOR_HANDLE rtvs[2] = { m_CloudColorBuffer->RTVHandle, m_CloudDistBuffer->RTVHandle };
		m_GraphicsCommandList->OMSetRenderTargets(2, rtvs, FALSE, nullptr);

		// リソース作成時の optimizedClearValue ({0, 0, 0, 1}) と一致させて D3D12 WARNING #820 を防ぐ
		const FLOAT clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		m_GraphicsCommandList->ClearRenderTargetView(m_CloudColorBuffer->RTVHandle, clearColor, 0, nullptr);
		m_GraphicsCommandList->ClearRenderTargetView(m_CloudDistBuffer->RTVHandle,  clearColor, 0, nullptr);

		if (SetPipelineState("SkyCloudRaymarch")) {
			SetConstant(CONSTANT_TYPE::SUBSET, &cb, sizeof(cb));
			DrawScreen();
		}

		D3D12_RESOURCE_BARRIER toSRV[2] = {
			CD3DX12_RESOURCE_BARRIER::Transition(m_CloudColorBuffer->Resource.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE),
			CD3DX12_RESOURCE_BARRIER::Transition(m_CloudDistBuffer->Resource.Get(),  D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE)
		};
		m_GraphicsCommandList->ResourceBarrier(2, toSRV);
	}

	// --- Pass 2: 半解像度 (960x540) 時間方向蓄積（Temporal Reprojection） ---
	const unsigned int currHistIdx = m_CloudHistoryPingPong[targetIdx];
	const unsigned int prevHistIdx = (currHistIdx + 1u) & 1u;
	RENDER_TARGET* currHistory = m_CloudHistoryBuffer[targetIdx][currHistIdx].get();
	RENDER_TARGET* prevHistory = m_CloudHistoryBuffer[targetIdx][prevHistIdx].get();

	DrawFullScreenPass("SkyCloudTemporal", m_CloudColorBuffer.get(), prevHistory, currHistory, &cb, sizeof(cb));

	// --- Pass 3: フル解像度 (1920x1080) バイラテラルアップサンプル＆シーン合成 ---
	{
		auto toSRV = CD3DX12_RESOURCE_BARRIER::Transition(
			lightedColorBuffer->Resource.Get(),
			D3D12_RESOURCE_STATE_RENDER_TARGET,
			D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		m_GraphicsCommandList->ResourceBarrier(1, &toSRV);
	}

	SetTexture(TEXTURE_TYPE::NORMAL,   normalBuffer);
	SetTexture(TEXTURE_TYPE::DEPTH,    depthTexture);
	SetTexture(TEXTURE_TYPE::MATERIAL, materialBuffer);
	SetMaterialTextureTable(m_SkyCloudTextureBlock);

	DrawFullScreenPass("SkyCloudComposite", lightedColorBuffer, currHistory, postProcessBuffer, &cb, sizeof(cb));

	// PostProcessBuffer から LightedColorBuffer へ結果を書き戻す
	{
		D3D12_RESOURCE_BARRIER copyBarriers[2] = {
			CD3DX12_RESOURCE_BARRIER::Transition(lightedColorBuffer->Resource.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST),
			CD3DX12_RESOURCE_BARRIER::Transition(postProcessBuffer->Resource.Get(),  D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE)
		};
		m_GraphicsCommandList->ResourceBarrier(2, copyBarriers);

		m_GraphicsCommandList->CopyResource(lightedColorBuffer->Resource.Get(), postProcessBuffer->Resource.Get());

		D3D12_RESOURCE_BARRIER restoreBarriers[2] = {
			CD3DX12_RESOURCE_BARRIER::Transition(lightedColorBuffer->Resource.Get(), D3D12_RESOURCE_STATE_COPY_DEST,   D3D12_RESOURCE_STATE_RENDER_TARGET),
			CD3DX12_RESOURCE_BARRIER::Transition(postProcessBuffer->Resource.Get(),  D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE)
		};
		m_GraphicsCommandList->ResourceBarrier(2, restoreBarriers);
	}

	// 次フレーム用の履歴情報を更新
	m_PrevViewProj[targetIdx]         = currViewProj;
	m_CloudHistoryValid[targetIdx]    = true;
	m_CloudHistoryPingPong[targetIdx] = prevHistIdx;

	// 後続の ForwardTransparent パスのために RTV / DSV / Viewport / テクスチャ状態を完全に復元する
	D3D12_CPU_DESCRIPTOR_HANDLE readOnlyDepthHandle = m_RenderTargetManager.GetReadOnlyDepthBufferHandle();
	m_GraphicsCommandList->OMSetRenderTargets(1, &lightedColorBuffer->RTVHandle, TRUE, &readOnlyDepthHandle);

	D3D12_VIEWPORT fullVP{ 0.0f, 0.0f, 1920.0f, 1080.0f, 0.0f, 1.0f };
	D3D12_RECT     fullSC{ 0, 0, 1920, 1080 };
	m_GraphicsCommandList->RSSetViewports(1, &fullVP);
	m_GraphicsCommandList->RSSetScissorRects(1, &fullSC);

	SetTexture(TEXTURE_TYPE::DEPTH, depthTexture);
	if (m_DefaultMaterialBlock != Types::INVALID_DESCRIPTOR_INDEX) {
		SetMaterialTextureTable(m_DefaultMaterialBlock);
	}
}

//==================================================
// MeshField GPU Bake (ハイトマップ・法線マップ・縮小 min/max)
//==================================================

namespace {
	constexpr unsigned int kFieldBakeResolution      = 1024;
	constexpr unsigned int kFieldMinMaxMidResolution = 128;
	constexpr unsigned int kFieldMinMaxResolution    = 32;

	// FieldBake.hlsl の cbuffer FieldBakeConstantBuffer (b3) と一致する 48 バイト構造体
	struct FieldBakeConstants {
		float        FieldDomainSize[2];
		float        HeightTexelSize[2];
		unsigned int BakeResolution;
		unsigned int MidResolution;
		unsigned int FinalResolution;
		unsigned int Octaves;
		float        NoiseOffset[2];
		float        NoiseScale;
		float        HeightScale;
	};
	static_assert(sizeof(FieldBakeConstants) == 48, "FieldBakeConstants size must be 48 bytes");

	void SeedToNoiseOffset(int seed, float& outOffsetX, float& outOffsetZ) {
		if (seed == 0) {
			outOffsetX = 0.0f;
			outOffsetZ = 0.0f;
			return;
		}
		auto splitmix64 = [](uint64_t x) -> uint64_t {
			x += 0x9e3779b97f4a7c15ULL;
			x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
			x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
			return x ^ (x >> 31);
		};
		const uint64_t h1 = splitmix64(static_cast<uint64_t>(static_cast<uint32_t>(seed)) ^ 0x517cc1b727220a95ULL);
		const uint64_t h2 = splitmix64(h1 ^ 0x9e3779b97f4a7c15ULL);
		// [-500, +500] の決定論的な 2D オフセットへ写像（原点バイアスを回避しつつ float 精度を保つ）
		constexpr double kScale = 1.0 / 16777216.0; // 2^24
		const double u1 = static_cast<double>(h1 & 0xFFFFFFULL) * kScale;
		const double u2 = static_cast<double>(h2 & 0xFFFFFFULL) * kScale;
		outOffsetX = static_cast<float>((u1 * 2.0 - 1.0) * 500.0);
		outOffsetZ = static_cast<float>((u2 * 2.0 - 1.0) * 500.0);
	}
}

uint64_t RenderManager::MakeFieldBakeKey(int numVertexX, int numVertexY, const FieldBakeParams& params)
{
	auto mix = [](uint64_t h, uint64_t v) -> uint64_t {
		h ^= v;
		h *= 1099511628211ULL;
		return h;
	};
	uint32_t noiseBits = 0;
	uint32_t heightBits = 0;
	const float normalizedNoise = (params.noiseScale == 0.0f) ? 0.0f : params.noiseScale;
	const float normalizedHeight = (params.heightScale == 0.0f) ? 0.0f : params.heightScale;
	std::memcpy(&noiseBits, &normalizedNoise, sizeof(noiseBits));
	std::memcpy(&heightBits, &normalizedHeight, sizeof(heightBits));

	uint64_t h = 14695981039346656037ULL;
	h = mix(h, static_cast<uint32_t>(numVertexX));
	h = mix(h, static_cast<uint32_t>(numVertexY));
	h = mix(h, static_cast<uint32_t>(params.seed));
	h = mix(h, noiseBits);
	h = mix(h, heightBits);
	h = mix(h, static_cast<uint32_t>(params.octaves));
	h = mix(h, params.invertHeight ? 1ULL : 0ULL);
	return (h == 0) ? 1ULL : h;
}

void RenderManager::DeferReleaseFieldBakeEntry(FieldBakeEntry& entry)
{
	if (entry.heightMap) {
		std::shared_ptr<RENDER_TARGET> holder(std::move(entry.heightMap));
		DeferRelease(std::move(holder));
	}
	if (entry.normalMap) {
		std::shared_ptr<RENDER_TARGET> holder(std::move(entry.normalMap));
		DeferRelease(std::move(holder));
	}
	if (entry.readbackBuffer) {
		auto holder = std::make_shared<ComPtr<ID3D12Resource>>(std::move(entry.readbackBuffer));
		DeferRelease(std::move(holder));
	}
}

void RenderManager::EnsureFieldBaked(int numVertexX, int numVertexY, const FieldBakeParams& params, bool forceRebake)
{
	if (m_FieldBakePsoMissing || numVertexX < 2 || numVertexY < 2) {
		return;
	}

	const uint64_t key = MakeFieldBakeKey(numVertexX, numVertexY, params);
	auto it = m_FieldBakeCache.find(key);
	if (it != m_FieldBakeCache.end()) {
		FieldBakeEntry& existing = it->second;
		existing.lastUsedTick = ++m_FieldBakeUseCounter;
		const bool exactMatch =
			existing.numVertexX == numVertexX &&
			existing.numVertexY == numVertexY &&
			existing.params == params;
		if (!exactMatch || forceRebake) {
			existing.numVertexX = numVertexX;
			existing.numVertexY = numVertexY;
			existing.params = params;
			existing.baked = false;
			existing.pending = true;
			existing.readbackState = FieldReadbackState::None;
			existing.minMaxCells.clear();
		} else if (!existing.baked && !existing.pending) {
			existing.pending = true;
		}
		m_FieldBakeLastActiveKey = key;
		return;
	}

	// キャッシュ上限超過時は LRU 最小使用エントリを安全に遅延解放して追い出す
	if (m_FieldBakeCache.size() >= kMaxFieldBakeCacheEntries) {
		auto victim = m_FieldBakeCache.end();
		for (auto cand = m_FieldBakeCache.begin(); cand != m_FieldBakeCache.end(); ++cand) {
			if (cand->second.pending || cand->second.readbackState == FieldReadbackState::Recording) {
				continue;
			}
			if (victim == m_FieldBakeCache.end() || cand->second.lastUsedTick < victim->second.lastUsedTick) {
				victim = cand;
			}
		}
		if (victim == m_FieldBakeCache.end()) {
			for (auto cand = m_FieldBakeCache.begin(); cand != m_FieldBakeCache.end(); ++cand) {
				if (victim == m_FieldBakeCache.end() || cand->second.lastUsedTick < victim->second.lastUsedTick) {
					victim = cand;
				}
			}
		}
		if (victim != m_FieldBakeCache.end()) {
			if (m_FieldBakeLastActiveKey == victim->first) {
				m_FieldBakeLastActiveKey = 0;
			}
			DeferReleaseFieldBakeEntry(victim->second);
			m_FieldBakeCache.erase(victim);
		}
	}

	FieldBakeEntry entry{};
	entry.numVertexX = numVertexX;
	entry.numVertexY = numVertexY;
	entry.params = params;
	entry.pending = true;
	entry.baked = false;
	entry.lastUsedTick = ++m_FieldBakeUseCounter;
	m_FieldBakeCache.emplace(key, std::move(entry));
	m_FieldBakeLastActiveKey = key;
}

void RenderManager::BindBakedFieldTextures(int numVertexX, int numVertexY, const FieldBakeParams& params)
{
	if (!m_IsCommandListOpen) {
		return;
	}

	FieldBakeEntry* entry = nullptr;
	if (numVertexX >= 2 && numVertexY >= 2) {
		const uint64_t key = MakeFieldBakeKey(numVertexX, numVertexY, params);
		auto it = m_FieldBakeCache.find(key);
		if (it != m_FieldBakeCache.end() &&
			it->second.numVertexX == numVertexX &&
			it->second.numVertexY == numVertexY &&
			it->second.params == params) {
			entry = &it->second;
			entry->lastUsedTick = ++m_FieldBakeUseCounter;
			m_FieldBakeLastActiveKey = key;
		}
	}

	if (entry && entry->baked && entry->heightMap) {
		SetTexture(TEXTURE_TYPE::FIELD_HEIGHT, entry->heightMap.get());
	} else if (m_BlackTexture) {
		SetTexture(TEXTURE_TYPE::FIELD_HEIGHT, m_BlackTexture.get());
	}

	if (entry && entry->baked && entry->normalMap) {
		SetTexture(TEXTURE_TYPE::FIELD_NORMAL, entry->normalMap.get());
	} else if (m_FlatNormalTexture) {
		SetTexture(TEXTURE_TYPE::FIELD_NORMAL, m_FlatNormalTexture.get());
	} else if (m_WhiteTexture) {
		SetTexture(TEXTURE_TYPE::FIELD_NORMAL, m_WhiteTexture.get());
	}
}

void RenderManager::ExecutePendingFieldBakes()
{
	if (!m_IsCommandListOpen || m_FieldBakePsoMissing) {
		return;
	}

	bool hasPending = false;
	for (const auto& kv : m_FieldBakeCache) {
		if (kv.second.pending) {
			hasPending = true;
			break;
		}
	}
	if (!hasPending) {
		return;
	}

	for (const char* psoName : { "FieldBakeHeight", "FieldBakeNormal", "FieldBakeMinMaxMid", "FieldBakeMinMaxFinal" }) {
		auto it = m_PipelineState.find(psoName);
		if (it == m_PipelineState.end() || !it->second) {
			Log::Write(Log::Level::Error, std::string("Field bake skipped: missing PSO ") + psoName);
			m_FieldBakePsoMissing = true;
			for (auto& kv : m_FieldBakeCache) {
				if (kv.second.pending) {
					kv.second.pending = false;
				}
			}
			return;
		}
	}

	// ベイクのフルスクリーンパスがフレーム描画統計へ混入しないよう一時抑止し、GPU プロファイラ上では独立スコープとして記録する
	struct ScopedFieldBakeMetrics {
		RenderManager* self;
		bool prevStatsEnabled;
		explicit ScopedFieldBakeMetrics(RenderManager* rm)
			: self(rm), prevStatsEnabled(rm->m_RenderStats.IsEnabled())
		{
			self->m_RenderStats.SetEnabled(false);
			self->BeginGpuScope("FieldBake");
		}
		~ScopedFieldBakeMetrics()
		{
			self->EndGpuScope();
			self->m_RenderStats.SetEnabled(prevStatsEnabled);
		}
	};
	ScopedFieldBakeMetrics scopedMetrics(this);

	for (auto& kv : m_FieldBakeCache) {
		if (kv.second.pending) {
			ExecuteFieldBake(kv.second);
		}
	}
}

void RenderManager::ExecuteFieldBake(FieldBakeEntry& entry)
{
	if (!entry.pending || !m_IsCommandListOpen) {
		return;
	}

	// エントリ固有のハイト・法線 RT を初回のみ生成
	if (!entry.heightMap) {
		const FLOAT clearHeight[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
		entry.heightMap = RenderTargetFactory::Create(
			m_Device.Get(), m_SRVAllocator, m_RTVAllocator,
			kFieldBakeResolution, kFieldBakeResolution,
			DXGI_FORMAT_R32_FLOAT, clearHeight, 1,
			D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);
	}
	if (!entry.normalMap) {
		const FLOAT clearNormal[4] = { 0.5f, 1.0f, 0.5f, 1.0f };
		entry.normalMap = RenderTargetFactory::Create(
			m_Device.Get(), m_SRVAllocator, m_RTVAllocator,
			kFieldBakeResolution, kFieldBakeResolution,
			DXGI_FORMAT_R8G8B8A8_UNORM, clearNormal, 1,
			D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
	}

	// 縮小 min/max 用中間 RT は解像度固定（128 / 32）のため全エントリで共通再利用する
	if (!m_FieldMinMaxMidRT) {
		const FLOAT clearMinMax[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
		m_FieldMinMaxMidRT = RenderTargetFactory::Create(
			m_Device.Get(), m_SRVAllocator, m_RTVAllocator,
			kFieldMinMaxMidResolution, kFieldMinMaxMidResolution,
			DXGI_FORMAT_R32G32_FLOAT, clearMinMax, 1,
			D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
	}
	if (!m_FieldMinMaxRT) {
		const FLOAT clearMinMax[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
		m_FieldMinMaxRT = RenderTargetFactory::Create(
			m_Device.Get(), m_SRVAllocator, m_RTVAllocator,
			kFieldMinMaxResolution, kFieldMinMaxResolution,
			DXGI_FORMAT_R32G32_FLOAT, clearMinMax, 1,
			D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
	}

	// 進行中リードバックとの競合を避けるため、旧リードバックバッファは遅延解放して新規確保する
	if (entry.readbackBuffer) {
		auto oldHolder = std::make_shared<ComPtr<ID3D12Resource>>(std::move(entry.readbackBuffer));
		DeferRelease(std::move(oldHolder));
	}

	D3D12_RESOURCE_DESC minMaxDesc = m_FieldMinMaxRT->Resource->GetDesc();
	UINT numRows = 0;
	UINT64 rowSizeInBytes = 0;
	UINT64 totalBytes = 0;
	m_Device->GetCopyableFootprints(&minMaxDesc, 0, 1, 0, &entry.readbackFootprint, &numRows, &rowSizeInBytes, &totalBytes);
	entry.readbackSize = totalBytes;

	auto readbackProp = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_READBACK);
	auto readbackDesc = CD3DX12_RESOURCE_DESC::Buffer(totalBytes);
	HRESULT hr = m_Device->CreateCommittedResource(
		&readbackProp,
		D3D12_HEAP_FLAG_NONE,
		&readbackDesc,
		D3D12_RESOURCE_STATE_COPY_DEST,
		nullptr,
		IID_PPV_ARGS(&entry.readbackBuffer));
	if (FAILED(hr)) {
		Log::Write(Log::Level::Error, "Failed to create Field min/max readback buffer " + Log::FormatHresult(hr));
	}

	float noiseOffsetX = 0.0f;
	float noiseOffsetZ = 0.0f;
	SeedToNoiseOffset(entry.params.seed, noiseOffsetX, noiseOffsetZ);

	FieldBakeConstants cb{};
	cb.FieldDomainSize[0] = static_cast<float>(entry.numVertexX - 1);
	cb.FieldDomainSize[1] = static_cast<float>(entry.numVertexY - 1);
	cb.HeightTexelSize[0] = 1.0f / static_cast<float>(kFieldBakeResolution);
	cb.HeightTexelSize[1] = 1.0f / static_cast<float>(kFieldBakeResolution);
	cb.BakeResolution     = kFieldBakeResolution;
	cb.MidResolution      = kFieldMinMaxMidResolution;
	cb.FinalResolution    = kFieldMinMaxResolution;
	cb.Octaves            = static_cast<unsigned int>(std::clamp(entry.params.octaves, 1, 15));
	cb.NoiseOffset[0]     = noiseOffsetX;
	cb.NoiseOffset[1]     = noiseOffsetZ;
	cb.NoiseScale         = entry.params.noiseScale;
	cb.HeightScale        = entry.params.invertHeight ? -entry.params.heightScale : entry.params.heightScale;

	// --- Pass 1: ハイトマップ生成 (1024x1024, R32_FLOAT) ---
	{
		auto toRT = CD3DX12_RESOURCE_BARRIER::Transition(
			entry.heightMap->Resource.Get(),
			D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE,
			D3D12_RESOURCE_STATE_RENDER_TARGET);
		m_GraphicsCommandList->ResourceBarrier(1, &toRT);

		D3D12_VIEWPORT vp{ 0.0f, 0.0f, static_cast<float>(kFieldBakeResolution), static_cast<float>(kFieldBakeResolution), 0.0f, 1.0f };
		D3D12_RECT     sc{ 0, 0, static_cast<LONG>(kFieldBakeResolution), static_cast<LONG>(kFieldBakeResolution) };
		m_GraphicsCommandList->RSSetViewports(1, &vp);
		m_GraphicsCommandList->RSSetScissorRects(1, &sc);
		m_GraphicsCommandList->OMSetRenderTargets(1, &entry.heightMap->RTVHandle, TRUE, nullptr);

		if (SetPipelineState("FieldBakeHeight")) {
			SetConstant(CONSTANT_TYPE::SUBSET, &cb, sizeof(cb));
			DrawScreen();
		}

		auto toSRV = CD3DX12_RESOURCE_BARRIER::Transition(
			entry.heightMap->Resource.Get(),
			D3D12_RESOURCE_STATE_RENDER_TARGET,
			D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);
		m_GraphicsCommandList->ResourceBarrier(1, &toSRV);
	}

	// Pass 2 / Pass 3a が参照できるよう t9 へベイク済みハイトマップをバインド
	SetTexture(TEXTURE_TYPE::FIELD_HEIGHT, entry.heightMap.get());

	// --- Pass 2: ローカル法線マップ生成 (1024x1024, R8G8B8A8_UNORM) ---
	{
		auto toRT = CD3DX12_RESOURCE_BARRIER::Transition(
			entry.normalMap->Resource.Get(),
			D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
			D3D12_RESOURCE_STATE_RENDER_TARGET);
		m_GraphicsCommandList->ResourceBarrier(1, &toRT);

		D3D12_VIEWPORT vp{ 0.0f, 0.0f, static_cast<float>(kFieldBakeResolution), static_cast<float>(kFieldBakeResolution), 0.0f, 1.0f };
		D3D12_RECT     sc{ 0, 0, static_cast<LONG>(kFieldBakeResolution), static_cast<LONG>(kFieldBakeResolution) };
		m_GraphicsCommandList->RSSetViewports(1, &vp);
		m_GraphicsCommandList->RSSetScissorRects(1, &sc);
		m_GraphicsCommandList->OMSetRenderTargets(1, &entry.normalMap->RTVHandle, TRUE, nullptr);

		if (SetPipelineState("FieldBakeNormal")) {
			SetConstant(CONSTANT_TYPE::SUBSET, &cb, sizeof(cb));
			DrawScreen();
		}

		auto toSRV = CD3DX12_RESOURCE_BARRIER::Transition(
			entry.normalMap->Resource.Get(),
			D3D12_RESOURCE_STATE_RENDER_TARGET,
			D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
		m_GraphicsCommandList->ResourceBarrier(1, &toSRV);
	}

	// --- Pass 3a: 縮小 min/max 中間パス (1024x1024 -> 128x128, R32G32_FLOAT) ---
	if (entry.readbackBuffer) {
		{
			auto toRT = CD3DX12_RESOURCE_BARRIER::Transition(
				m_FieldMinMaxMidRT->Resource.Get(),
				D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
				D3D12_RESOURCE_STATE_RENDER_TARGET);
			m_GraphicsCommandList->ResourceBarrier(1, &toRT);

			D3D12_VIEWPORT vp{ 0.0f, 0.0f, static_cast<float>(kFieldMinMaxMidResolution), static_cast<float>(kFieldMinMaxMidResolution), 0.0f, 1.0f };
			D3D12_RECT     sc{ 0, 0, static_cast<LONG>(kFieldMinMaxMidResolution), static_cast<LONG>(kFieldMinMaxMidResolution) };
			m_GraphicsCommandList->RSSetViewports(1, &vp);
			m_GraphicsCommandList->RSSetScissorRects(1, &sc);
			m_GraphicsCommandList->OMSetRenderTargets(1, &m_FieldMinMaxMidRT->RTVHandle, TRUE, nullptr);

			if (SetPipelineState("FieldBakeMinMaxMid")) {
				SetConstant(CONSTANT_TYPE::SUBSET, &cb, sizeof(cb));
				DrawScreen();
			}

			auto toSRV = CD3DX12_RESOURCE_BARRIER::Transition(
				m_FieldMinMaxMidRT->Resource.Get(),
				D3D12_RESOURCE_STATE_RENDER_TARGET,
				D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
			m_GraphicsCommandList->ResourceBarrier(1, &toSRV);
		}

		// --- Pass 3b: 縮小 min/max 最終パス (128x128 -> 32x32, R32G32_FLOAT) + Readback コピー ---
		{
			auto toRT = CD3DX12_RESOURCE_BARRIER::Transition(
				m_FieldMinMaxRT->Resource.Get(),
				D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
				D3D12_RESOURCE_STATE_RENDER_TARGET);
			m_GraphicsCommandList->ResourceBarrier(1, &toRT);

			D3D12_VIEWPORT vp{ 0.0f, 0.0f, static_cast<float>(kFieldMinMaxResolution), static_cast<float>(kFieldMinMaxResolution), 0.0f, 1.0f };
			D3D12_RECT     sc{ 0, 0, static_cast<LONG>(kFieldMinMaxResolution), static_cast<LONG>(kFieldMinMaxResolution) };
			m_GraphicsCommandList->RSSetViewports(1, &vp);
			m_GraphicsCommandList->RSSetScissorRects(1, &sc);
			m_GraphicsCommandList->OMSetRenderTargets(1, &m_FieldMinMaxRT->RTVHandle, TRUE, nullptr);

			if (SetPipelineState("FieldBakeMinMaxFinal")) {
				SetTexture(TEXTURE_TYPE::BASE_COLOR, m_FieldMinMaxMidRT.get());
				SetConstant(CONSTANT_TYPE::SUBSET, &cb, sizeof(cb));
				DrawScreen();
			}

			auto toCopySrc = CD3DX12_RESOURCE_BARRIER::Transition(
				m_FieldMinMaxRT->Resource.Get(),
				D3D12_RESOURCE_STATE_RENDER_TARGET,
				D3D12_RESOURCE_STATE_COPY_SOURCE);
			m_GraphicsCommandList->ResourceBarrier(1, &toCopySrc);

			CD3DX12_TEXTURE_COPY_LOCATION dst(entry.readbackBuffer.Get(), entry.readbackFootprint);
			CD3DX12_TEXTURE_COPY_LOCATION src(m_FieldMinMaxRT->Resource.Get(), 0);
			m_GraphicsCommandList->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);

			auto toSRV = CD3DX12_RESOURCE_BARRIER::Transition(
				m_FieldMinMaxRT->Resource.Get(),
				D3D12_RESOURCE_STATE_COPY_SOURCE,
				D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
			m_GraphicsCommandList->ResourceBarrier(1, &toSRV);
		}

		entry.readbackState = FieldReadbackState::Recording;
	} else {
		entry.readbackState = FieldReadbackState::None;
	}

	entry.baked = true;
	entry.pending = false;
	entry.minMaxCells.clear();
}

void RenderManager::PollFieldBakeReadbacks()
{
	if (!m_Fence || m_FieldBakeCache.empty()) {
		return;
	}

	const UINT64 completedValue = m_Fence->GetCompletedValue();
	const unsigned int res = kFieldMinMaxResolution;

	for (auto& kv : m_FieldBakeCache) {
		FieldBakeEntry& entry = kv.second;
		if (entry.readbackState != FieldReadbackState::Submitted || !entry.readbackBuffer) {
			continue;
		}
		if (completedValue < entry.readbackFenceValue) {
			continue;
		}

		D3D12_RANGE readRange{ 0, static_cast<SIZE_T>(entry.readbackSize) };
		void* mapped = nullptr;
		HRESULT hr = entry.readbackBuffer->Map(0, &readRange, &mapped);
		if (FAILED(hr) || !mapped) {
			Log::Write(Log::Level::Error, "Failed to map Field min/max readback buffer " + Log::FormatHresult(hr));
			entry.readbackState = FieldReadbackState::None;
			continue;
		}

		entry.minMaxCells.resize(static_cast<size_t>(res) * res);
		const uint8_t* basePtr = static_cast<const uint8_t*>(mapped) + entry.readbackFootprint.Offset;
		const UINT rowPitch = entry.readbackFootprint.Footprint.RowPitch;

		for (unsigned int y = 0; y < res; ++y) {
			const auto* row = reinterpret_cast<const DirectX::XMFLOAT2*>(basePtr + static_cast<size_t>(y) * rowPitch);
			for (unsigned int x = 0; x < res; ++x) {
				entry.minMaxCells[static_cast<size_t>(y) * res + x] = row[x];
			}
		}

		D3D12_RANGE writtenRange{ 0, 0 };
		entry.readbackBuffer->Unmap(0, &writtenRange);
		entry.readbackState = FieldReadbackState::Ready;
	}
}

bool RenderManager::TryGetBakedFieldHeightRange(int numVertexX, int numVertexY, const FieldBakeParams& params, int x0, int y0, int x1, int y1, float& outMinY, float& outMaxY) const
{
	if (numVertexX < 2 || numVertexY < 2) {
		return false;
	}

	auto it = m_FieldBakeCache.find(MakeFieldBakeKey(numVertexX, numVertexY, params));
	if (it == m_FieldBakeCache.end()) {
		return false;
	}

	const FieldBakeEntry& entry = it->second;
	if (entry.numVertexX != numVertexX ||
		entry.numVertexY != numVertexY ||
		entry.params != params ||
		!entry.baked || entry.pending ||
		entry.readbackState != FieldReadbackState::Ready ||
		entry.numVertexX < 2 || entry.numVertexY < 2) {
		return false;
	}

	const int res = static_cast<int>(kFieldMinMaxResolution);
	if (entry.minMaxCells.size() < static_cast<size_t>(res) * res) {
		return false;
	}

	if (x0 > x1) std::swap(x0, x1);
	if (y0 > y1) std::swap(y0, y1);

	const float invDomainX = 1.0f / static_cast<float>(entry.numVertexX - 1);
	const float invDomainY = 1.0f / static_cast<float>(entry.numVertexY - 1);

	const float u0 = std::clamp(static_cast<float>(x0) * invDomainX, 0.0f, 1.0f);
	const float u1 = std::clamp(static_cast<float>(x1) * invDomainX, 0.0f, 1.0f);
	const float v0 = std::clamp(static_cast<float>(y0) * invDomainY, 0.0f, 1.0f);
	const float v1 = std::clamp(static_cast<float>(y1) * invDomainY, 0.0f, 1.0f);

	// 1024 解像度のバイリニア補間（±0.5 テクセル）で隣接セルを跨ぐケースを確実に包含する
	const float halfTexelInCells = (0.5f * static_cast<float>(res)) / static_cast<float>(kFieldBakeResolution) + 1e-4f;
	const int cx0 = std::clamp(static_cast<int>(std::floor(u0 * res - halfTexelInCells)), 0, res - 1);
	const int cx1 = std::clamp(static_cast<int>(std::floor(u1 * res + halfTexelInCells)), 0, res - 1);
	const int cy0 = std::clamp(static_cast<int>(std::floor(v0 * res - halfTexelInCells)), 0, res - 1);
	const int cy1 = std::clamp(static_cast<int>(std::floor(v1 * res + halfTexelInCells)), 0, res - 1);

	float minY = (std::numeric_limits<float>::max)();
	float maxY = std::numeric_limits<float>::lowest();

	for (int cy = cy0; cy <= cy1; ++cy) {
		for (int cx = cx0; cx <= cx1; ++cx) {
			const DirectX::XMFLOAT2& cell = entry.minMaxCells[static_cast<size_t>(cy) * res + cx];
			minY = (std::min)(minY, cell.x);
			maxY = (std::max)(maxY, cell.y);
		}
	}

	if (minY > maxY) {
		return false;
	}

	outMinY = minY;
	outMaxY = maxY;
	return true;
}



