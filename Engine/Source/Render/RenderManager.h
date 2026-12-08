#pragma once

#include "Engine/Source/Manager/Main.h"

#include "Engine/Source/Utility/VectorClass.h"
#include "Material.h"
#include "ShaderMetadata.h"
#include "DescriptorAllocator.h"
#include "DeferredReleaseQueue.h"
#include "ConstantBufferRing.h"
#include "TextureLoader.h"
#include "RenderTargetFactory.h"
#include "GraphicsDevice.h"
#include "RenderTargetType.h"
#include "RenderTargetManager.h"
#include "VertexTypes.h"
#include "GpuProfiler.h"
#include "Engine/Source/Utility/RenderStats.h"
#include <memory>
#include "Engine/Public/EngineAPI.h"

namespace EngineCore::Render {

	inline D3D12_PRIMITIVE_TOPOLOGY ToD3D12PrimitiveTopology(PrimitiveTopology topology) {
		switch (topology) {
		case PrimitiveTopology::PointList:     return D3D_PRIMITIVE_TOPOLOGY_POINTLIST;
		case PrimitiveTopology::LineList:      return D3D_PRIMITIVE_TOPOLOGY_LINELIST;
		case PrimitiveTopology::LineStrip:     return D3D_PRIMITIVE_TOPOLOGY_LINESTRIP;
		case PrimitiveTopology::TriangleList:  return D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
		case PrimitiveTopology::TriangleStrip: return D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP;
		}
		return D3D_PRIMITIVE_TOPOLOGY_UNDEFINED;
	}

	namespace Types {

		// 頂点データ VERTEX は VertexTypes.h に移動

		// マテリアルの値は各シェーダーの b3 cbuffer で決まる（Material クラスがメタデータで扱う）




		// シャドウカスケード数（Light::CASCADE_COUNT・Common.hlsliの配列数と一致させること）
		static const unsigned int SHADOW_CASCADE_COUNT = 3;

		// 16*4バイト境界///////////////////////
		// 光源データ Lightクラスに移動
		struct ENV_CONSTANT
		{
			Vector4		LightDirection;
			Vector4		LightColor;
            float		Exposure;
            Vector3		Padding; // 16バイト境界に合わせるためのパディング
            XMFLOAT4X4 LightView;
            XMFLOAT4X4 LightProjection;                          // シャドウパス用（今描いているカスケードの射影）
            XMFLOAT4X4 CascadeProjection[SHADOW_CASCADE_COUNT]; // Deferredサンプリング用（全カスケードの射影）
		};

		// カメラデータ Cameraクラスに移動
		struct CAMERA_CONSTANT
		{
			XMFLOAT4X4		View;
			XMFLOAT4X4		Projection;
			Vector4		Position;
			XMFLOAT4X4		InverseViewProjection; // Deferredで深度からワールド座標を復元する用
		};

		// World行列 Rendererクラスに移動
		struct OBJECT_CONSTANT
		{
			XMFLOAT4X4 World;
		};

		// フレーム単位の値（b4）。RenderManager::DrawGeometryBegin で書き込む。Common.hlsli の FrameConstantBuffer と一致させること
		struct FRAME_CONSTANT
		{
			float			Time;          // スケール済み累積経過秒数（Pause / TimeScale=0 で停止）
			float			DeltaTime;     // 前フレームからの経過秒数
			unsigned int	FrameIndex;    // Tick した回数（下位32bit）
			float			Padding;
			float			ScreenSize[2];    // G-Buffer・深度の大きさ（1920x1080）
			float			InvScreenSize[2];
		};

		// ディスクリプタを確保する前に破棄されたときに、使用中の番号を解放しないための値
		inline constexpr unsigned int INVALID_DESCRIPTOR_INDEX = 0xFFFFFFFF;

		// テクスチャデータ Textureクラスに移動
		struct ENGINE_API TEXTURE
		{
			ComPtr<ID3D12Resource>	Resource;
			unsigned int			SRVIndex = INVALID_DESCRIPTOR_INDEX;
			std::string				FilePath; // シーン保存用：読み込み元のファイルパス
			~TEXTURE();
		};


		struct ENGINE_API RENDER_TARGET
		{
			ComPtr<ID3D12Resource>	Resource;
			unsigned int			SRVIndex = INVALID_DESCRIPTOR_INDEX;
			unsigned int			RTVIndex = INVALID_DESCRIPTOR_INDEX;
			D3D12_GPU_DESCRIPTOR_HANDLE SRVHandle;
			D3D12_CPU_DESCRIPTOR_HANDLE RTVHandle;
		    Vector2 Size;
			~RENDER_TARGET();
		};


		// 頂点バッファデータ MeshFilterクラスに移動
		struct VERTEX_BUFFER
		{
			ComPtr<ID3D12Resource>		Resource;
			unsigned int				Stride;
			unsigned int				Size;
		};

