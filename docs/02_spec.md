# 02. 仕様書: デバッグ機能の拡充・可視化

## 進捗

| フェーズ | 内容 | 状態 | 備考 |
| --- | --- | --- | --- |
| Phase 1 | System Info ウィンドウ / 描画・エンジン統計 / Log ウィンドウ強化 | レビュー済み | Claude Code レビュー LGTM |
| Phase 2 | CPU・GPU フレームプロファイラ / Frame Profiler ウィンドウ / PIX・RenderDoc マーカー | レビュー済み | Claude Code レビュー LGTM |
| Phase 3a | Graphics Debug の GameView 切替 | レビュー済み | Phase 3 を機能単位で分割 |
| Phase 3b | 実行制御（Pause・Step・TimeScale） | レビュー済み | Phase 3 を機能単位で分割 |
| Phase 3c | SceneView デバッグ表示モード（Wireframe / G-Buffer オーバーレイ） | レビュー済み | Phase 3 を機能単位で分割 |

---

## 1. 概要・目的

Asteroid Engine / Asteroid Editor におけるパフォーマンス計測・描画デバッグ・実行調査の効率を向上させるため、以下を実現する。

1. **システム情報と描画・エンジン統計の可視化（System Info ウィンドウ）**
   - FPS / Frame Time、CPU 使用率（プロセス / PC 全体）、メモリ使用量（プロセス RAM / システム RAM）、VRAM 使用量・予算、GPU 名、DrawCall 数、三角形数、アクティブ GameObject / Component 数、Descriptor 使用数（SRV / RTV / Material Block）をリアルタイム表示する。
2. **1フレームの処理内訳の可視化（Frame Profiler ウィンドウ ＋ 外部プロファイラ連携）**
   - CPU の階層スコープ時間と、DirectX 12 タイムスタンプクエリによる GPU パス時間を 1 フレーム単位で計測する。
   - タイムラインバー、階層ツリー、フレーム履歴グラフ、Freeze（履歴表示の一時固定）＋過去フレーム選択により、ボトルネックを特定できるようにする。
   - 同じスコープ境界に PIX / RenderDoc 向け GPU イベントマーカーを埋め込む。
3. **Graphics Debug の GameView 対応と SceneView デバッグ表示・実行制御**
   - `GraphicsDebugWindow` で `Scene View` / `Game View` を切り替え、追加 VRAM なしで両ビューの中間バッファ（G-Buffer / Shadow / LightedColor / PostProcess / Bloom Mips）を確認できるようにする。
   - `Scene View` にデバッグ表示モード（Shaded / Wireframe / Color / Normal / Material / Emission / Shadow 等）を追加する。
   - Play モード中の実行制御（Pause / 1フレーム送り Step / TimeScale 変更）を追加する。
4. **Log ウィンドウの強化**
   - キーワード検索フィルタ、自動スクロール ON/OFF、発生フレーム番号の表示を追加する。

---

## 2. スコープ（対象 / 対象外）

### 対象（In Scope）

- **Phase 1: システム情報・統計・Log 強化**
  - `SystemInfoWindowController`（独立ウィンドウ）の新設
  - CPU（プロセス / システム）、RAM（プロセス / システム）、VRAM（使用量 / 予算 / GPU 名）の収集
  - 描画統計（DrawCall 数、頂点数、三角形数、PSO 切替回数、ビュー別内訳）とエンジン統計（GameObject 数、Component 数、SRV / RTV / MaterialBlock 使用数）の収集
  - `LogWindowController` の機能強化（検索ボックス、自動スクロール切替、フレーム番号表示）
  - 計測機能のランタイム有効/無効フラグ（Engine 既定 OFF、Editor 起動時に ON）
- **Phase 2: CPU / GPU フレームプロファイラ ＋ 外部プロファイラ連携**
  - `FrameProfiler`（CPU スコープ計測、リングバッファ履歴、Freeze / スナップショット保持）
  - `GpuProfiler`（DirectX 12 `ID3D12QueryHeap` + Readback バッファによる GPU タイムスタンプ計測、ダブルバッファ同期）
  - `FrameProfilerWindowController`（独立ウィンドウ：フレーム履歴グラフ、タイムラインバー、CPU/GPU 階層ツリー、Freeze / フレーム選択）
  - PIX / RenderDoc 向け GPU イベントマーカー（D3D12 標準 `ID3D12GraphicsCommandList::BeginEvent` / `EndEvent` 直接呼び出し）
- **Phase 3a: Graphics Debug の GameView 切替**
  - `GraphicsDebugWindowController` のビュー切替（`Scene View` / `Game View`）と `EditorApp::Draw()` の描画順切替
  - カメラ不在時の `ClearViewTarget()` と警告バナー表示、`LightedColorBuffer` のドッキング表示用リソースバリア
- **Phase 3b: 実行制御（Pause・Step・TimeScale）**
  - `EngineCore::Time` の `TimeScale`・`UnscaledTime`・`TickMode` 追加、`Engine::Update(TickMode)` / `UpdatePaused`、`ObjectManager::UpdateObjectByID`
  - `EditorApp` の Play 中 Pause / Step / TimeScale UI、`EditorCameraController` の `UnscaledDeltaTime` 対応
- **Phase 3c: SceneView デバッグ表示モード**
  - `SceneViewWindowController` のデバッグ表示モード切替（Shaded / Wireframe / G-Buffer オーバーレイ）
  - `RenderManager` のワイヤーフレーム PSO キャッシュ・ホットリロード対応とデバッグ出力ソース切替（SceneView のみ適用）

### 対象外（Out of Scope）

- `GraphicsDebugWindow` での SceneView / GameView 同時並列表示（コピー用中間バッファの二重化）
- ネットワーク経由のリモートプロファイリング、CSV/JSON へのプロファイル結果ファイル書き出し
- メモリアロケータのフックによる C++ ヒープ詳細プロファイリング（OS レベルのプロセス RAM のみ対象）
- `Player.exe`（製品ビルド）向けのゲーム内デバッグオーバーレイ UI
- ImGui への日本語フォント導入（既存方針どおり、ImGui 表示ラベルはすべて英語とする）

---

## 3. 設計・アーキテクチャ

### 3.1 ウィンドウ構成と共通方針

