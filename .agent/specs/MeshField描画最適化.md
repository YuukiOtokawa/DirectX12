# MeshField描画最適化 仕様書

## 進捗
- **現在の状態:** 実装完了・最終コードレビュー LGTM（静的確認済み、ビルド・実行時・画面確認はユーザー指示により未実行）
- **作業ワークツリー:** `C:\Users\yuuki\Documents\MyCreates\C++\DirectX12\.claude\worktrees\meshfield-optimization`（ブランチ: `feat/meshfield-optimization`）
- **完了条件:**
  - [x] 仕様の合意（Claude Code による仕様レビュー反映済み）
  - [x] Phase 1 実装完了（ワークツリー内）
  - [x] Phase 2 実装完了（ワークツリー内）
  - [ ] 検証完了（静的確認済み／C++ビルド・実行時シェーダーコンパイル・画面確認はユーザー指示により未実行）
  - [x] 最終コードレビュー完了（Claude Code による LGTM 判定：4回目でブロッカーなし LGTM）

---

## 1. 目的とスコープ

### 背景・解決したい課題
50 万頂点クラスの `MeshField`（約 100 万三角形 / 300 万インデックス）を描画した際、`WaitFence` で約 40ms の GPU 完了待ちが発生し、フレームレートが大きく低下している。ワークツリー `HEAD` の静的調査により、以下のボトルネックが複合していることを確認した。

1. **1 フレームに最大 8 パス（計 2,400 万インデックス）描画している**
   - `EditorApp::Draw` が `GameView` と `SceneView` の両方を常時描画し、各 `Engine::RenderView` 内でシャドウ 3 カスケード（`Light::CASCADE_COUNT = 3`）＋ G-Buffer 1 回の計 4 パスが走るため、合計 8 パス分フルメッシュを投げている。
2. **頂点・インデックスバッファが `D3D12_HEAP_TYPE_UPLOAD` に置かれている**
   - `RenderManager::CreateVertexBuffer` / `CreateIndexBuffer` がシステム RAM 上の UPLOAD ヒープで生成されており、50 万頂点（約 24 MB）＋ 300 万インデックス（約 12 MB）＝約 36 MB を GPU が毎フレーム最大 8 パス分 PCIe 越しにフェッチしている。
3. **`Field.hlsl` で静的地形の FBM ノイズを毎フレーム全頂点・全ピクセルで計算している**
   - 現行 `HEAD` の `Engine/Shader/Field.hlsl` では、`vtx` / `vtxShadow` で `GetHeight(input.Position.xz, 5)`（5 オクターブ）、`pix` で法線算出のため `GetHeight(input.WorldPosition.xz ± dist, 10)` を 4 回（計 40 オクターブ）毎フレーム計算している。
   - なお、現行では `vtx` がローカル座標、`pix` がワールド座標を参照する不整合も潜在している。
4. **均一グリッド 1 枚描きのためカリングも LOD も効かない**
   - 視錐台外の頂点も全処理され、遠景ではサブピクセルトライアングルが大量発生してラスタライズ効率が落ちる。

### やること（スコープ内）
実装リスクと効果検証を切り分けるため、**2 段階のフェーズ** で進める。

- **Phase 1: 基盤・シェーダー・エディタビュー最適化**
  1. 静的メッシュ用 VB / IB の `D3D12_HEAP_TYPE_DEFAULT`（VRAM）化（動的書き込みが必要な `SpriteRenderer` 等は UPLOAD を維持）。
  2. `Field.hlsl` 用の静的ハイトマップ・法線マップ事前ベイク（GPU の RTV オフスクリーンパスで生成し、描画時は専用ルートパラメータ経由でサンプリング）。`MeshField` 自体は動的シェーダーとも併用可能な構造を維持する。
  3. エディタの非表示・タブ裏ビュー（`GameView` / `SceneView`）の描画スキップ。
- **Phase 2: `MeshField` のチャンク分割 ＋ フラスタムカリング ＋ 距離 LOD**
  1. `MeshField` のグリッドをチャンク単位に分割し、各チャンクの AABB を保持（CPU 側の巨大な重複コピーも排除）。
  2. 現在描画中のビュー行列（`RenderManager` 保持）から視錐台 6 平面を抽出し、メインパス・シャドウパスともにフラスタムカリングを実施。
  3. ワールド距離に応じた 4 段階の LOD インデックスバッファ（LOD 0〜3）を切り替え、隣接 LOD 制限伝播（`|ΔLOD| <= 1`）＋ 4 辺エッジステッチングでスカートなしにクラックを防止。
  4. シャドウパスでも地形のセルフシャドウを維持しつつ、カスケード段に応じた低 LOD 選択＋エッジステッチング＋ライト視錐台カリングでシャドウ描画負荷を大幅削減。
  5. 地形生成パラメータ（`Seed` / `Noise Scale` / `Height Scale` / `Octaves` / `Invert Height`）によるランダム生成・GPU 再ベイクおよびシーン保存に対応。