		// インデックスバッファデータ MeshFilterクラスに移動
		struct INDEX_BUFFER
		{
			ComPtr<ID3D12Resource>		Resource;
			unsigned int				Size;
		};
	}

#pragma region RenderManager

	namespace RenderStructure = Types;

	using Types::VERTEX;
	using Types::ENV_CONSTANT;
	using Types::CAMERA_CONSTANT;
	using Types::OBJECT_CONSTANT;
	using Types::FRAME_CONSTANT;
	using Types::TEXTURE;
	using Types::RENDER_TARGET;
	using Types::VERTEX_BUFFER;
	using Types::INDEX_BUFFER;

	enum class SceneDebugMode
	{
		Shaded,
		Wireframe,
		ColorBuffer,
		NormalBuffer,
		MaterialBuffer,
		EmissionBuffer,
		ShadowMap
	};

	class ENGINE_API RenderManager
	{
	public:
		using RENDER_TARGET_TYPE = RenderTargetType;

	private:
		static RenderManager* m_Instance;

		HWND								m_WindowHandle;

		bool								m_WindowMode;
		int									m_BackBufferWidth;
		int									m_BackBufferHeight;

		UINT64								m_Frame[2];
		UINT64								m_FenceValue;
		UINT								m_RTIndex;

		GraphicsDevice						m_GraphicsDevice;

		ComPtr<IDXGIFactory4>				m_Factory;
		ComPtr<IDXGIAdapter3>				m_Adapter;
		ComPtr<ID3D12Device>				m_Device;
		ComPtr<ID3D12CommandQueue>			m_CommandQueue;
		ComPtr<ID3D12Fence>					m_Fence;
		ComPtr<IDXGISwapChain3>				m_SwapChain;
		ComPtr<ID3D12GraphicsCommandList>	m_GraphicsCommandList;
		ComPtr<ID3D12CommandAllocator>		m_GraphicsCommandAllocator[2];

		HANDLE								m_FenceEvent;

		DescriptorAllocator					m_SRVAllocator;
		static const unsigned int			SRV_DESCRIPTOR_MAX = 10000;

		// --- マテリアルテクスチャ（register space1 の連続ディスクリプタテーブル）---
		static const unsigned int			MATERIAL_TEX_SLOTS = 8;        // 1マテリアル最大テクスチャ数（space1 t0..t7）
		static const unsigned int			MATERIAL_BLOCK_MAX = 64;       // 同時に持てるブロック数
		static const unsigned int			MATERIAL_TEX_ROOT_PARAM = 12;  // ルートパラメータ番号（CBV4+SRV8の次）
		static const unsigned int			MATERIAL_BLOCK_REGION_BASE = SRV_DESCRIPTOR_MAX - MATERIAL_TEX_SLOTS * MATERIAL_BLOCK_MAX; // = 9488

		DescriptorAllocator					m_RTVAllocator;
		static const unsigned int			RTV_DESCRIPTOR_MAX = 1000;

		ConstantBufferRing					m_ConstantBufferRing;

		ComPtr<ID3D12RootSignature>			m_RootSignature;

		// エンジン内部パス用（起動時に生成）
		std::unordered_map<std::string, ComPtr<ID3D12PipelineState>>	m_PipelineState;
		// マテリアル用（シェーダーファイル×パス種別×エントリで引き、初回要求時に生成）
		std::unordered_map<std::string, ComPtr<ID3D12PipelineState>>	m_PipelineCache;
		std::unordered_map<std::string, ShaderMetadata>					m_ShaderMetadataMap;
		// シェーダーファイルごとの「影用の入口があるか」。ReloadPipeline で消して調べ直す
		std::unordered_map<std::string, bool>							m_ShadowEntryCache;

		DeferredReleaseQueue<ComPtr<ID3D12PipelineState>>				m_PendingReleasePSOs;

		// GPU使用中の可能性があるテクスチャを、フェンス通過まで保持してから解放する
		DeferredReleaseQueue<std::shared_ptr<Types::TEXTURE>>			m_PendingReleaseTextures;
		// 同じく、頂点バッファやメッシュなど型を問わないもの（破棄は shared_ptr の削除子に任せる）
		DeferredReleaseQueue<std::shared_ptr<void>>						m_PendingReleaseObjects;

		std::unique_ptr<VERTEX_BUFFER>		m_VertexBuffer;

		RenderTargetManager					m_RenderTargetManager;

		std::unique_ptr<TEXTURE> m_EnvTexture;