- `WindowManager::Initialize()` に以下の新規独立ウィンドウを登録する（既存 `GraphicsDebugWindowController`・`LogWindowController` は拡張）：
  - `SystemInfoWindowController`（ウィンドウ名: `"System Info"`）
  - `FrameProfilerWindowController`（ウィンドウ名: `"Frame Profiler"`）
  - `GraphicsDebugWindowController`（ウィンドウ名: `"Graphics Debug Window"`、既存拡張）
  - `LogWindowController`（ウィンドウ名: 既存の動的タイトル `"Log"` / `"Log (N errors)"` を維持、既存拡張）
- **ImGui UI 表示言語**: 既存 `EditorApp.cpp` の方針に従い、ImGui 上のラベルは英語で統一する。
- **Player.exe への影響最小化**:
  - プロファイラ・統計収集は `Engine` 側でランタイムフラグ（既定 `false`）により制御する。
  - `EditorApp` コンストラクタ内の `m_Engine.Initialize()` 直後で `RenderManager::SetRenderStatsEnabled(true)`、`Profiler::SetEnabled(true)`、`RenderManager::SetGpuProfilerEnabled(true)` をまとめて有効化し、`Player.exe` では既定のまま（無効）とすることで、ビルド構成を増やさず実行オーバーヘッドを最小限に抑える。

---

### 3.2 Phase 1: システム情報・統計・Log 強化

#### 新規・変更ファイル
- **新規**: `Engine/Source/Utility/RenderStats.h` / `.cpp`（描画・リソース統計）
- **新規**: `Editor/Utility/SystemMonitor.h` / `.cpp`（OS/DXGI メトリクス収集）
- **新規**: `Editor/GUIController/SystemInfoWindowController.h` / `.cpp`
- **変更**: `Engine/Source/Utility/FrameTime.h` / `.cpp`（`GetUnscaledDeltaTime()` 追加、`s_FrameCount` の `std::atomic<uint64_t>` 化）
- **変更**: `Engine/Source/Render/DescriptorAllocator.h` / `.cpp`（`m_PoolCapacity` メンバ追加と `GetPoolCapacity()` 追加）
- **変更**: `Engine/Source/Render/GraphicsDevice.cpp`（`EnumAdapters` の `IDXGIAdapter3` 不正キャストを `EnumAdapters1` + `As<IDXGIAdapter3>` へ修正）
- **変更**: `Engine/Source/Render/RenderManager.h` / `.cpp`（`SetRenderStatsEnabled(bool)`、DrawCall/三角形/PSO 計測フック、Adapter 情報・VRAM 情報・Descriptor 統計の取得 API、`Present(2, 0)` → `Present(0, 0)` による VSync 無効化）
- **変更**: `Engine/Source/Component/Polygon/MeshRenderer.cpp`（`RecordDrawCall` 呼び出し追加）
- **変更**: `Engine/Source/Component/Polygon/SpriteRenderer.cpp`（`RecordDrawCall` 呼び出し追加）
- **変更**: `Engine/Source/Utility/Log.h` / `.cpp`（`Entry` に `uint64_t frameCount` 追加、`Log.cpp` の集成体初期化更新）
- **変更**: `Editor/EditorApp.cpp`（起動時に `SetRenderStatsEnabled(true)` 設定、`BeginFrameStats()` / `EndFrameStats()` 呼び出し）
- **変更**: `Editor/Main.cpp`、`Player/Main.cpp`（メインループの `1000 / 60 / 5` フレーム間隔制限を撤廃し、FPS 無制限化）
- **変更**: `Editor/GUIController/LogWindowController.h` / `.cpp`（検索・自動スクロール・フレーム番号表示）
- **変更**: `Editor/GUIController/WindowManager.cpp`（新規ウィンドウ登録）
- **変更**: `Engine/Core.vcxproj` / `.filters`、`Editor/Editor.vcxproj`（StaticLibrary） / `.filters`（新規ファイル登録）。`Psapi.lib` は `SystemMonitor.cpp` 内の `#pragma comment(lib, "Psapi.lib")` でリンクする（StaticLibrary から `AsteroidEditor.exe` へ自動伝播）。

#### データ構造・API 設計

1. **`EngineCore::Render::RenderStats` / `RenderStatsSnapshot`**（`ENGINE_API`）
   ```cpp
   struct RenderStatsSnapshot {
       uint32_t drawCallCount = 0;
       uint32_t vertexCount = 0;
       uint32_t triangleCount = 0;
       uint32_t psoBindCount = 0;
       // ビュー・パス別内訳
       uint32_t shadowDrawCalls = 0;
       uint32_t gameViewDrawCalls = 0;
       uint32_t sceneViewDrawCalls = 0;
       uint32_t postProcessDrawCalls = 0; // Deferred / Bloom / PostProcess / Screen コピー等の全画面パス
   };
   ```
   - 所有者と API: `RenderManager` が `RenderStats` インスタンスを保持し、`RenderManager::SetRenderStatsEnabled(bool)`（既定 `false`、Editor 起動時に `true`）で有効/無効を制御、`BeginFrameStats()` / `EndFrameStats()` でフレーム単位にリセット・スナップショット確定、`GetLastFrameStats()` で直前フレームの `RenderStatsSnapshot` を取得する。
   - 記録箇所: 実際に D3D12 の `DrawIndexedInstanced` / `DrawInstanced` を呼ぶ以下の 3 箇所から `RenderManager::RecordDrawCall(uint32_t vertexOrIndexCount, D3D_PRIMITIVE_TOPOLOGY topology, bool isFullscreenPass = false)` を経由して記録する。
     - `Engine/Source/Component/Polygon/MeshRenderer.cpp`
     - `Engine/Source/Component/Polygon/SpriteRenderer.cpp`
     - `Engine/Source/Render/RenderManager.cpp`（`DrawScreen` による全画面パス。`isFullscreenPass = true` として渡す）
   - **内訳判定・算出ルール**:
     - `drawCallCount`: 上記すべての呼び出しで +1（シャドウの 3 カスケード × ライト数も個別の DrawCall としてそのまま加算）。
     - ビュー別内訳: `isFullscreenPass == true` → `postProcessDrawCalls++`、それ以外で `m_IsShadowPass == true` → `shadowDrawCalls++`、`GetCurrentTarget() == GAME_VIEW` → `gameViewDrawCalls++`、`GetCurrentTarget() == SCENE_VIEW` → `sceneViewDrawCalls++`（`drawCallCount` はこれら 4 内訳の合計に一致する）。
     - 三角形数: `D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST` は `count / 3`、`D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP` は `count >= 3 ? count - 2 : 0`、その他のトポロジは `0`。
   - `RenderManager` に `ID3D12PipelineState* m_LastBoundPSO = nullptr;` を保持し、`SetPipelineState()` で実際に PSO が変わった場合のみ `psoBindCount` を加算する。`m_GraphicsCommandList->Reset(..., m_PipelineState["Deferred"].Get())` が呼ばれる箇所（`FrameEnd()` および `ApplyPendingResizes()`）では `m_LastBoundPSO = m_PipelineState["Deferred"].Get();` へリセットする。