### やらないこと（スコープ外）
- ハードウェアテッセレーション（Hull / Domain Shader）や Mesh Shader の導入
- 地形のリアルタイム編集（スカルプト・ペイント）やストリーミング（無限ワールド）
- 外部ハイトマップ画像のインポート UI の新規追加
- `Water.hlsl` / `MeshWater` など他コンポーネント・シェーダー自体のアルゴリズム変更

---

## 2. 設計・詳細仕様

### Phase 1: 基盤・シェーダー・ビュー描画最適化

#### 1-1. 静的 VB / IB の `D3D12_HEAP_TYPE_DEFAULT`（VRAM）化
- **API 設計 (`RenderManager`):**
  - 既存の `CreateVertexBuffer(Stride, Size)` / `CreateIndexBuffer(Size)`（UPLOAD ヒープ）は `SpriteRenderer` やフルスクリーンクワッド用に維持する。
  - 静的メッシュ用に以下を追加：
    - `std::unique_ptr<VERTEX_BUFFER> CreateStaticVertexBuffer(unsigned int Stride, unsigned int Count, const void* Data)`
    - `std::unique_ptr<INDEX_BUFFER> CreateStaticIndexBuffer(unsigned int Count, const unsigned int* Data)`
- **コマンドリスト記録状態の管理（安全保証）:**
  - `RenderManager` に `bool m_IsCommandListOpen = false;` を追加し、`m_GraphicsCommandList->Reset(...)` 成功時に `true`、`Close()` 時に `false` を設定する。
  - 静的バッファ生成時：
    - `m_IsCommandListOpen == true` の場合：その場で `CopyBufferRegion` とリソースバリア（`COPY_DEST` → `VERTEX_AND_CONSTANT_BUFFER` / `INDEX_BUFFER`）を `m_GraphicsCommandList` へ記録し、ステージングバッファ（`D3D12_HEAP_TYPE_UPLOAD`）を `DeferRelease(...)` へ登録する。
    - `m_IsCommandListOpen == false` の場合（フレーム外・ロード中など）：保留アップロード構造体 `{ dstResource, stagingResource, size, afterState }` を `m_PendingBufferUploads` キューへ積み、次の `Reset` 直後（`BeginFrame` または `DrawGeometryBegin` の先頭）に一括で `CopyBufferRegion` + バリアを記録し、ステージングバッファを `DeferRelease` へ移す。これにより、閉じたコマンドリストへの誤記録を完全に防ぐ。
- **呼び出し側 (`MeshFilter::SetVertexData`):**
  - `CreateVertexBuffer` + `WriteBuffer` を `CreateStaticVertexBuffer` / `CreateStaticIndexBuffer` へ置き換える。

#### 1-2. `Field.hlsl` のハイトマップ・法線マップ事前ベイク
- **ベイク座標系とドメイン（ローカル空間基準に統一）:**
  - ハイトマップのドメインは **`MeshField` のローカル XZ 座標 `[0, NumVertexX - 1] × [0, NumVertexY - 1]`**、UV は `TexCoord`（`0..1`）に統一する。
  - ベイク時に参照するノイズ関数は `Noise.hlsl` の `fbm2`（`FieldBakeConstantBuffer` 経由で `NoiseOffset` / `NoiseScale` / `HeightScale` / `Octaves` を渡す）とする。既定値は `seed = 0`（`NoiseOffset = (0, 0)`）、`noiseScale = 0.001`、`heightScale = 1000.0`、`octaves = 10`、`invertHeight = true`（`HeightScale = -1000.0` で山・島形状）とし、`seed != 0` では splitmix64 により `[-500, +500]` のオフセットへ写像して別パターンの地形を生成する。
  - 法線はローカル空間でハイトマップの隣接テクセル差分から算出してベイクし、`Field.hlsl` の `pix` でサンプリング後に `World` 行列でワールド空間へ変換・正規化する（`NormalWeight` は水平成分に適用）。
  - `MeshField::CreateMesh` / `SetTerrainParams` / `RegenerateTerrain` が呼ばれた際、`(NumVertexX, NumVertexY, FieldBakeParams)` をキーにした LRU キャッシュ（最大 8 エントリ、FNV-1a ハッシュ＋全フィールド完全一致検証、超過時は旧エントリを `DeferRelease` して破棄）へベイク要求を登録する。同一キーはキャッシュを再利用し、`forceRebake = true` 時は既存エントリを強制再ベイクする。
  - 描画時は `MeshRenderer` から `BindBakedFieldTextures(NumVertexX, NumVertexY, bakeParams)` で個別サイズ・パラメータに対応する `t9`/`t10` をバインドする。初回要求フレームのみ未ベイクのダミー（高さ 0・上向き法線・保守 AABB）で描画され、次フレームの `DrawGeometryBegin` 先頭でベイク完了する（許容仕様）。
  - GPU ベイク実行中（`ExecutePendingFieldBakes`）は `GpuProfiler` 上で `"FieldBake"` スコープとして分離し、`RenderStats` の記録を一時抑止してフレーム描画統計（ドローコール数・頂点数）へベイク用フルスクリーンパスが混入しないようにする。