		std::unique_ptr<TEXTURE>	m_WhiteTexture;          // 未割当スロットとテクスチャなし用の1x1白
		std::unique_ptr<TEXTURE>	m_BlackTexture;          // 環境マップなし用の1x1黒
		std::unique_ptr<TEXTURE>	m_FlatNormalTexture;     // 未ベイク時の法線マップ用1x1上向き法線(0,1,0)
		ComPtr<ID3D12Resource>		m_WhiteUpload;           // ↑のアップロード用（GPU消費まで保持）
		ComPtr<ID3D12Resource>		m_BlackUpload;
		ComPtr<ID3D12Resource>		m_FlatNormalUpload;
		std::unique_ptr<TEXTURE>	m_NoiseTexture3D;        // タイル可能な 3D ノイズ（t8、R: Perlin, G: Worley）。ボリューム雲などで使う
		ComPtr<ID3D12Resource>		m_NoiseUpload;           // ↑のアップロード用（GPU消費まで保持）
		std::list<unsigned int>		m_MaterialBlockPool;     // 空きブロック先頭indexのリスト
		unsigned int				m_DefaultMaterialBlock = 0; // ステップ1検証用の既定ブロック
		bool						m_MaterialTexInitialized = false;

		bool						m_IsCommandListOpen = false;
		bool						m_HasRecordedUploads = false;
		bool						m_IsShadowPass = false;
		unsigned int				m_CurrentShadowCascade = 0;
		DirectX::XMFLOAT4X4			m_CurrentViewMatrix = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
		DirectX::XMFLOAT4X4			m_CurrentProjectionMatrix = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
		DirectX::XMFLOAT3			m_CurrentCameraPosition = { 0.0f, 0.0f, 0.0f };
		DirectX::XMFLOAT4X4			m_CurrentLightViewMatrix = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
		DirectX::XMFLOAT4X4			m_CurrentLightProjectionMatrix = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
		RenderStats					m_RenderStats;
		ID3D12PipelineState*		m_LastBoundPSO = nullptr;
		GpuProfiler					m_GpuProfiler;
		bool						m_GpuProfilerEnabled = false;
		SceneDebugMode				m_SceneDebugMode = SceneDebugMode::Shaded;

		void Init(HWND hWnd);
		std::unique_ptr<TEXTURE> CreateSolidTexture(const uint8_t (&pixel)[4], ComPtr<ID3D12Resource>& upload);
		// タイル可能なグラディエントノイズの 3D テクスチャを CPU で作ってアップロードする（コマンドリスト記録中に呼ぶ）
		std::unique_ptr<TEXTURE> CreateNoiseTexture3D(ComPtr<ID3D12Resource>& upload);

	public:

		unsigned int CreateShaderResourceView(ID3D12Resource* Resource);
		D3D12_GPU_DESCRIPTOR_HANDLE GetShaderResourceViewHandle(unsigned int SRVIndex);

		// --- マテリアルテクスチャ（space1 連続テーブル）---
		// 指定indexにSRVを作る（ブロックスロット用）
		void         CreateShaderResourceViewAt(unsigned int index, ID3D12Resource* Resource);
		void         CreateShaderResourceView3DAt(unsigned int index, ID3D12Resource* Resource);
		// 連続8枠を確保し全スロットをダミーで初期化、先頭indexを返す
		unsigned int AllocateMaterialTextureBlock();
		void         FreeMaterialTextureBlock(unsigned int blockBase);
		// ブロックの指定スロットを実テクスチャのSRVで上書き
		void         SetMaterialBlockSlot(unsigned int blockBase, unsigned int slot, ID3D12Resource* Resource);
		// space1テーブルをバインド
		void         SetMaterialTextureTable(unsigned int blockBase);
		unsigned int GetDefaultMaterialBlock() const { return m_DefaultMaterialBlock; }
		const TEXTURE* GetWhiteTexture() const { return m_WhiteTexture.get(); }
		// ダミー＆既定ブロックを遅延生成（コマンドリスト記録中に呼ぶ）
		void         EnsureMaterialTextureSetup();
		// GPU使用中の可能性があるテクスチャをフェンス通過まで保持してから解放する
		void         DeferReleaseTexture(std::shared_ptr<Types::TEXTURE> tex);
		// 同上。頂点バッファやメッシュなど型を問わないもの
		void         DeferRelease(std::shared_ptr<void> object);

		unsigned int CreateRenderTargetView(ID3D12Resource* Resource, unsigned int MipLevel = 0);
		D3D12_CPU_DESCRIPTOR_HANDLE GetRenderTargetViewHandle(unsigned int RTVIndex);

		UINT GetShaderResourceViewIndex(D3D12_CPU_DESCRIPTOR_HANDLE CPUHandle) {
			D3D12_CPU_DESCRIPTOR_HANDLE startHandle = m_SRVAllocator.GetHeap()->GetCPUDescriptorHandleForHeapStart();
			unsigned int size = m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
			return (unsigned int)((CPUHandle.ptr - startHandle.ptr) / size);
		}

		static RenderManager* GetInstance() { return m_Instance; }