2. **GPU / VRAM / Descriptor 情報（`RenderManager` 取得 API）**
   - `struct GpuMemoryInfo { std::string adapterName; uint64_t vramUsageBytes; uint64_t vramBudgetBytes; uint64_t dedicatedVideoMemoryBytes; };`
   - **前提修正（`GraphicsDevice::Init`）**: 現行の `m_Factory->EnumAdapters(0, (IDXGIAdapter**)m_Adapter.GetAddressOf())` は `IDXGIAdapter` を `IDXGIAdapter3` へ強制キャストしており未定義動作となるため、`ComPtr<IDXGIAdapter1>` を `EnumAdapters1(0, &adapter1)` で取得し、`D3D12CreateDevice(adapter1.Get(), ...)` に `adapter1` を渡す。その上で `adapter1.As(&m_Adapter)`（`QueryInterface`）で `IDXGIAdapter3` へ変換する。変換失敗時は `m_Adapter` が `nullptr` となるため、`RenderManager` 側でも `m_Adapter != nullptr` を確認し、null の場合は `GetDesc1()` / `QueryVideoMemoryInfo()` をスキップして空文字・`0` でフォールバックする。
   - `m_Adapter->GetDesc1()` で GPU 名・専用 VRAM 総量、`m_Adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info)` で現在使用量と予算を取得する。
   - `struct DescriptorStats { uint32_t srvUsed; uint32_t srvCapacity; uint32_t rtvUsed; uint32_t rtvCapacity; uint32_t materialBlockUsed; uint32_t materialBlockCapacity; };`
     - `DescriptorAllocator` に `uint32_t m_PoolCapacity = 0;` を追加して `Init()` で保持し、`GetPoolCapacity()` を提供する。
     - `materialBlockCapacity = MATERIAL_BLOCK_MAX`、`materialBlockUsed = MATERIAL_BLOCK_MAX - static_cast<uint32_t>(m_MaterialBlockPool.size())` で算出する。
     - SRV 使用数には定数バッファリングおよび ImGui 用 SRV も含まれるため、UI 上は `"SRV (Total Pool)"` 等として誤解を防ぐ。

3. **`Editor::SystemMonitor`**
   - OS メトリクス（CPU / RAM）を直接収集し、VRAM・Descriptor・描画統計は `RenderManager` の取得 API を経由して参照する。
   - 更新間隔: 約 0.5 秒ごと（毎フレーム OS API を叩く負荷と数値のちらつきを防ぐ）。FPS / FrameTime は毎フレームの実フレーム間隔（`Present` 待ち込みの `UnscaledDeltaTime`）のリングバッファ（直近 120 フレーム）から平均・最小・最大を算出する（`UnscaledDeltaTime` は `MaxDeltaTime = 0.25f` で頭打ちされるため、4 FPS 未満は 4.0 FPS 相当で下限クランプされることを許容する）。
   - **CPU 使用率**:
     - プロセス CPU 使用率: `GetProcessTimes(GetCurrentProcess(), ...)` の `(kernel + user)` 差分 ÷ `(wallTime 差分 × 論理コア数)` × 100%（0〜100% へクランプ）。
     - PC 全体 CPU 使用率: `GetSystemTimes(&idle, &kernel, &user)` の `(kernel + user - idle)` 差分 ÷ `(kernel + user)` 差分 × 100%。
   - **RAM 使用量**:
     - プロセス RAM: `GetProcessMemoryInfo`（`#pragma comment(lib, "Psapi.lib")` でリンク）の `WorkingSetSize` / `PrivateUsage`。
     - システム RAM: `GlobalMemoryStatusEx` の `ullTotalPhys` / `ullAvailPhys`。
   - **エンジン統計**: `ObjectManager::GetObjects()` からアクティブ / 非アクティブ GameObject 数・総 Component 数を集計。

4. **`Log` / `LogWindowController` の強化**
   - `EngineCore::Log::Entry` に `uint64_t frameCount = 0;` を追加し、`Log.cpp` の集成体初期化および `Log::Write` 時に `EngineCore::Time::GetFrameCount()` を設定（同一メッセージ連続時の `repeatCount` 加算時は最新フレーム番号へ更新）。他スレッドから `Log::Write` される可能性に備え、`FrameTime.cpp` の `s_FrameCount` は `std::atomic<uint64_t>` とする。
   - `LogWindowController` ツールバーに追加:
     - テキスト検索入力欄（ログ本文 `entry.message` に対する大文字小文字を区別しない部分一致フィルタ、`ImGui::InputTextWithHint("##Search", "Search...", ...)`）。検索文字列が変化したフレームも既存の `filterChanged` を `true` にして `m_VisibleIndices` を再構築する。
     - `Auto-scroll` チェックボックス（既定 `true`）。既存の `LogWindowController.cpp` にある末尾追従ロジック（`GetScrollY() >= GetScrollMaxY()`）を削除して置き換え、ON のときは新規ログ追加時（`revision` 変化時）に末尾へ自動スクロール（`SetScrollHereY(1.0f)`）し、OFF のときは自動スクロールしない。
   - 各行の表示形式: `[F:<frameCount>] HH:MM:SS [Level] <message> (x<repeat>)`（ウィンドウタイトルの動的エラー件数表示 `"Log (N errors)"` は既存実装どおり維持）。

---

### 3.3 Phase 2: CPU・GPU フレームプロファイラ ＋ 外部プロファイラ連携