- **ベイク方式とテクスチャフォーマット（固定）:**
  - 方式：既存の RTV 描画基盤を利用し、専用シェーダー `Engine/Shader/FieldBake.hlsl`（フルスクリーンクワッド描画）で **2 パス（Pass 1: ハイトマップ生成 → Pass 2: ハイトマップから法線マップ生成）** を GPU 上で 1 回だけ実行する。
    - PSO は `RenderManager` 内に専用のベイク用 PSO（深度無効、ブレンド無効、対応 RTV フォーマット）として作成・保持する。
  - **ハイトマップ:** `DXGI_FORMAT_R32_FLOAT`、解像度 `1024 × 1024`（`R16_FLOAT` は ±500 付近で量子化段差が出るため `R32_FLOAT` に固定）。ベイク後に `D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE` へ遷移。
  - **法線マップ:** `DXGI_FORMAT_R8G8B8A8_UNORM`、解像度 `1024 × 1024`（ローカル法線を `N * 0.5 + 0.5` で格納）。ベイク後に `D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE` へ遷移。
- **専用ルートパラメータの追加（`space1` との衝突回避）:**
  - `MATERIAL_TEX_ROOT_PARAM`（`space1`）はユーザーのマテリアルアセット専用として変更しない。
  - 既存の `TEXTURE_TYPE::NOISE_3D`（`t8`, index 14）の先例に従い、`RenderManager.h` / `RenderManager.cpp` のルートシグネチャ末尾に 2 スロットを追加する：
    - `TEXTURE_TYPE::FIELD_HEIGHT = 15`（`t9`, `D3D12_SHADER_VISIBILITY_ALL`）
    - `TEXTURE_TYPE::FIELD_NORMAL = 16`（`t10`, `D3D12_SHADER_VISIBILITY_PIXEL`）
  - これに伴い、`RenderManager.cpp` の `rootParameters[17]` / `range[17]` および `static_assert` を更新する。未ベイク時は既存の白/黒ダミーテクスチャをバインドする。
- **`Field.hlsl` の変更:**
  - `Texture2D TextureFieldHeight : register(t9);` / `Texture2D TextureFieldNormal : register(t10);` を参照する。
  - `vtx` / `vtxShadow`: `input.Position.y += TextureFieldHeight.SampleLevel(Sampler, input.TexCoord, 0).r;` とする（**加算 `+=` にすることで Phase 2 のスカート下げ量と両立**。通常頂点は `Position.y == 0.0f` のためそのまま高さが適用される）。
  - `pix`: `GetHeight` の 4 回呼び出しを廃止し、`TextureFieldNormal.Sample(Sampler, input.TexCoord).rgb * 2.0 - 1.0` からローカル法線を復元し、`NormalWeight` 適用後に `World` で変換して G-Buffer へ出力する。

#### 1-3. エディタの非表示・タブ裏ビュー描画スキップ
- **可視状態の追跡 (`ImGuiWindowController`):**
  - `bool m_WasVisibleLastFrame = true;` を追加。
  - `ImGuiWindowController::DrawSystem()` で `m_WasVisibleLastFrame = ImGui::Begin(windowLabel.c_str(), &m_IsActive);` とし、`Begin` の戻り値を記録する。
  - `bool IsVisible() const { return m_IsActive && m_WasVisibleLastFrame; }` を提供する。これにより、ウィンドウが閉じられて `DrawSystem()` が呼ばれない場合（`m_IsActive == false`）も確実に `false` を返す。
- **描画スキップ (`EditorApp::Draw`):**
  - `GraphicsDebugWindowController` が `IsVisible()` である場合のみ、`m_DebugViewSource` に指定されたビューを強制描画対象とする。
  - それ以外の通常時は：
    - `GameViewWindowController::IsVisible()` が `true` のときのみ `renderGameView()` を実行。
    - `SceneViewWindowController::IsVisible()` が `true` のときのみ `renderSceneView()` を実行。
  - タブ切替直後の 1 フレームのみ前フレームのテクスチャ内容が表示され、次フレームで最新内容へ更新される（許容仕様）。

---

### Phase 2: `MeshField` のチャンク分割・フラスタムカリング・距離 LOD

#### 2-1. データ構造・共有 VB / LOD IB 設計
- **チャンク分割 (`MeshField`):**
  - グリッド全体（`m_NumVertexX × m_NumVertexY`）を `kChunkQuads = 32`（33×33 頂点/チャンク）単位に分割し、`std::vector<TerrainChunk>` で保持する。
  - **CPU コピー削減:** `MeshField` では従来の 300 万インデックス配列を `VertexData` へコピー保持しない（`MeshField` 自身がチャンク VB/IB を直接管理し、`m_VertexData` は `"builtin:MeshField"`・`TriangleList`・空配列という最小限のメタ情報のみ保持する。なお `InspectorRegistry` は `GetTypeName()` 完全一致でディスパッチするため、`MeshField` に `MeshFilterDrawer` は適用されない）。