		ID3D12Device* GetDevice() { return m_Device.Get(); }
		ID3D12GraphicsCommandList* GetGraphicsCommandList() { return m_GraphicsCommandList.Get(); }

		int GetBackBufferWidth() { return m_BackBufferWidth; }
		int GetBackBufferHeight() { return m_BackBufferHeight; }

		explicit RenderManager(HWND hWnd);
		~RenderManager();

		void WaitGPU();

		void DrawGeometryBegin();
		// シャドウパス中、アトラス上のカスケード枠へビューポート/RTVを切り替える
		void BeginShadowCascade(unsigned int cascadeIndex);
		void DrawEnd();
		void FrameEnd();
		// source（GAME_VIEW / SCENE_VIEW）の内容をバックバッファへ描く。BACK_BUFFER に対する DrawGeometryBegin() の後に呼ぶ
		void DrawTargetToBackBuffer(RENDER_TARGET_TYPE source);

		void DrawScreen();

		void ReleaseShaderResourceView(unsigned int SRVIndex);
		void ReleaseRenderTargetView(unsigned int SRVIndex);

		//レンダーターゲット
		std::unique_ptr<RENDER_TARGET> CreateRenderTarget(unsigned int Width, unsigned int Height, DXGI_FORMAT Format, const FLOAT* ClearColor = nullptr, unsigned int MipLevel = 1);

		void CreateRenderTarget();

		void CleanUpRenderTarget();
		void Resize(unsigned int Width, unsigned int Height);

		void SetCurrentTarget(RENDER_TARGET_TYPE targetType) { m_RenderTargetManager.SetCurrentTarget(targetType); }
		RENDER_TARGET_TYPE GetCurrentTarget() const { return m_RenderTargetManager.GetCurrentTarget(); }

		RENDER_TARGET* GetGameViewTarget() const { return m_RenderTargetManager.GetGameViewTarget(); }
		RENDER_TARGET* GetSceneViewTarget() const { return m_RenderTargetManager.GetSceneViewTarget(); }

		void GetActiveTargetSize(unsigned int& width, unsigned int& height) {
			m_RenderTargetManager.GetActiveTargetSize(width, height, m_BackBufferWidth, m_BackBufferHeight);
		}

		void ResizeTarget(RENDER_TARGET_TYPE type, unsigned int width, unsigned int height);
		void ApplyPendingResizes();

		//定数バッファ
		enum class CONSTANT_TYPE
		{
			ENV,
			CAMERA,
			OBJECT,
			SUBSET,
			// b4。ルートパラメータの末尾（SRV 4..11、マテリアルテクスチャ 12 の次）。
			// TEXTURE_TYPE は SUBSET + 1 からの連番をルートパラメータ番号に使うので、値を明示して末尾に置く
			FRAME = 13,
		};
		// 定数の大きさが不正（0 または 512 超）なら false を返し、何もしない
		bool SetConstant(CONSTANT_TYPE Type, const void* Constant, unsigned int Size);
		static bool IsValidConstantSize(size_t Size);

		//テクスチャ
		enum class TEXTURE_TYPE
		{
			BASE_COLOR = (int)CONSTANT_TYPE::SUBSET + 1,
			NORMAL,
			DEPTH,		// t2: メイン深度バッファ（旧 POSITION。ワールド座標は深度から復元する）
			MATERIAL,
			EMISSION,
			ENVIRONMENT,
			SHADOW,
			SCENE_COLOR,
			// t8: タイル可能な 3D ノイズ（Common.hlsli の TextureNoise3D）。ルートパラメータの末尾（CONSTANT_TYPE::FRAME の次）
			NOISE_3D = 14,
			// t9: MeshField 用ベイク済みハイトマップ（R32_FLOAT、VS/PS 両方から参照）
			FIELD_HEIGHT = 15,
			// t10: MeshField 用ベイク済みローカル法線マップ（R8G8B8A8_UNORM、PS から参照）
			FIELD_NORMAL = 16,
		};
		std::unique_ptr<TEXTURE> LoadTexture(const char* FileName);
		void SetTexture(TEXTURE_TYPE Type, const TEXTURE* Texture);
		void SetTexture(TEXTURE_TYPE Type, const RENDER_TARGET* Texture);

		// MeshField 用ハイトマップ・法線マップの GPU 事前ベイクパラメータ
		struct FieldBakeParams {
			int   seed         = 0;
			float noiseScale   = 0.001f;
			float heightScale  = 1000.0f;
			int   octaves      = 10;
			bool  invertHeight = true;

			bool operator==(const FieldBakeParams& o) const {
				return seed == o.seed &&
					noiseScale == o.noiseScale &&
					heightScale == o.heightScale &&
					octaves == o.octaves &&
					invertHeight == o.invertHeight;
			}
			bool operator!=(const FieldBakeParams& o) const { return !(*this == o); }
		};