#### 新規・変更ファイル
- **新規**: `Engine/Source/Utility/Profiler.h` / `.cpp`（CPU スコーププロファイラ ＋ 履歴管理）
- **新規**: `Engine/Source/Render/GpuProfiler.h` / `.cpp`（D3D12 タイムスタンプクエリ ＋ PIX/RenderDoc マーカー）
- **新規**: `Editor/GUIController/FrameProfilerWindowController.h` / `.cpp`
- **変更**: `Editor/EditorApp.cpp`、`Engine/Source/Manager/Engine.cpp`、`Engine/Source/Render/RenderManager.h` / `.cpp`、`Engine/Source/Render/RenderSystem.cpp`（各パスに CPU/GPU スコープ埋め込み）
- **変更**: `Editor/GUIController/WindowManager.cpp`
- **変更**: `Engine/Core.vcxproj` / `.filters`、`Editor/Editor.vcxproj`（StaticLibrary） / `.filters`（新規ファイル登録、`EditorApp.cpp` は既存どおり `Editor/AsteroidEditor.vcxproj` 側でビルド）

#### CPU プロファイラ設計（`EngineCore::Profiler`）

- RAII マクロ `PROFILE_CPU_SCOPE(name)` を提供。無効時は `ENGINE_API` の `Profiler::IsEnabled()`（内部は `static std::atomic<bool>`）による軽量な判定のみで即リターンする。
- 1フレームの記録構造:
  ```cpp
  struct CpuScopeSample {
      const char* name;   // 静的文字列リテラルのみ許可（所有権を持たない）
      double startMs;     // フレーム開始からの相対時間 (ms)
      double durationMs;  // 処理時間 (ms)
      uint16_t depth;     // ネスト深さ (0 = ルート)
      int16_t parentIndex;// 親サンプルのインデックス (-1 = ルート)
  };
  ```
- **履歴リングバッファ管理（`Profiler` が単独所有）**:
  - `Profiler` が直近 120 フレーム分の `FrameProfileData`（`frameIndex`, `totalFrameMs`, `cpuWorkMs`, `totalGpuMs`, `cpuScopes`, `gpuScopes`）をリングバッファで保持する。
  - フレーム番号の基準を Log / GPU 結果と一致させるため、`EditorApp::Update()` 冒頭で `Profiler::BeginFrame(Time::GetFrameCount() + 1)`、`EditorApp::Draw()` 末尾で `Profiler::EndFrame()` を呼ぶ（フレーム内の `Time::Tick()` によるインクリメント後の値と一致する）。
  - 1〜2 フレーム遅れて到着する GPU 計測結果は、`Profiler::AttachGpuResult(uint64_t frameIndex, double totalGpuMs, const std::vector<GpuScopeSample>& scopes)` で対応する `frameIndex` の履歴エントリへ後から反映する。
  - `Profiler::SetFrozen(bool)` が `true` の間は、履歴リングバッファへの新規フレーム追加（および上書き）を停止し、表示中の過去フレーム群を固定する（Play 制御の Pause とは独立）。なお、Freeze 直後に 1〜2 フレーム遅延で到着した GPU 結果については、固定中の履歴リングバッファ内に一致する `frameIndex` が存在すれば反映する（直近フレームの GPU 時間が 0 のままになるのを防ぐ）。
  - **スレッド制約**: `PROFILE_CPU_SCOPE` はメインスレッド専用とし、他スレッドからの呼び出しは禁止する。
- **Present / Fence 待ち時間の分離**:
  - `RenderManager::FrameEnd()` 内のスコープを `ExecuteCommandList`、`Present`、`WaitFence` に分割し、`Frame` ルート全体（`totalFrameMs`）から `"Present"` と `"WaitFence"` を除外した純粋な CPU 処理時間（`cpuWorkMs = totalFrameMs - (Present + WaitFence)`）を算出・表示することで、CPU ボトルネックを判別できるようにする。
- **計測対象の主要スコープ**:
  - `Frame` (ルート)
    - `Update`
      - `Time & Input`
      - `ScriptSystem::Update` (HotReload)
      - `FlushRemovedObjects`
      - `SceneManager::ConsumePending`
      - `ObjectManager::UpdateObjects`
      - `ObjectManager::LateUpdateObjects`
    - `Draw`
      - `BeginFrame (PendingResizes)`
      - `RenderView (GameView)` / `RenderView (SceneView)`
        - `ShadowPass`
        - `GBufferPass`
        - `DeferredLighting`
        - `ForwardOpaque`
        - `ForwardTransparent`
        - `Bloom`
        - `PostProcess`
        - `BlitToViewTarget`
      - `ImGui Pass`
      - `FrameEnd`
        - `ExecuteCommandList`
        - `Present`
        - `WaitFence`

#### GPU プロファイラ設計（`EngineCore::Render::GpuProfiler`）

- **初期化・解放ライフサイクル**:
  - 既定では無効とし、`Player.exe` では GPU リソースを一切確保しない。
  - `EditorApp` コンストラクタ内（`m_Engine.Initialize()` の直後）で `RenderManager::SetGpuProfilerEnabled(true)` を呼んだタイミングで、`ID3D12QueryHeap` と Readback バッファを遅延生成する。
  - 解放は `RenderManager::~RenderManager()` で `WaitGPU()` による GPU 完了待ちを行った後、Readback バッファを `Unmap` してから解放する（`DeferredReleaseQueue` は使わず終了時同期解放）。
- **DirectX 12 タイムスタンプクエリ**:
  - `ID3D12QueryHeap`（`D3D12_QUERY_HEAP_TYPE_TIMESTAMP`、1フレームあたり最大 128 クエリ = 64 スコープ × ダブルバッファ 2 フレーム分 = 256 クエリ）。
  - Readback バッファ（`D3D12_HEAP_TYPE_READBACK`、`UINT64[256]`）を常時 Map して保持。
  - `m_CommandQueue->GetTimestampFrequency(&m_GpuFrequency)` でタイムスタンプ周波数を取得（有効化時に1回）。