- **共有静的 VB の頂点配置（本体のみ・スカート廃止）:**
  - チャンクは 2D 格子順（`index = cy * m_ChunkCountX + cx`）で格納し、4 近傍参照を O(1) とする。
  - 標準チャンク（32×32 マス）1 つあたり `33 × 33 = 1089` 頂点（`y = 0`）を連続配置し、全チャンク分を **1 つの共有静的 VB** にまとめる（下から見上げた際に垂れ下がり壁が見えるスカート頂点は廃止）。
- **共有静的 LOD＋エッジステッチング IB:**
  - 標準チャンク用に LOD 0〜2（step = 1, 2, 4）× 4 辺ステッチマスク 16 通り（`kStitchSouth` / `kStitchNorth` / `kStitchWest` / `kStitchEast`）＋ LOD 3（step = 8、ステッチ不要 1 通り）の **計 49 本の共有静的 IB** を生成する（頂点インデックスはチャンク内相対 `0..1088`）。
  - ステッチ対象辺を持つブロックは `2*step × 2*step` の中央頂点からのファン分割（全三角形 `+Y` 上向き CW 巻き）により、粗い隣接チャンク（`LOD + 1`）と T-junction なしで完全接続する。
  - メインパス・シャドウパス・非 `Field.hlsl` シェーダーのいずれでも同一のエッジステッチング IB を使用でき、垂れ下がり壁や不自然な縦影が発生しない。
- **端数チャンク:**
  - `(NumVertexX - 1)` や `(NumVertexY - 1)` が `kChunkQuads` で割り切れない外周チャンクは常に LOD 0 で描画し、通常版（`plain`）に加えて標準チャンクと接する辺（右辺端数の West 辺・上辺端数の South 辺）を LOD 1（step = 2）へ接続するステッチ版静的 IB（`stitchedWest` / `stitchedSouth`）を持つ。
- **チャンク AABB の Y 範囲:**
  - ハイトマップベイク直後に 1 回だけ、32×32 縮小 min/max をリードバック（数 KB 程度）して各チャンクの正確なローカル `boundsMin.y` / `boundsMax.y`（±1.0f パディング）を設定する。未ベイク時や非 `Field.hlsl` シェーダー使用時は `max(1000.0, |heightScale| * 1.5)` を保守マージンとして使用する。

#### 2-2. 視錐台カリングと距離 LOD 選択
- **描画中行列の保持 (`RenderManager`):**
  - `RenderManager` に以下を追加し、`MeshRenderer` から現在描画中のパス情報を直接取得できるようにする：
    - `m_CurrentViewMatrix` / `m_CurrentProjectionMatrix`（`SetConstant(CONSTANT_TYPE::CAMERA, ...)` 時に保存、`GetCurrentViewProjection()` を提供）
    - `m_CurrentShadowCascade`（`BeginShadowCascade(cascadeIndex)` で保存、`GetCurrentShadowCascade()` を提供）
    - `m_CurrentLightViewMatrix` / `m_CurrentLightProjectionMatrix`（`SetConstant(CONSTANT_TYPE::ENV, ...)` 時に保存、`GetCurrentLightViewProjection()` を提供）
- **視錐台抽出 (`Engine/Source/Utility/Frustum.h`):**
  - `View * Projection`（シャドウパス時は `LightView * LightProjection`）から Gribb-Hartmann 法で 6 平面を抽出し正規化。
  - チャンクのローカル AABB を `World` 行列でワールド AABB に変換し、6 平面でカリング判定を行う。
- **距離ベース LOD 選択（ワールド空間距離）:**
  - 現在のカメラワールド位置からチャンクのワールド AABB 最近点までの **ワールド空間距離** `d` で LOD を選択（既定閾値: `d < 100` → LOD 0、`d < 250` → LOD 1、`d < 600` → LOD 2、それ以外 → LOD 3。インスペクタから距離倍率またはデバッグ用 LOD 強制固定を指定可能）。
- **シャドウパスでの LOD バイアス:**
  - `renderManager->IsShadowPass() == true` のとき、`GetCurrentShadowCascade()` に応じて最低 LOD を引き上げる：
    - Cascade 0 → LOD 1 以上
    - Cascade 1 → LOD 2 以上
    - Cascade 2 → LOD 3