		// MeshField 用ハイトマップ・法線マップの GPU 事前ベイク（サイズ＋パラメータキーキャッシュ）
		// 同一サイズ・同一パラメータならキャッシュを再利用し、未ベイクや forceRebake 時は次回描画開始時に GPU ベイクを実行する
		void EnsureFieldBaked(int numVertexX, int numVertexY, const FieldBakeParams& params = {}, bool forceRebake = false);
		// 指定サイズ・パラメータに対応するベイク済みハイトマップ(t9)・法線マップ(t10)をバインド（未ベイク時は安全なダミーをバインド）
		void BindBakedFieldTextures(int numVertexX, int numVertexY, const FieldBakeParams& params = {});
		// 指定サイズ・パラメータのベイク済みハイトマップ縮小 min/max リードバック結果から、ローカル XZ 範囲 [x0,x1]x[y0,y1] の高さ範囲を返す（未準備時は false）
		bool TryGetBakedFieldHeightRange(int numVertexX, int numVertexY, const FieldBakeParams& params, int x0, int y0, int x1, int y1, float& outMinY, float& outMaxY) const;

		//頂点バッファ
		std::unique_ptr<VERTEX_BUFFER> CreateVertexBuffer(unsigned int Stride, unsigned int Size);
		std::unique_ptr<VERTEX_BUFFER> CreateStaticVertexBuffer(unsigned int Stride, unsigned int Count, const void* Data);
		void SetVertexBuffer(const VERTEX_BUFFER* VertexBuffer);

		//インデックスバッファ
		std::unique_ptr<INDEX_BUFFER> CreateIndexBuffer(unsigned int Size);
		std::unique_ptr<INDEX_BUFFER> CreateStaticIndexBuffer(unsigned int Count, const unsigned int* Data);
		void SetIndexBuffer(const INDEX_BUFFER* IndexBuffer);

		IDXGISwapChain3* GetSwapChain() { return m_SwapChain.Get(); }

		// PSO がなければ false を返し、何もしない
		bool SetPipelineState(const char* PiplineName);
		bool SetPipelineState(ID3D12PipelineState* pipeline);
		// キャッシュから引き、無ければ生成する。コンパイル失敗時は nullptr（失敗もキャッシュされる）
		ID3D12PipelineState* GetOrCreatePipeline(const std::string& shaderFile, RenderPassType passType, const char* vsEntry = "vtx", const char* psEntry = "pix", CullMode cullMode = CullMode::Back, bool wireframe = false);
		// マテリアルのシェーダーに影用の入口（vtxShadow と pixShadow）があれば、シャドウアトラスへ描く PSO を返す。
		// 入口が無い・コンパイル失敗のときは nullptr（呼び出し側は共通の "Shadow" PSO を使う）
		ID3D12PipelineState* GetOrCreateShadowPipeline(const std::string& shaderFile);
		// 再コンパイルし、成功したときだけ同じシェーダーファイルの既存PSOを全て差し替える
		bool ReloadPipeline(const std::string& shaderFile, RenderPassType passType, CullMode cullMode = CullMode::Back);
		// プロジェクト切替時用: カスタムPSO・メタデータ・影エントリキャッシュ・解放待ちPSOを破棄する（内蔵固定PSOは保持）。呼び出し前に WaitGPU() が必須
		void ClearCustomPipelines();
		ComPtr<ID3D12PipelineState> CreatePipeline(const char* ShaderFile, const DXGI_FORMAT* RTVFormats, unsigned int NumRenderTargets, RenderPassType passType = RenderPassType::DeferredOpaque, const char* vsEntry = "vtx", const char* psEntry = "pix", CullMode cullMode = CullMode::Back, bool wireframe = false);
		void ResolveDeferredLighting();
		[[deprecated("Use BeginForwardOpaquePass or BeginForwardTransparentPass instead")]]void BeginForwardPass(); // TODO : Delete
        void BeginForwardOpaquePass();
        void BeginForwardTransparentPass();
        void EndForwardTransparentPass();
		void ApplyPostProcess();
		void ApplyBloom();

		// フルスクリーン1パス分の定型（バリア／ビューポート／テクスチャ／定数／Draw）。
		// output の待機状態は PIXEL_SHADER_RESOURCE であることが前提で、呼び出し後も同じ状態に戻る。
		// inputLow は t7(SCENE_COLOR) に入る2枚目の入力。不要なら nullptr。
		void DrawFullScreenPass(const char* psoName,
		                        const RENDER_TARGET* input,
		                        const RENDER_TARGET* inputLow,
		                        RENDER_TARGET* output,
		                        const void* constantData = nullptr,
		                        unsigned int constantSize = 0);