- **ダブルバッファ同期と読み戻し**:
  - スロット（0 / 1）ごとに `bool valid = false`、`uint64_t frameIndex = 0`、`uint32_t queryCount = 0` を管理する。初期化直後・有効化直後・リサイズ時は `valid = false` とし、有効な書き込みが完了していないスロットを読み出さない。
  - `GpuProfiler::BeginFrame()` は必ず `Engine::BeginFrame()`（`ApplyPendingResizes()`）の **後** に呼び出す。`ApplyPendingResizes()` はリサイズが保留されていないフレームでは早期リターンして `Reset` を行わないため、実際にリサイズが実行された場合のみ内部で `GpuProfiler::InvalidateAllSlots()` を呼び出し、ダブルバッファ両スロットの `valid` を `false` にしてそのフレームの `CollectResults()` をスキップする。
  - 現在のバックバッファインデックス `m_RTIndex`（0 or 1）に対応するスロットへ `EndQuery` を記録し、`RenderManager::FrameEnd()` の PRESENT バリア後・コマンドリスト `Close()` 直前に `GpuProfiler::EndFrame()` で `ResolveQueryData` を積んでそのスロットの `valid = true` とする。
  - `RenderManager::FrameEnd()` 内で `Present` 後に `m_RTIndex` が切り替わり、`m_Fence` でそのスロットの前回の GPU 実行完了を確認した直後に、`valid == true` のスロットのみ Readback バッファから読み出し、`endTick >= startTick` を検証した上で `durationMs = (endTick - startTick) * 1000.0 / m_GpuFrequency` を算出する（64 スコープ超過分は記録しない）。
  - GPU 結果は仕様上 **1〜2 フレーム遅延** するが、フレーム番号（`frameIndex`）を紐づけて履歴へ反映する。
- **GPU スコープの記録構造と計測対象**:
  - `GpuScopeSample` は `CpuScopeSample` と同形（`const char* name; double startMs; double durationMs; uint16_t depth; int16_t parentIndex;`）とし、`GpuProfiler::BeginScope` / `EndScope` 内のスコープスタックで `depth` と `parentIndex` を復元する。
  - `ShadowPass` はライト・カスケード単位ではなく `ShadowPass` 1 スコープにまとめる。
  - `Frame (GPU Total)`
    - `GameView` / `SceneView`（実行順どおり）
      - `ShadowPass`
      - `GBufferPass`
      - `DeferredLighting`
      - `ForwardOpaque`
      - `ForwardTransparent`
      - `Bloom`
      - `PostProcess`
      - `BlitToTarget`
    - `ImGui`
- **PIX / RenderDoc イベントマーカー**:
  - `GpuProfiler::BeginScope(cmdList, name)` / `EndScope(cmdList)` の中で、タイムスタンプ記録と同時に GPU マーカーを発行する。
  - 外部ライブラリ（WinPixEventRuntime）への追加依存を避けるため、`d3d12.h` 標準の `ID3D12GraphicsCommandList::BeginEvent(UINT Metadata, const void* pData, UINT Size)` / `EndEvent()` を使用する。`PIX_EVENT_UNICODE_VERSION` は `d3d12.h` には含まれないため、UTF-16 文字列用の `constexpr UINT kPixEventUnicodeVersion = 0;` を自前定義し、`Size` には終端 NUL 文字を含むバイト数 `(wcslen(wideName) + 1) * sizeof(wchar_t)` を渡す。

#### Frame Profiler ウィンドウ UI 設計（`FrameProfilerWindowController`）

- **履歴参照**: `Profiler` が所有する直近 120 フレームの履歴リングバッファを読み取り専用で参照する。
- **コントロールバー**:
  - `Freeze` / `Resume` ボタン（`Profiler::SetFrozen` を切り替え、Freeze 中は履歴更新を停止して任意の過去フレームを調査可能）
  - 選択中フレーム番号の表示（例: `Frame #1234 | CPU Work: 4.21 ms (Frame: 33.3 ms) | GPU: 3.15 ms`）
- **フレーム履歴グラフ**:
  - `ImDrawList` で直近 120 フレームの棒グラフを描画（CPU Work / GPU 切替または重ね表示）。
  - 16.67ms（60 FPS）と 33.33ms（30 FPS）の基準線を描画（Phase 1 で `Present(0, 0)` へ変更し VSync 制限なしとする前提）。
  - 棒をクリックするとそのフレームを選択（同時に自動で Freeze に切替）。
- **タイムラインバー（CPU / GPU 並列または上下 2 レーン）**:
  - `ImDrawList` でネスト深さごとの横バーを描画。スコープ名から決定論的に色を生成。
  - ホバー時にツールチップで `Name / Start / Duration (ms) / % of Frame` を表示。
- **階層ツリーテーブル（`ImGui::BeginTable`）**:
  - 列: `Scope`（インデント付きツリー表示）, `Time (ms)`, `Self (ms)`, `% of Frame`
  - CPU タブ / GPU タブで切り替え（または上下分割表示）。

---

### 3.4 Phase 3a: Graphics Debug の GameView 切替

#### 変更ファイル
- **変更**: `Engine/Source/Manager/Engine.cpp`（カメラ不在時に `ClearViewTarget` を呼ぶ分岐）
- **変更**: `Engine/Source/Render/RenderManager.h` / `.cpp`（`ClearViewTarget(RenderTargetType)` 追加、`LightedColorBuffer` の ImGui 表示用ステート遷移ヘルパー追加）
- **変更**: `Editor/EditorApp.h` / `.cpp`（`DebugViewSource` に応じた描画順切替、`HasActiveGameCamera()` 公開、`ImGuiController::EndFrame()` 前後の `LightedColorBuffer` バリア）
- **変更**: `Editor/GUIController/GraphicsDebugWindowController.h` / `.cpp`（`Scene View` / `Game View` 切替コンボボックス、カメラ未存在時の警告バナー表示）

#### 詳細設計

- `enum class DebugViewSource { SceneView, GameView };` および毎フレームの `bool m_HasActiveGameCamera` を `EditorApp` に保持し、`GetDebugViewSource()` / `SetDebugViewSource(DebugViewSource)` / `HasActiveGameCamera()` を公開する（既定: `SceneView`。`SceneViewWindowController` が `EditorApp::GetEditorCameraID()` を参照する既存流儀に合わせる）。
- `EditorApp::Draw()` で `FindGameCamera(m_EditorCameraID)` の結果を `m_HasActiveGameCamera` に記録し、ビュー描画順を切り替える:
  - `SceneView` 選択時（従来どおり）: `GAME_VIEW` → `SCENE_VIEW`
  - `GameView` 選択時: `SCENE_VIEW` → `GAME_VIEW`