#### 2-3. 描画パイプラインとの統合 (`MeshRenderer::DrawMesh`)
- `MeshFilter` が `MeshField` かつチャンク構築済みの場合：
  1. 全チャンク（視錐台外も含む）の初期 LOD を算出し、4 近傍反復（最大 `kLodCount` 回）で粗いチャンクを `隣接 LOD + 1` 以下へ引き下げる **LOD 制限伝播** を実行する（端数チャンクは常に LOD 0 のため隣接標準チャンクも LOD 1 以下へ収まり、すべての境界で `|ΔLOD| <= 1` を保証）。
  2. 可視チャンクごとに 4 隣接チャンク（South / North / West / East）が自身より粗い辺へビットを立てた `stitchMask` を算出し、`GetChunkIndexBuffer(chunk, lod, stitchMask, ...)` で対応する共有または端数 IB を選択する。
  3. 定数バッファ（`OBJECT` / `SUBSET`）、PSO、テクスチャ（`t9`/`t10` 含む）、および共有静的 VB を **1 回だけバインド**。
  4. 可視チャンクを `(indexBuffer, baseVertexLocation)` 順にソートして、`IASetIndexBuffer` の切替回数を最小化しながら `DrawIndexedInstanced(indexCount, 1, 0, chunk.baseVertexLocation, 0)` を発行し、統計を記録する。

#### 2-4. シリアライズ・インスペクタ
- `SceneSerializer.cpp` の `numVertexX` / `numVertexY` 保存・読込を維持し、`lodDistanceScale` および地形生成パラメータ（`terrainSeed` / `terrainNoiseScale` / `terrainHeightScale` / `terrainOctaves` / `terrainInvertHeight`）をオプショナル項目として保存・復元する（既存シーン YAML との互換性を維持）。
- `MeshFieldDrawer.cpp` に、`Vertices`（`IsItemDeactivatedAfterEdit()` による確定時リビルド）、`Chunks (Drawn / Total)`、`Frustum Culling`、`Height Bounds`、`LOD Distance Scale`、`Force LOD`、および **`Terrain Generation`（`Seed` / `Noise Scale` / `Height Scale` / `Octaves` / `Invert Height (Mountain)` / `Randomize Seed` / `Regenerate`）** を提供する。

#### 2-5. エッジケース・異常系
- `NumVertexX < 2 || NumVertexY < 2`: 現行通り早期リターン。
- 小規模グリッド（初期値 `10 × 10` 等）: 端数チャンク 1 個・LOD 0 として正常動作。
- `CreateMesh` の連続呼び出し: 旧 VB / IB / ベイクテクスチャはすべて `DeferRelease` で遅延解放。

---

## 3. 変更対象ファイルと実装ステップ

### Phase 1
1. `Engine/Source/Render/RenderManager.h` / `RenderManager.cpp`:
   - `m_IsCommandListOpen` 管理、`CreateStaticVertexBuffer` / `CreateStaticIndexBuffer` および保留アップロード消化処理の追加（`LoadTexture` / `ApplyPendingResizes` の `m_HasRecordedUploads` 保護を含む）。
   - ルートシグネチャへ `TEXTURE_TYPE::FIELD_HEIGHT`（`t9`, index 15, `ALL`）と `TEXTURE_TYPE::FIELD_NORMAL`（`t10`, index 16, `PIXEL`）を追加（`rootParameters[17]` / `range[17]` / `static_assert` 更新）。未ベイク時ダミーの VS サンプリング安全化のため `CreateSolidTexture` の遷移先を `ALL_SHADER_RESOURCE` へ変更。
   - `FieldBake.hlsl` 用 PSO（`PostProcess` パスの `BlendEnable = FALSE` 化により `R32_FLOAT` / `R32G32_FLOAT` へ安全対応、既存 PostProcess の `ONE/ZERO` 上書きと結果同一）と、サイズキー LRU キャッシュ方式の GPU ベイク処理（`R32_FLOAT` 1024²・`R8G8B8A8_UNORM` 1024²・縮小 min/max `R32G32_FLOAT` 128²→32² リードバック、`FieldBake` GPU スコープ分離・`RenderStats` 抑止）を追加。
   - 現在描画中の View/Projection・LightView/LightProjection・`m_CurrentShadowCascade` の保持と getter 追加（Phase 2 準備）。
2. `Engine/Source/Component/Polygon/MeshFilter.cpp`:
   - `SetVertexData` を `CreateStaticVertexBuffer` / `CreateStaticIndexBuffer` 使用へ変更。
3. `Engine/Shader/FieldBake.hlsl`（新規） / `Engine/Shader/Field.hlsl`:
   - ベイク用シェーダー追加、`Field.hlsl` の `vtx` / `vtxShadow` を `t9` 加算サンプリング、`pix` を `t10` サンプリング＋ワールド変換へ変更。
4. `Editor/GUIController/ImGuiWindowController.h` / `.cpp`:
   - `m_WasVisibleLastFrame` と `IsVisible()`（`m_IsActive && m_WasVisibleLastFrame`）の追加。
5. `Editor/EditorApp.cpp`:
   - `GameView` / `SceneView` の可視状態（および `GraphicsDebugWindowController` の表示状態）に応じた `RenderView` スキップの追加。