		// ブルームのパラメータ。BloomComponent を作るまではここを直接いじる。
		struct BloomSettings {
			bool  Enabled   = true;
			float Threshold = 1.0f;  // これを超えた輝度がブルームになる（HDRなので1.0超えが取れる）
			float Knee      = 0.5f;  // 閾値の立ち上がりの緩さ
			float Intensity = 1.0f;  // 合成時の強さ
			float Scatter   = 0.7f;  // 広がり（大きいほど低ミップ寄り＝ぼんやり広がる）

			// 0:通常 / 1:Prefilter結果 / 2:最小ミップ / 3:最終ブルーム(合成前)
			int   DebugView = 0;
		};
		BloomSettings& GetBloomSettings() { return m_BloomSettings; }

		// 空の雲層（Sky Clouds）のパラメータ（Ace Combat 7 / 8 風の球殻ボリューム雲）
		struct SkyCloudSettings {
			bool  Enabled            = true;
			bool  RespectGBufferOnly = true;  // SkyDome（ForwardOpaque）の深度を無視し、G-Buffer 不透明物のみで雲を遮蔽する
			float SkyBgIntensity     = 1.0f;  // カメラが SkyDome 外に出たときの大気散乱背景の強さ

			// 雲層の球殻ジオメトリ（入道雲が背高く聳え立つよう CloudTop を 380 に拡大）
			float PlanetRadius       = 250000.0f;
			float CloudBottom        = 55.0f;
			float CloudTop           = 380.0f;
			float MaxDistance        = 3000.0f;

			// 雲の形・分布（下層・中層・上層＋背の高い入道雲が見える既定値）
			float Coverage           = 0.52f;
			float CloudTypeBias      = 0.38f; // プラスにするほど背の高い入道雲（積乱雲）が発達する
			float Density            = 0.085f;
			float DetailErosion      = 0.56f;
			float AnvilAmount        = 0.45f; // 入道雲の頭頂部の張り出し（かなとこ雲）の強さ
			float BaseHeightVar      = 0.65f; // 中層雲（第2層）の強さと雲底高さの揺らぎ
			float CirrusIntensity    = 0.38f; // 最上層の巻雲（筋雲）の強さ

			// ノイズ周期と風アニメーション
			float ShapeScale         = 340.0f;
			float DetailScale        = 35.0f;
			float WeatherScale       = 1800.0f;
			float WindSkew           = 28.0f;
			float WindDirectionDeg   = 25.0f;
			float WindSpeed          = 4.5f;
			float EvolveSpeed        = 0.6f;

			// ライティング・多重散乱・空気遠望（白い輝きとコブの溝の青みのある陰影を両立する設定）
			float SunIntensity       = 2.25f;
			float ForwardG           = 0.76f;
			float BackG              = -0.28f;
			float PhaseBlend         = 0.28f;
			float MultiScatter       = 0.66f;
			float PowderStrength     = 0.78f;
			float AmbientTop[3]      = { 0.75f, 0.85f, 0.98f };
			float AmbientBottom[3]   = { 0.38f, 0.49f, 0.66f };
			float HazeColor[3]       = { 0.50f, 0.66f, 0.90f };
			float HazeDistance       = 1100.0f;

			// 品質・時間蓄積・デバッグ表示
			int   MaxSteps           = 64;
			int   LightSteps         = 6;
			float TemporalBlend      = 0.88f;
			int   DebugView          = 0;     // 0:通常 / 1:Raw / 2:Temporal / 3:Distance / 4:Weather
		};
		SkyCloudSettings& GetSkyCloudSettings() { return m_SkyCloudSettings; }
		void SetViewCamera(const CAMERA_CONSTANT& camera);
		void RenderSkyClouds();
		void RegenerateSkyCloudNoise() { m_SkyCloudNoiseReady = false; }
		RENDER_TARGET* GetCloudWeatherMap() const { return m_CloudWeatherMap.get(); }
		RENDER_TARGET* GetCloudColorBuffer() const { return m_CloudColorBuffer.get(); }
		RENDER_TARGET* GetCloudDistBuffer() const { return m_CloudDistBuffer.get(); }
		RENDER_TARGET* GetCloudHistoryBuffer(unsigned int targetIdx = 0) const {
			unsigned int t = (targetIdx < 2) ? targetIdx : 0;
			unsigned int p = (m_CloudHistoryPingPong[t] + 1) & 1;
			return m_CloudHistoryBuffer[t][p].get();
		}
		// data/size を渡すと、そのパス描画時に SUBSET(b3) として定数バッファをバインドする
		void AddPostProcessPass(const std::string& name, const std::string& shaderFile, const void* data = nullptr, size_t size = 0) {
			ActivePostProcessPass pass;
			pass.name = name;
			pass.shaderFile = shaderFile;
			if (data && size > 0) {
				pass.propertyBuffer.assign(
					reinterpret_cast<const uint8_t*>(data),
					reinterpret_cast<const uint8_t*>(data) + size);
			}
			m_ActivePostProcessPasses.push_back(std::move(pass));
		}
		void ClearPostProcessPasses() { m_ActivePostProcessPasses.clear(); }
		// 未登録ならHLSLをパースして登録する（PSO生成前にマテリアルを構成したいとき用）
		const ShaderMetadata* EnsureShaderMetadata(const std::string& shaderFile);
		const ShaderMetadata* GetShaderMetadata(const std::string& name) const {
			auto it = m_ShaderMetadataMap.find(name);
			if (it != m_ShaderMetadataMap.end()) {
				return &it->second;
			}
			return nullptr;
		}