- これにより、ImGui パス開始時点で G-Buffer / Shadow / LightedColor / PostProcess / Bloom Mips に選択中ビューの結果がそのまま残る（追加 VRAM・コピーコストゼロ）。
- **境界条件（GameCamera 不在時）**: 現行 `Engine::RenderView` は `camera == nullptr` でも `DrawGeometryBegin()` を呼んで G-Buffer 4 枚を `PSR -> RT` に遷移・クリアしたまま `ResolveDeferredLighting` を通らず抜けるため、G-Buffer が `RT` 状態のまま残る問題がある。これを解消するため、`camera == nullptr` 時は G-Buffer パスを通さず対象ビューターゲット（`GAME_VIEW` / `SCENE_VIEW`）だけを `PSR -> RT -> 黒クリア -> PSR` する `RenderManager::ClearViewTarget(RenderTargetType)` を呼ぶ。これにより G-Buffer は安全な `PSR` 状態（直前パスの結果）を保ち、同時に `GraphicsDebugWindow` 上では `GameView` 選択中かつ GameCamera 不在時に警告バナー `"No active Game Camera in scene (buffers show previous pass)"` を表示する。
- **リソースステート整合性**: 既存の `DrawEnd()` 末尾で `m_LightedColorBuffer` が `RENDER_TARGET` 状態に戻されているため、ImGui パスで `GraphicsDebugWindow` が `SRVHandle` として参照する際に D3D12 Debug Layer 警告が出る可能性がある。メインコマンドリストで `ImGuiController::EndFrame()`（`ImGui_ImplDX12_RenderDrawData` 実行箇所）の前に `m_LightedColorBuffer` を `PIXEL_SHADER_RESOURCE` へ遷移し、`ImGuiController::EndFrame()` の直後かつ `Engine::EndFrame()` の前に `RENDER_TARGET` へ戻すことで整合性を保つ。なお、マルチビューポート（`ImGuiConfigFlags_ViewportsEnable`）でフローティング化された別 OS ウィンドウは別コマンドリストで描画されるため、本バリアの保護対象はメインウィンドウへのドッキング表示時のみとし、フローティング時の警告は一旦許容する（問題が出た場合に別途検討）。

---

### 3.5 Phase 3b: 実行制御（Pause / Step / TimeScale）

#### 変更ファイル
- **変更**: `Engine/Source/Utility/FrameTime.h` / `.cpp`（`TimeScale`, `UnscaledTime`, `TickMode` 追加、`GetTime()` のスケール済み累積時間化およびコメント更新）
- **変更**: `Engine/Source/Manager/Engine.h` / `.cpp`（`Engine::Update(Time::TickMode mode = Time::TickMode::Normal)` への拡張、一時停止用 `UpdatePaused(std::optional<uint64_t> editorCameraObjectID)` 追加）
- **変更**: `Engine/Source/Manager/ObjectManager.h` / `.cpp`（指定 ID のオブジェクトのみ更新する `UpdateObjectByID(uint64_t id)` 追加）
- **変更**: `Engine/Source/Render/RenderManager.h` / `Engine/Shader/Common.hlsli`（`FRAME_CONSTANT::Time` のコメント更新）
- **変更**: `Editor/EditorApp.h` / `.cpp`（Pause / Step / TimeScale 状態とツールバー UI）
- **変更**: `Editor/Component/EditorCameraController.cpp`（`Time::GetUnscaledDeltaTime()` を使用）

#### 詳細設計

- `EngineCore::Time` の拡張（`FrameTime.h` / `.cpp`、Phase 1 で追加した `GetUnscaledDeltaTime()` と `s_FrameCount` atomic 化を前提に拡張）:
  - `enum class TickMode { Normal, PausedNoAdvance, Step };`
  - `ENGINE_API void SetTimeScale(float scale)`（0.0f〜10.0f にクランプ、既定 1.0f）
  - `ENGINE_API float GetTimeScale()`
  - `ENGINE_API double GetUnscaledTime()`（最初の Tick からの実経過秒数、頭打ち・スケールなし）
  - `ENGINE_API float GetDeltaTime()`（現在のフレームのスケール済み経過秒数）
  - `ENGINE_API double GetTime()`（スケール済み累積時間: 毎フレーム `s_ScaledTime += s_DeltaTime` を加算。従来の「頭打ちなし実時間」から「頭打ち・スケール済み累積時間」へ仕様変更し、Pause 中や `TimeScale == 0.0f` の間は水面等のシェーダーアニメや Lua の `Time.GetTime()` も停止させる。ブレークポイント停止後は `MaxDeltaTime` 頭打ちにより実時間とずれることを意図どおりの仕様とし、従来の実時間が必要な箇所は `GetUnscaledTime()` を使用する）
  - `ENGINE_API void Tick(TickMode mode = TickMode::Normal)` の挙動:
    - `Normal`: `s_DeltaTime = s_UnscaledDeltaTime * s_TimeScale`、`s_ScaledTime += s_DeltaTime`
    - `PausedNoAdvance`: `s_UnscaledDeltaTime` / `s_UnscaledTime` / `s_FrameCount` のみ更新し、`s_DeltaTime = 0.0f`、`s_ScaledTime` は進めない
    - `Step`: `s_DeltaTime = (s_TimeScale > 0.0f) ? (s_UnscaledDeltaTime * s_TimeScale) : s_UnscaledDeltaTime` とし、`s_ScaledTime += s_DeltaTime`（`TimeScale > 0` 時は設定スケール通り、`TimeScale == 0` 時は `UnscaledDeltaTime` で 1 フレーム進める）
- `EditorCameraController::Update()` は `Time::GetUnscaledDeltaTime()` を使用し、Pause 中や TimeScale 変更中でも一定速度で操作可能にする。
- `EditorApp` の状態:
  - `bool m_IsPaused = false;`
  - `bool m_StepRequested = false;`
  - `TimeScale` の値は二重管理を避け、`EngineCore::Time::GetTimeScale()` / `SetTimeScale()` を唯一の正として直接参照・更新する。
- `EditorApp::DrawToolbar()`（メインメニューバー）に配置:
  - `Play` / `Stop` ボタン（既存）
  - Play 中のみ有効: `Pause` / `Resume` ボタン、`Step` ボタン（Pause 中のみ有効）、`Scale` ドラッグ/プリセット（`0.25x`, `0.5x`, `1.0x`, `2.0x`）
  - Stop 時に `m_IsPaused = false`、`m_StepRequested = false`、`Time::SetTimeScale(1.0f)` へリセットする。