### Phase 2
6. `Engine/Source/Utility/Frustum.h`（新規）:
   - View-Projection 行列からの 6 平面抽出と AABB フラスタム交差判定。
7. `Engine/Source/Component/Polygon/MeshField.h` / `.cpp`:
   - チャンク分割、共有静的 VB（本体＋スカート）、LOD 0〜3 共有静的 IB（本体＋スカート分離配置）、端数チャンク IB、チャンク AABB 計算、可視チャンク・LOD 選択ロジックの実装。
8. `Engine/Source/Component/Polygon/MeshRenderer.cpp`:
   - `MeshField` のチャンク描画パス対応（メインパス＝スカート込み、シャドウパス＝本体のみ＋カスケード別 LOD バイアス＋ライト視錐台カリング）。
9. `Editor/Inspector/MeshFieldDrawer.cpp` / `Engine/Source/Scene/SceneSerializer.cpp`:
   - 描画チャンク数表示・LOD 強制固定 UI・オプショナルシリアライズの追加。

---

## 4. 検証計画・確認記録

- **ベースライン計測（実装着手前）:**
  - 50 万頂点（例: `708 × 708`）の `MeshField` を配置した状態で、`GpuProfiler` の `ShadowPass` / `GBufferPass` 時間、`WaitFence` 時間、`RenderStats` のドローコール数・頂点数を記録する。
- **静的確認:**
  - 静的 VB/IB の状態遷移（`COPY_DEST` → `VERTEX_AND_CONSTANT_BUFFER` / `INDEX_BUFFER`）と `DeferRelease` 整合性。
  - `rootParameters[17]` と `static_assert`、`TEXTURE_TYPE` 列挙値の一致、D3D12 デバッグレイヤー警告ゼロの確認。
  - `.clang-format` 準拠。
- **ビルド確認:**
  - `DirectX12.slnx`（`PlatformToolset` を事前確認のうえ対応する Visual Studio 環境を初期化）で Debug / Release ビルドが通ること。
- **実行・画面確認:**
  - **Phase 1 確認:**
    - `GameView` または `SceneView` をタブ裏・閉じた状態にしたとき、`RenderStats` の総パス数・描画頂点数が半減すること（8 パス → 4 パス）。
    - `GraphicsDebugWindow` 表示中は選択中ビューが正しく更新されること。
    - `Field.hlsl` / `FieldBake.hlsl` の実行時コンパイルが通り、地形の高さ・法線・影が破綻なく表示されること。
    - ベースラインと比較して `WaitFence` および `GBufferPass` / `ShadowPass` の GPU 時間が改善すること。
  - **Phase 2 確認:**
    - `MeshFieldDrawer` の描画チャンク数表示で、カメラ回転・移動に応じてフラスタムカリングが機能していること。
    - デバッグ用 LOD 強制固定および通常 Auto モードでカメラを前後させ、隣接チャンク間の LOD 境界にクラックが出ないこと。
    - シャドウパスでスカート由来の不自然な影が出ず、地形のセルフシャドウが正常に落ちること。
    - `RenderStats` 上の総描画インデックス数が 2,400 万から大幅に削減されていること。
    - 通常メッシュ（OBJ/FBX・Plane）および `SpriteRenderer`・`MeshWater` にデグレードがないこと。

### 確認記録（2026-12-08 時点）
1. **静的確認（完了）:**
   - 変更範囲確認: ワークツリー `.claude/worktrees/meshfield-optimization`（ブランチ `feat/meshfield-optimization`）配下の対象ファイル 14 件更新＋新規 3 件（`.agent/specs/MeshField描画最適化.md`, `Engine/Shader/FieldBake.hlsl`, `Engine/Source/Utility/Frustum.h`）のみ。メイン作業ツリーへの影響なし。
   - 仕様・型・API 整合: Phase 1 / Phase 2 の全要件（B1〜B7, R1〜R6）、`RenderManager` 公開 API シグネチャ、`rootParameters[17]` / `static_assert`、`TEXTURE_TYPE::FIELD_HEIGHT` (`t9`, `ALL`) / `FIELD_NORMAL` (`t10`, `PIXEL`)、D3D12 リソース状態遷移と `DeferRelease`、チャンク頂点・スカート CW 外向き法線、Gribb-Hartmann 視錐台抽出（DirectX NDC Z `[0,1]`・行ベクトル規約）、`Engine/Core.vcxproj` / `.filters` 登録を精査済み。
   - Claude Code 最終コードレビュー（`claude.cmd -p "/review-code .agent/specs/MeshField描画最適化.md" --model sonnet`）を計 4 回実施し、指摘事項（複数 `MeshField` 共存時の LRU キャッシュ化、`m_VertexData` 最小メタ情報保持、`FieldBake` GPU スコープ分離と `RenderStats` 抑止、2D `SpriteRenderer` カメラの 3D 状態上書き防止、PSO 欠落時のログスパム防止、非 `Field.hlsl` シェーダー時のスカート除外）をすべて修正のうえ **LGTM（ブロッカーなし）** を確認。