		ID3D12DescriptorHeap* GetSRVDescriptorHeap() { return m_SRVAllocator.GetHeap(); }
		D3D12_CPU_DESCRIPTOR_HANDLE GetSRVDescriptorCPUHandle() {
			return m_SRVAllocator.GetHeap()->GetCPUDescriptorHandleForHeapStart();
		}
		D3D12_GPU_DESCRIPTOR_HANDLE GetSRVDescriptorGPUHandle() { return m_SRVAllocator.GetHeap()->GetGPUDescriptorHandleForHeapStart(); }
		ID3D12CommandQueue* GetCommandQueue() { return m_CommandQueue.Get(); }

		RENDER_TARGET* GetColorBuffer() { return m_RenderTargetManager.GetColorBuffer(); }
		RENDER_TARGET* GetNormalBuffer() { return m_RenderTargetManager.GetNormalBuffer(); }
		RENDER_TARGET* GetDepthTexture() { return m_RenderTargetManager.GetDepthTexture(); }
		RENDER_TARGET* GetMaterialBuffer() { return m_RenderTargetManager.GetMaterialBuffer(); }
		RENDER_TARGET* GetEmissionBuffer() { return m_RenderTargetManager.GetEmissionBuffer(); }
		RENDER_TARGET* GetPostProcessBuffer() { return m_RenderTargetManager.GetPostProcessBuffer(); }
        RENDER_TARGET *GetShadowMapBuffer() { return m_RenderTargetManager.GetShadowMapBuffer(); }
		RENDER_TARGET* GetLightedColorBuffer() { return m_RenderTargetManager.GetLightedColorBuffer(); }
		RENDER_TARGET* GetBloomMipUp(unsigned int index) { return m_RenderTargetManager.GetBloomMipUp(index); }
		RENDER_TARGET* GetBloomMipDown(unsigned int index) { return m_RenderTargetManager.GetBloomMipDown(index); }
		unsigned int GetBloomMipCount() const { return m_RenderTargetManager.GetBloomMipCount(); }

		bool IsShadowPass() const { return m_IsShadowPass; }
		// 現在描画中のビュー／ライト行列（DirectXMath 標準の非転置・行ベクトル規約: p_clip = p_world * View * Projection）
		DirectX::XMMATRIX GetCurrentViewProjection() const;
		DirectX::XMFLOAT3 GetCurrentCameraPosition() const;
		DirectX::XMMATRIX GetCurrentLightViewProjection() const;
		unsigned int GetCurrentShadowCascade() const;

		// --- RenderStats & System Metrics (Phase 1) ---
		void SetRenderStatsEnabled(bool enabled) { m_RenderStats.SetEnabled(enabled); }
		bool IsRenderStatsEnabled() const { return m_RenderStats.IsEnabled(); }
		void BeginFrameStats() { m_RenderStats.BeginFrame(); }
		void EndFrameStats() { m_RenderStats.EndFrame(); }
		const RenderStatsSnapshot& GetLastFrameStats() const { return m_RenderStats.GetLastFrameStats(); }
		void RecordDrawCall(uint32_t vertexOrIndexCount, D3D_PRIMITIVE_TOPOLOGY topology, bool isFullscreenPass = false);
		GpuMemoryInfo GetGpuMemoryInfo() const;
		DescriptorStats GetDescriptorStats() const;

		// --- GPU Profiler & PIX Markers (Phase 2) ---
		void SetGpuProfilerEnabled(bool enabled);
		bool IsGpuProfilerEnabled() const { return m_GpuProfilerEnabled; }
		void BeginGpuFrame(uint64_t frameIndex);
		void BeginGpuScope(const char* name);
		void EndGpuScope();

		// --- Graphics Debug View / Barrier Helpers (Phase 3a) ---
		void ClearViewTarget(RenderTargetType type);
		void TransitionLightedColorToSRV();
		void TransitionLightedColorToRT();