- `EditorApp::Update()` の挙動:
  - 非 Play 時、または Play かつ非 Pause 時: 通常どおり `m_Engine.Update(Time::TickMode::Normal)`（既定引数）を実行。
  - Play かつ Pause かつ `m_StepRequested == true` 時: `m_StepRequested = false` に戻し、`m_Engine.Update(Time::TickMode::Step)` で 1 フレーム分だけシミュレーションを進める。
  - Play かつ Pause かつ `!m_StepRequested` 時: `m_Engine.UpdatePaused(m_EditorCameraID)` を呼び、内部で `Time::Tick(Time::TickMode::PausedNoAdvance)`、`Input::Update()`、`m_ObjectManager->FlushRemovedObjects()`、および `m_ObjectManager->UpdateObjectByID(*m_EditorCameraID)` による **EditorCamera のみの `ExecUpdate()`** を実行し、その他の GameObject の `UpdateObjects` / `LateUpdateObjects` とスクリプト実行はスキップする。

---

### 3.6 Phase 3c: SceneView デバッグ表示モード

#### 変更ファイル
- **変更**: `Engine/Source/Render/RenderManager.h` / `.cpp`（`SceneDebugMode`、ワイヤーフレーム PSO キャッシュ、SceneView デバッグ出力切替）
- **変更**: `Editor/EditorApp.cpp`（`SCENE_VIEW` 描画前後のみ `SetSceneDebugMode` を適用、`GAME_VIEW` は常に `Shaded`）
- **変更**: `Editor/GUIController/SceneViewWindowController.h` / `.cpp`（ツールバーにデバッグ表示モード切替コンボボックスを追加）

#### 詳細設計

- `enum class SceneDebugMode { Shaded, Wireframe, ColorBuffer, NormalBuffer, MaterialBuffer, EmissionBuffer, ShadowMap };`
- `SceneViewWindowController::Draw()` の Gizmo ツールバー右横に `Mode` コンボボックスを追加（既定 `Shaded`）。
- **適用範囲**: `EditorApp::Draw()` で `SCENE_VIEW` の `RenderView` 前後だけ `RenderManager::SetSceneDebugMode(mode)` を設定し、`GAME_VIEW` 描画時は常に `Shaded` とする。
- **Wireframe モードの実現**:
  - `MakePipelineKey` / `CreatePipelineForPass` / `GetOrCreatePipeline` / `CreatePipeline` に `bool wireframe = false` 引数を追加し、`MakePipelineKey` の末尾に `|wireframe`（または `|1` / `|0`）を付与する。`GetOrCreatePipeline` 呼び出し側（または内部）で `m_SceneDebugMode == SceneDebugMode::Wireframe` を渡す。
  - `CreatePipeline` で `wireframe == true` かつ `passType != RenderPassType::PostProcess` の場合のみ `RasterizerState.FillMode = D3D12_FILL_MODE_WIREFRAME` で PSO を生成・キャッシュする（シャドウパスは名前付き PSO `"Shadow"` を使うため影響を受けない。一方、`SpriteRenderer` は `GetOrCreatePipeline` を通るため Wireframe モード時はスプライトもワイヤーフレーム表示される）。
  - 初回 Wireframe 切替時は `CreatePipeline` 内の同期シェーダーコンパイルにより一時的なヒッチが発生しうるが、デバッグ機能のため許容する（事前生成は行わない）。
  - ホットリロード時、`RenderManager::ReloadPipeline` は `shaderFile + "|"` の前方一致で `m_PipelineCache` から削除するため、Solid / Wireframe 両方のキャッシュエントリが安全に破棄される。リロード直後に再登録されるのは `wireframe = false` の Solid 側のみであり、Wireframe 側は次回 Wireframe 描画時に遅延再生成される。
- **G-Buffer / Shadow オーバーレイモードの実現**:
  - `RenderManager::DrawEnd()` で `lightedColorBuffer` を `SCENE_VIEW` へコピーする際、`m_SceneDebugMode` が `ColorBuffer` / `NormalBuffer` / `MaterialBuffer` / `EmissionBuffer` / `ShadowMap` のいずれかなら、コピー元テクスチャを該当バッファへ差し替える。

---

## 4. 処理フロー・状態遷移

### 1フレームの全体フロー（Editor 実行時）

```
[Frame Start] Profiler::BeginFrame(Time::GetFrameCount() + 1)
 ├── Update
 │    ├── (Play && Paused && !Step) ? Engine::UpdatePaused(EditorCameraID) : Engine::Update(Normal or Step)
 │    └── SystemMonitor::Update() (0.5s 周期で OS メトリクス取得 + RenderManager 統計参照)
 ├── Draw
 │    ├── RenderManager::BeginFrameStats()
 │    ├── Engine::BeginFrame() (ApplyPendingResizes。実際にリサイズ発生時のみ GpuProfiler::InvalidateAllSlots())
 │    ├── GpuProfiler::BeginFrame(cmdList, rtIndex)
 │    ├── View Pass 1 & 2 (DebugViewSource に応じて順序決定、m_HasActiveGameCamera 更新)
 │    │    ├── RenderView(GameCamera, GAME_VIEW, mode=Shaded)
 │    │    └── RenderView(EditorCamera, SCENE_VIEW, mode=SceneDebugMode)
 │    ├── BackBuffer / ImGui Pass
 │    │    ├── RenderManager::SetCurrentTarget(BACK_BUFFER) -> DrawGeometryBegin()
 │    │    ├── ImGuiController::BeginFrame()
 │    │    ├── DrawToolbar (Play/Stop/Pause/Step/TimeScale)
 │    │    ├── WindowManager::Draw() / DrawWindows()
 │    │    ├── RenderManager::DrawEnd()
 │    │    ├── LightedColorBuffer: RENDER_TARGET -> PIXEL_SHADER_RESOURCE (ドッキング表示用)
 │    │    ├── ImGuiController::EndFrame() (ImGui_ImplDX12_RenderDrawData 実行)
 │    │    └── LightedColorBuffer: PIXEL_SHADER_RESOURCE -> RENDER_TARGET
 │    ├── Engine::EndFrame() -> RenderManager::FrameEnd()
 │    │    ├── PRESENT バリア -> GpuProfiler::EndFrame() (ResolveQueryData, slot.valid = true)
 │    │    ├── ExecuteCommandList -> Present -> WaitFence
 │    │    └── GpuProfiler::CollectResults(nextRtIndex) (valid かつ非リサイズ時のみ)
 └── [Frame End] Profiler::EndFrame() / RenderManager::EndFrameStats()
```