2. **C++ ビルド確認（未実行 — ユーザー指示により省略）:**
   - MSBuild による Debug / Release ビルドは未実施。
3. **実行時シェーダーコンパイル・動作確認（未実行 — ユーザー指示により省略）:**
   - `fxc.exe` / 実行時 `D3DCompile` による `Field.hlsl`・`FieldBake.hlsl` コンパイル、D3D12 デバッグレイヤー警告確認、ベースライン計測および最適化後 GPU 時間計測は未実施。
4. **画面確認（未実行 — ユーザー確認手順）:**
   - ワークツリー `C:\Users\yuuki\Documents\MyCreates\C++\DirectX12\.claude\worktrees\meshfield-optimization` の `DirectX12.slnx` を Visual Studio で開き、Debug / Release（x64）をビルドして起動する。
   - 起動時の D3D12 デバッグレイヤー出力とログウィンドウで、`FieldBake.hlsl` / `Field.hlsl` のコンパイルエラーおよびリソースバリア警告がゼロであることを確認する。
   - `708 × 708`（約 50 万頂点）の `MeshField`（`Field.hlsl` 割当）を配置し、以下を確認する：
     - `GameView` / `SceneView` のタブ裏・非表示切替で `RenderStats` のパス数・頂点数が削減されること、`GraphicsDebugWindow` 表示中は選択ソースが更新されること。
     - `MeshFieldDrawer` の `Chunks (Drawn / Total)` がカメラ回転・移動に応じて増減すること。
     - `Force LOD`（Auto / LOD 0〜3）およびカメラ前後移動で地形クラックやシャドウの不自然な縦影が出ないこと。
     - 通常メッシュ（OBJ/FBX・Plane）・`SpriteRenderer`・`MeshWater`・非 `Field.hlsl` を割り当てた `MeshField` にデグレードがないこと。
     - `GpuProfiler`（`ShadowPass` / `GBufferPass` / `FieldBake`）および `WaitFence` 時間・`RenderStats` 削減量を確認し、問題なければ本仕様書の「検証完了」にチェックを入れる。

---

## 5. 変更履歴・レビュー記録
- 2026-12-07: 初版作成（提案・ドラフト）
- 2026-12-07: Claude Code 仕様レビュー（1回目）の指摘（B1〜B7、R1〜R6、Q1〜Q7）をすべて反映。
  - B1: 現行ワークツリー `HEAD` の `Field.hlsl`（頂点 5 / 法線 10、符号不整合なし）に前提を修正。
  - B2: ベイク座標系をローカル XZ `[0, N-1]` 基準に統一し、`CreateMesh` 契機の再ベイクと法線ワールド変換を明記。
  - B3: `space1` 流用を取りやめ、`NOISE_3D` に倣った専用ルートパラメータ（`t9`: `FIELD_HEIGHT`, `t10`: `FIELD_NORMAL`、`rootParameters[17]`）へ変更。
  - B4: `m_IsCommandListOpen` による記録状態管理と、未オープン時の保留アップロードキュー消化設計を確定。
  - B5: `IsVisible()` を `m_IsActive && m_WasVisibleLastFrame` で定義し、`GraphicsDebugWindowController` との整合仕様を明記（存在しない PlayMode フルスクリーン記述も削除）。
  - B6: 共有 VB のグリッド＋スカート配置、`Field.hlsl` の `Position.y += height` 化、IB の本体／スカート分離配置（シャドウパスでは本体のみ描画）を確定。
  - B7 / R1: `RenderManager` への現在 View/Projection・LightView/LightProjection・`m_CurrentShadowCascade` 保持と getter 追加を確定。
  - R2〜R6: CPU コピー削減、ベイク形式（RTV 2パス、`R32_FLOAT` / `R8G8B8A8_UNORM`）固定、ベースライン計測・LOD 強制固定デバッグ UI を検証計画へ追加。
- 2026-12-08: Claude Code 最終コードレビュー（1回目）の指摘をすべて反映。
  - 要修正 #1: `RenderManager` のベイクキャッシュを `(NumVertexX, NumVertexY)` キーの LRU キャッシュ（最大 4 エントリ）へ拡張し、`BindBakedFieldTextures` / サイズ指定 `TryGetBakedFieldHeightRange` を追加して複数 `MeshField` 共存時の上書き再ベイクを解消。
  - 要確認 #2: `MeshField::CreateMesh` で空配列の最小限 `VertexData("builtin:MeshField")` を保持するよう修正し、仕様 §2-1 と整合。
  - 要確認 #3: `ExecutePendingFieldBakes` 実行中は `GpuProfiler` の `"FieldBake"` スコープへ分離し、`RenderStats` 記録を一時抑止。
  - 要確認 #4・軽微: 初回フレーム 1 フレーム分のダミー描画を許容仕様として明記し、`MeshFieldDrawer.cpp`（`EnterReturnsTrue` / `static int` 修正 / 未使用 include 削除）および `RenderManager.cpp`（`PostProcess` `BlendEnable=FALSE` / `CreateSolidTexture` `ALL_SHADER_RESOURCE` / `m_HasRecordedUploads` 保護）の変更理由を仕様書へ追記。