		// --- SceneView Debug Mode (Phase 3c) ---
		void SetSceneDebugMode(SceneDebugMode mode) { m_SceneDebugMode = mode; }
		SceneDebugMode GetSceneDebugMode() const { return m_SceneDebugMode; }
	private:
		struct ActivePostProcessPass {
			std::string name;
			std::string shaderFile;
			std::vector<uint8_t> propertyBuffer; // 空ならcbufferバインドなし
		};
		std::vector<ActivePostProcessPass> m_ActivePostProcessPasses;

		static std::string MakePipelineKey(const std::string& shaderFile, RenderPassType passType, const char* vsEntry, const char* psEntry, CullMode cullMode, bool wireframe = false);
		// パス種別からRTV構成を決めてPSOを作る（キャッシュには触らない）
		ComPtr<ID3D12PipelineState> CreatePipelineForPass(const std::string& shaderFile, RenderPassType passType, const char* vsEntry, const char* psEntry, CullMode cullMode, bool wireframe = false);
		bool HasShadowEntry(const std::string& shaderFile);

		BloomSettings m_BloomSettings;

		void EnsureSkyCloudResources();
		void GenerateSkyCloudNoise();

		SkyCloudSettings                m_SkyCloudSettings;
		bool                            m_SkyCloudResourcesCreated = false;
		bool                            m_SkyCloudNoiseReady       = false;
		unsigned int                    m_SkyCloudTextureBlock     = Types::INVALID_DESCRIPTOR_INDEX;
		std::unique_ptr<TEXTURE>        m_CloudShapeTex3D;
		std::unique_ptr<TEXTURE>        m_CloudDetailTex3D;
		std::unique_ptr<RENDER_TARGET>  m_CloudWeatherMap;
		std::unique_ptr<RENDER_TARGET>  m_CloudColorBuffer;
		std::unique_ptr<RENDER_TARGET>  m_CloudDistBuffer;
		std::unique_ptr<RENDER_TARGET>  m_CloudHistoryBuffer[2][2];
		unsigned int                    m_CloudHistoryPingPong[2] = { 0, 0 };
		bool                            m_CloudHistoryValid[2]    = { false, false };
		DirectX::XMFLOAT4X4             m_PrevViewProj[2]         = {};
		CAMERA_CONSTANT                 m_ViewCamera[2]           = {};
		bool                            m_HasViewCamera[2]        = { false, false };

		// --- 静的バッファ（DEFAULT ヒープ）の保留アップロードキュー ---
		struct PendingBufferUpload {
			ComPtr<ID3D12Resource> dstResource;
			ComPtr<ID3D12Resource> stagingResource;
			UINT64                 size = 0;
			D3D12_RESOURCE_STATES  afterState = D3D12_RESOURCE_STATE_COMMON;
		};
		std::vector<PendingBufferUpload> m_PendingBufferUploads;
		void RecordBufferUploadNow(ID3D12Resource* dstResource, ComPtr<ID3D12Resource> stagingResource, UINT64 byteSize, D3D12_RESOURCE_STATES afterState);
		void FlushPendingBufferUploads();

		// --- MeshField 用 GPU 事前ベイク（サイズキー LRU キャッシュ）---
		enum class FieldReadbackState {
			None,
			Recording,
			Submitted,
			Ready
		};
		struct FieldBakeEntry {
			int                                numVertexX = 0;
			int                                numVertexY = 0;
			FieldBakeParams                    params{};
			std::unique_ptr<RENDER_TARGET>     heightMap;
			std::unique_ptr<RENDER_TARGET>     normalMap;
			ComPtr<ID3D12Resource>             readbackBuffer;
			D3D12_PLACED_SUBRESOURCE_FOOTPRINT readbackFootprint{};
			UINT64                             readbackSize = 0;
			FieldReadbackState                 readbackState = FieldReadbackState::None;
			UINT64                             readbackFenceValue = 0;
			std::vector<DirectX::XMFLOAT2>     minMaxCells;
			bool                               baked = false;
			bool                               pending = false;
			uint64_t                           lastUsedTick = 0;
		};
		static constexpr size_t kMaxFieldBakeCacheEntries = 8;
		static uint64_t MakeFieldBakeKey(int numVertexX, int numVertexY, const FieldBakeParams& params);
		void DeferReleaseFieldBakeEntry(FieldBakeEntry& entry);
		void ExecuteFieldBake(FieldBakeEntry& entry);
		void ExecutePendingFieldBakes();
		void PollFieldBakeReadbacks();

		std::unique_ptr<RENDER_TARGET>               m_FieldMinMaxMidRT;
		std::unique_ptr<RENDER_TARGET>               m_FieldMinMaxRT;
		std::unordered_map<uint64_t, FieldBakeEntry> m_FieldBakeCache;
		uint64_t                                     m_FieldBakeUseCounter = 0;
		uint64_t                                     m_FieldBakeLastActiveKey = 0;
		bool                                         m_FieldBakePsoMissing = false;
	};

#pragma endregion RenderManager

}