### Play / Pause / Step 状態遷移

```
[Editing] --(Play)--> [Playing]
[Playing] --(Pause)--> [Paused]
[Paused]  --(Resume)--> [Playing]
[Paused]  --(Step)--> 1フレーム分シミュレーション実行 --> [Paused]
[Playing / Paused] --(Stop)--> [Editing] (シーン復元・Pause解除・TimeScale=1.0)
```

---

## 5. エッジケース・エラー処理

| ケース | 想定される問題 | 対処方針 |
| --- | --- | --- |
| **GPU タイムスタンプ非対応 / 周波数 0** | `GetTimestampFrequency` が失敗または 0 を返しゼロ除算する | `GpuProfiler::Init` で失敗時は GPU プロファイリングのみ自動無効化し、Warning ログを出して続行する（クラッシュさせない）。 |
| **1フレーム内の GPU クエリ数上限超過** | クエリヒープ領域外アクセスによる D3D12 エラー / Device Lost | スコープ上限（64 スコープ = 128 クエリ）を超える追加計測は安全に無視し、初回のみ Warning ログを出す。 |
| **ウィンドウ最小化 / リサイズ直後** | バックバッファやレンダーターゲット再構築中にクエリや SRV が不整合になる | `ApplyPendingResizes` は `GpuProfiler::BeginFrame` より前に実行する。リサイズ発生時はコマンドリストの `Close()` / `Reset()` および `m_RTIndex`・`m_Frame[]` の再初期化が起きるため、ダブルバッファ両スロットのクエリ結果を無効化し、そのフレームの `CollectResults` をスキップする。`GraphicsDebugWindow` で参照する `RENDER_TARGET*` は毎フレーム `RenderManager` から最新ポインタを取得し `nullptr` チェックを行う。 |
| **GameView 選択時に GameCamera 不在** | G-Buffer が RT 状態のまま残ったり、前パスの残像を誤認する | `camera == nullptr` 時は `ClearViewTarget()` で対象ビューターゲットのみ黒クリアして G-Buffer の `PSR` 状態を維持し、`GraphicsDebugWindow` に警告バナーを表示する。 |
| **CPU 使用率の瞬間的な 100% 超え / 負値** | タイマー分解能やコア数計算誤差で範囲外値が出る | `[0.0, 100.0]` にクランプし、初回サンプル（前回値なし）は `0.0%` として扱う。 |
| **Pause 中にシーン切替 / New Scene / Stop** | Pause 状態や TimeScale が次シーンへ持ち越される | `StopPlayMode()` で Pause 解除・`TimeScale = 1.0f` へリセットする（`HandleNewScene()` / `HandleOpenScene()` は Play 中に `StopPlayMode()` を呼ぶ既存構造のため一元化される）。 |
| **Player.exe での実行** | プロファイラ未初期化やオーバーヘッドの混入 | `Profiler` / `RenderStats` / `GpuProfiler` は既定無効（Editor 起動時のみ有効化・GPU クエリ遅延生成）とし、未有効時は最小限の分岐でスキップする。 |
| **Wireframe PSO のホットリロード** | シェーダーリロード時に Wireframe 版 PSO が古いまま残る | `MakePipelineKey` の末尾に Wireframe フラグを付与することで、`ReloadPipeline` の `shaderFile + "|"` 前方一致削除により Solid / Wireframe 両エントリが確実に破棄される（リロード時は Solid のみ再登録、Wireframe は次回描画時に遅延再生成）。 |

---

## 6. 検証計画

各フェーズ完了ごとに以下を順番に実施し、結果を分けて報告する。

### 6.1 静的確認
- 新規・変更ファイルが `Engine/Core.vcxproj` / `Editor/Editor.vcxproj`（および `.filters`）に正しく登録されていること。
- DLL 境界（`ENGINE_API`）を越える型・関数のエクスポート漏れがないこと。
- GPU リソース（`ID3D12QueryHeap`、Readback バッファ、リソースバリア）の所有権・解放順序・ステート遷移（`LightedColorBuffer` の遷移はメインウィンドウへのドッキング表示時を対象とし、別 OS ウィンドウ化時は対象外）に不整合がないこと。

### 6.2 C++ ビルド確認
- `DirectX12.slnx`（または `Core.vcxproj` / `Editor.vcxproj` / `Player.vcxproj`）を `Debug|x64` および `Release|x64` で MSBuild ビルドし、エラー 0 件であること（`PlatformToolset` に合致する Visual Studio 環境を使用）。

### 6.3 実行時・画面確認（ユーザー確認含む）
- **Phase 1**:
  - `System Info` ウィンドウに FPS、FrameTime、CPU（Process / System）、RAM（Process / System）、VRAM、GPU 名、DrawCall 数、三角形数、オブジェクト数、Descriptor 使用数が表示され、オブジェクト増減やウィンドウ操作で値が変化すること。
  - `Log` ウィンドウでフレーム番号が表示され、検索フィルタ・Auto-scroll ON/OFF が期待どおり動作すること。
- **Phase 2**:
  - `Frame Profiler` ウィンドウに CPU / GPU の履歴グラフ・タイムラインバー・階層ツリーが表示され、Freeze および過去フレームクリックで詳細を確認できること。
  - RenderDoc または PIX でキャプチャした際、各パス（Shadow / GBuffer / Deferred / Forward / Bloom / PostProcess / ImGui）のイベントマーカーが階層表示されること。
- **Phase 3a**:
  - `Graphics Debug Window` で `Scene View` / `Game View` を切り替えた際、G-Buffer や Bloom Mips の映像がそれぞれのカメラ視点に切り替わること。また GameCamera を非アクティブにした際に警告バナーが表示されること（ドッキング表示時に Debug Layer 警告が出ないこと）。
- **Phase 3b**:
  - Play 中に Pause でスクリプト・オブジェクト更新および `Time.GetTime()` が止まり、その間も SceneView の EditorCamera が操作できること。Step で 1 フレーム進み（`TimeScale == 0.0f` でも 1 フレーム進行）、TimeScale 変更で動作速度が変わること。Stop で元に戻ること。
- **Phase 3c**:
  - `Scene View` のモード切替で Wireframe および各 G-Buffer オーバーレイが表示され、`Game View` は常に通常描画（Shaded）のままであること。