- 2026-12-08: Claude Code 最終コードレビュー（2回目）の指摘をすべて反映。
  - 要修正 #1: `RenderManager::SetConstant(CONSTANT_TYPE::CAMERA)` に `cam->Position.w != 0.0f` ガードを追加し、`SpriteRenderer::Draw()` 等の 2D 正射影カメラによる 3D カメラ行列・位置の上書きを防止。
  - 要修正 #2: `m_FieldBakePsoMissing` フラグを追加し、ベイク用 PSO 欠落時のエラーログ出力を 1 回のみとして無限再要求を防止。
  - 軽微: `kMaxFieldBakeCacheEntries` を `4` → `8` へ引き上げ、上限超過時の LRU 入れ替わり制約を仕様書 §1-2 へ明記。
- 2026-12-08: Claude Code 最終コードレビュー（3回目）の指摘を反映。
  - 要確認 #1: `MeshRenderer::DrawMesh` で非 `Field.hlsl` シェーダー使用時も `surfaceIndexCount`（本体のみ・スカート除外）で描画するよう修正し、デフォルト `Geometry.hlsl` 等での縦壁露出を防止（仕様書 §2-1 へ追記）。
  - 仕様書記載ずれ #2: §2-2 のライト行列保存トリガーを `CONSTANT_TYPE::LIGHT` → `CONSTANT_TYPE::ENV` へ訂正。
- 2026-12-08: Claude Code 最終コードレビュー（4回目）で **LGTM（ブロッカーなし）** を取得。仕様書の進捗および §4 確認記録を更新（C++ ビルド・実行時シェーダーコンパイル・画面確認はユーザー指示により未実行）。
- 2026-12-08: 実機動作確認フィードバックを反映。
  - `Editor/Inspector/MeshFieldDrawer.cpp`: `ImGui::InputInt2` の `ImGuiInputTextFlags_EnterReturnsTrue` 指定による Debug アサート（`InputScalarN` 制約）を修正し、`IsItemDeactivatedAfterEdit()` による確定時リビルドへ変更。あわせて `Frustum Culling` トグルと `Height Bounds` 表示を追加。
  - `Engine/Shader/FieldBake.hlsl`: 中央が凹む谷（湖）ではなく山（島）形状とするため `pixHeight` を `-GetHeight(localXZ, 10)` へ変更（法線・AABB・`Field.hlsl` 描画すべてが自動で山形状に一致）。
  - `Engine/Source/Component/Polygon/MeshRenderer.cpp`: `IsFieldShaderPath` を末尾文字列一致からエンジン付属 `Engine/Shader/Field.hlsl` との絶対パス厳密比較に変更し、別ツリー・プロジェクト独自 `Field.hlsl` 参照時は安全側（保守マージン）へフォールバックするよう修正。
- 2026-12-08: スカート廃止→エッジステッチング化、および地形再生成機能を実装。
  - `Engine/Source/Component/Polygon/MeshField.h` / `.cpp`: スカート頂点・インデックスを全面廃止し、標準チャンク用 49 本共有 IB（LOD 0..2 × 16 ステッチマスク＋LOD 3 × 1）＋端数チャンク用 West/South ステッチ IB によるエッジステッチングへ移行。併せて `FieldTerrainParams`・`SetTerrainParams`・`RandomizeTerrainSeed`・`RegenerateTerrain` を追加。
  - `Engine/Source/Component/Polygon/MeshRenderer.cpp`: 全チャンク LOD に対する 4 近傍 LOD 制限伝播（`|ΔLOD| <= 1`）と 4 辺 `stitchMask` 選択を実装し、メイン・シャドウ両パスでエッジステッチング IB を使用。
  - `Engine/Shader/FieldBake.hlsl` / `Engine/Source/Render/RenderManager.h` / `.cpp`: `FieldBakeConstantBuffer` を 48 バイトへ拡張（`NoiseOffset` / `NoiseScale` / `HeightScale` / `Octaves`）し、LRU キャッシュキーへ `FieldBakeParams` を組み込んで `forceRebake` 対応の即時 GPU 再ベイクを実装。
  - `Editor/Inspector/MeshFieldDrawer.cpp` / `Engine/Source/Scene/SceneSerializer.cpp`: `Terrain Generation` UI（`Seed` / `Noise Scale` / `Height Scale` / `Octaves` / `Invert Height` / `Randomize Seed` / `Regenerate`）とシーン YAML オプショナル保存・読込を追加。
