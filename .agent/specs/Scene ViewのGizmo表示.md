# Scene View の Gizmo 表示（ImGuizmo 導入）

- 状態: 実装確認済み
- 更新日: 2026-12-06
- 動作検証: 実施済み（C++ ビルド `AsteroidEditor Debug|x64` 0エラー・0警告、`AsteroidEditor Release|x64` 0エラー、`Player Debug|x64` の C++ コンパイル・リンク成功。ユーザーによる実機操作確認完了：2026-12-06）
- 対象ライブラリ: [CedricGuillemet/ImGuizmo](https://github.com/CedricGuillemet/ImGuizmo.git)（MIT License、取得コミット `5b473bc30438dc128520b90b688745bca85c4a91` / ヘッダ表記 `v1.92.5 WIP`）

## 進捗

段階ごとの状態と作業項目。方針の決定・実装・検証・ユーザー確認のたびに更新する。

| 段階 | 内容 | 状態 |
| --- | --- | --- |
| 1 | ImGuizmo の取得・ビルド統合（`ThirdParty/ImGuizmo/` 配置、Dear ImGui `1.92.8 WIP` 互換確認、Debug/Release ビルド） | 実装済み（ビルド確認済み） |
| 2 | Scene View への Transform Gizmo 実装（`BeginFrame`、`SetRect`、行列連携、分解・書き戻し、Translate/Rotate/Scale、Local/World、Snap、競合防止） | 実装済み（ビルド確認済み） |
| 3 | 操作 UI・ショートカット整備（Scene View 上部固定ツールバー、`W`/`E`/`R`/`X` 等） | 実装済み（ビルド確認済み） |
| 4 | 実機動作確認（軸方向・左手系整合性・複数軸回転・レターボックス・マルチビューポート・Play Mode・IME 環境） | 実装確認済み |

- [x] 設計方針の決定・着手合意（2026-11-30）
- [x] Phase 1: `ThirdParty/ImGuizmo/` への取得・配置および `.vcxproj` / `.slnx` 組み込み
- [x] Phase 1: Dear ImGui `1.92.8 WIP`（`IMGUI_VERSION_NUM 19271`）とのコンパイル互換確認および `Debug|x64` / `Release|x64` ビルド確認
- [x] Phase 2: `ImGuiController::BeginFrame()` への `ImGuizmo::BeginFrame()` 組み込み
- [x] Phase 2: `SceneGizmoController` および `SceneViewWindowController` 連携の実装
- [x] Phase 2: `EditorCameraController` / IME / `WantTextInput` との入力競合防止の実装
- [x] Phase 3: 操作モード・座標系・スナップ UI およびキーボードショートカットの実装
- [x] Phase 4: 実機での軸方向・回転・レターボックス・マルチビューポート・Play Mode 動作確認

---

## 目的と対象範囲

### 目的

`Hierarchy Window` や選択中の `GameObject` に対して、現在 `Inspector Window` の数値入力（`DragFloat3`）でのみ行っている `Transform`（位置・回転・スケール）編集を、`Scene View` 上で視覚的かつ直感的に操作できるようにする。

### ImGuizmo 採用の理由

- `ImGuizmo` は `ImGui` の `ImDrawList` 上に直接 2D/3D 投影したギズモを描画するため、DirectX 12 用の専用パイプライン（PSO・頂点/定数バッファ・深度合成パス等）を新設せずに導入できる。
- 既存の `ThirdParty/ImGui/` と同列で `Editor` プロジェクト側のみに閉じ込められるため、ImGui 非依存の `Engine/Core` および製品実行ファイル `Player`（`Player/Player.vcxproj`）に影響・依存を与えない。

### 対象範囲

| 項目 | 扱い | 備考 |
| --- | --- | --- |
| 選択中 `GameObject` の Transform ギズモ（Translate / Rotate / Scale） | 対象 | `ObjectManager::GetSelectedObject()` を対象とする |
| 座標系切替（Local / World）とスナップ操作 | 対象 | Scale は ImGuizmo 仕様上 Local 固定 |
| Scene View 内操作モード UI・ショートカット | 対象 | `W`/`E`/`R`/`X`（予定） |
| `EditorCameraController`・テキスト入力・IME との競合防止 | 対象 | 右ドラッグ中のカメラ移動と `W`/`E` が重複するため必須 |
| レターボックス表示・マルチビューポート切り離し対応 | 対象 | `ImGui::Image` 実描画矩形と `ImGui::GetWindowDrawList()` を使用 |
| `ImGuizmo::ViewManipulate` / `DrawGrid`（カメラキューブ・床グリッド） | 任意・保留 | 初期段階に含めるかは未決定事項で判断 |
| 複数オブジェクト同時選択・ピボット編集 | 対象外 | 現状 `ObjectManager` が単一選択（`m_SelectedObject`）のみのため |
| Undo / Redo 履歴管理 | 対象外 | 別途エディタ履歴基盤として扱う |
| Scene View 上のクリックによるオブジェクトピッキング（レイキャスト選択） | 対象外 | 現状の選択入口は `Hierarchy Window` とする |
| Camera / Light / Collider 等のカスタムワイヤフレームギズモ | 対象外 | 別機能として切り出す |
| 親子 Transform 階層（親行列の考慮） | 対象外 | 現状 `Transform` に親子関係がないため |
| `Player`（製品ビルド）への組み込み | 対象外 | `Editor` 専用機能とする |

---

## 期待する挙動

### 1. 表示条件

以下のすべてを満たす場合のみ、Scene View 上にギズモを描画・操作可能にする。

1. `EngineCore::Manager::ObjectManager::GetInstance()->GetSelectedObject()` が `nullptr` でない。
2. 選択中の `GameObject` が `EngineCore::General::Transform` コンポーネントを持っている。
3. 選択中の `GameObject` が `EditorCamera` 自身ではない（`EditorApp::GetEditorCameraID()` と一致しない。カメラ自身の位置にギズモが出て操作・視界阻害が起きるのを防ぐため）。
4. `EditorApp::FindEditorCamera()` が有効な `Camera*` を返す。
5. Scene View の `ImGui::Image` 描画領域の幅・高さがいずれも `1.0f` 以上である。

※ 非アクティブ（`!IsActive()`）なオブジェクトを選択している場合や Play Mode 中の扱いは「未決定事項」で確定する（初期提案としては、編集の安全性を優先し非アクティブ時・Play Mode 中の扱いを明示ルール化する）。

### 2. 操作モード・座標系・スナップ

- **操作モード（`ImGuizmo::OPERATION`）**:
  - `TRANSLATE`（平行移動）
  - `ROTATE`（回転）
  - `SCALE`（拡大縮小）
- **座標系（`ImGuizmo::MODE`）**:
  - `LOCAL` / `WORLD` を切り替え可能とする。
  - ただし `SCALE` モードでは軸方向がオブジェクトのローカル軸に一致する必要があるため、`ImGuizmo::LOCAL` 固定として扱う。
- **スナップ（Snap）**:
  - `Ctrl` キー押下中（またはツールバーの Snap トグル有効時）に既定刻み幅でスナップする。
  - 初期スナップ値案：Translate `0.5f`（または `1.0f`）、Rotate `15.0f` 度、Scale `0.1f`。

### 3. Scene View 内 UI・キーボードショートカット

- **UI（Scene View 上部固定ツールバー行）**:
  - `SceneViewWindowController::Draw()` 冒頭（`ImGui::GetContentRegionAvail()` 取得前）に 1 行の固定ツールバーを配置し、`Move (W)` / `Rotate (E)` / `Scale (R)` ボタン、`Local (X)` / `World (X)` トグル（`Scale` 時は無効化）、`Snap (Ctrl)` チェックボックスと現在モードに応じたステップ値 `DragFloat` を操作できるようにする。
  - `ImGuizmo` は `SetRect` で指定した矩形内のマウス入力を直接処理するため、画像領域（`ImGui::Image`）の直上に別領域として配置することでクリック貫通を構造的に防止している。
- **ショートカット（Unity 準拠）**:
  - `W`: Translate モードへ切替
  - `E`: Rotate モードへ切替
  - `R`: Scale モードへ切替
  - `X`: Local / World 座標系の切替
  - `Ctrl` 押下中：一時的に Snap を有効化
  - 既存の日本語入力環境（Meltype IME 対策済み）との整合性のため、ショートカット判定には `EngineCore::Input::Device::GetKeyDown` / `GetKey` を使用する。

### 4. 入力競合防止ルール

既存のカメラ操作やテキスト入力と衝突しないよう、以下の優先・排他ルールを適用する。

1. **エディタカメラ操作中の抑止**:
   - `EngineCore::General::EditorCameraController::IsControlling()` が `true` の間（Scene View 右ドラッグ中）は、ギズモの入力受付（`ImGuizmo::Enable(false)` 等）および `W`/`E`/`R`/`X` ショートカットを抑止する。特に `W` と `E` はカメラの前後・上昇移動キーと重複するため必須とする。
2. **ギズモ操作中のカメラ操作開始抑止**:
   - ギズモをドラッグ中（`ImGuizmo::IsUsing()` が `true`）は、Scene View 上での右クリックによる `EditorCameraController::BeginControl()` への遷移を抑止する。
3. **テキスト入力・ポップアップ中の抑止**:
   - `ImGui::GetIO().WantTextInput` が `true` の間（名前編集や数値直接入力中）、またはモーダル/ポップアップが開いている間はショートカットを受け付けない。
4. **Scene View フォーカス／ホバー境界**:
   - ショートカットは Scene View にフォーカス（またはホバー）があるときのみ反応させ、Hierarchy や Inspector 操作中にモードが勝手に切り替わらないようにする。

### 5. レターボックス・マルチビューポート対応

- `SceneViewWindowController::Draw()` は G-Buffer のアスペクト比（通常 16:9）を維持するため、`availSize` 内に中央寄せして `ImGui::Image` を描画している（レターボックス／ピラーボックスが発生する）。
- そのため `ImGuizmo::SetRect` にはウィンドウ全体（`GetWindowPos` / `GetWindowSize`）ではなく、`ImGui::Image` 呼び出し直後に `ImGui::GetItemRectMin()` と `ImGui::GetItemRectSize()` で取得した**画像の実描画矩形**を渡す。
- `ImGuiController::Initialize()` で `ImGuiConfigFlags_ViewportsEnable` が有効になっているため、Scene View を独立 OS ウィンドウへ切り離した場合でも描画先がずれないよう、毎フレーム描画直前に `ImGuizmo::SetDrawlist(ImGui::GetWindowDrawList())` を明示指定する。
- また、`ImGui::Image` は非インタラクティブ項目であり `ImGuizmo` も ImGui の `ActiveId` を立てないため、フローティング状態のウィンドウ内での左ドラッグがウィンドウ移動（`UpdateMouseMovingWindowEndFrame`）として扱われないよう、`ImGuiController::Initialize()` で `io.ConfigWindowsMoveFromTitleBarOnly = true` を有効化する（タイトルバー／タブからのウィンドウ移動・再ドッキングは維持される）。

### 6. 境界条件・エラー時・終了時

- **選択解除・オブジェクト削除時**: `ObjectManager::RemoveObject()` / `ClearSceneObjects()` が `m_SelectedObject` を `nullptr` にリセットするため、次フレーム以降ギズモは自動的に非表示になる。
- **Play Mode 切替時**: `EditorApp::StartPlayMode()` / `StopPlayMode()` によるシーン再構築・破棄でポインタが無効化されても `ObjectManager` 側で選択状態がクリアされる。
- **ゼロ／極小スケール時**: `Scale` の各成分が `0.0f` または極小値（例: `|s| < 1e-4f`）のとき、ワールド行列が特異になり `XMMatrixDecompose` が失敗または回転が不定になるため、ギズモへ渡す行列側または書き戻し側でガードし、分解失敗時は `Transform` を書き換えない（NaN / Inf 混入を禁止する）。

---

## 公開API・編集項目

### サードパーティ配置・ビルド統合（案）

- 配置先: `ThirdParty/ImGuizmo/`
  - 格納対象: `ImGuizmo.h`, `ImGuizmo.cpp`, `LICENSE`（`src/ImGuizmo.h`, `src/ImGuizmo.cpp`, `LICENSE` の最小ファイルのみ取り込み）。
- プロジェクト統合方式（採用済み：独立 StaticLibrary）:
  - `ThirdParty/ImGuizmo/ImGuizmo.vcxproj`（および `.vcxproj.filters`）を静的ライブラリとして新設し、`DirectX12.slnx`・`Editor/Editor.vcxproj`・`Editor/AsteroidEditor.vcxproj` から参照する。`ThirdParty/ImGui/ImGui.vcxproj` と同様の構成に揃える（`PlatformToolset` `v145`、C++20、`MultiByte`、Debug=`/MDd`・Release=`/MD`、追加インクルードディレクトリに `$(MSBuildThisFileDirectory)..\ImGui\Code`）。
  - `ImGuizmo.cpp` 内で `#ifndef IMGUI_DEFINE_MATH_OPERATORS` を自動定義するため、プロジェクト側での重複定義は不要。
- **モジュール境界の維持**: `Engine/Core.vcxproj` および `Player/Player.vcxproj` には `ImGuizmo` をリンク・インクルードさせない。

### Editor 側 新規・編集対象（実装済み）

1. **新設: `Editor/GUIController/SceneGizmoController.h` / `.cpp`**
   - 責務:
     - 操作モード（`Translate` / `Rotate` / `Scale`）、座標系（`Local` / `World`）、スナップ有効状態・刻み幅の保持
     - 上部ツールバー（`DrawToolbar`）の描画
     - ショートカット入力（`HandleShortcuts`）のハンドリング（競合ガード込み）
     - 対象 `GameObject` 判定、`Transform` ⇔ ワールド行列変換、`ImGuizmo::Manipulate` 呼び出し、安全な `Transform` 書き戻し
   - 実装メソッド:
     - `void DrawToolbar();`
     - `void HandleShortcuts(bool canAcceptShortcut);`
     - `void DrawGizmo(const ImVec2& imageMin, const ImVec2& imageSize, EngineCore::General::Camera* editorCamera, EngineCore::General::GameObject* selectedObject, const std::optional<std::uint64_t>& editorCameraID, bool isCameraControlling);`
     - `bool IsUsing() const;`
     - `bool IsOver() const;`
2. **編集: `Editor/GUIController/ImGuiController.cpp`**
   - `ImGuiController::Initialize()` で `io.ConfigWindowsMoveFromTitleBarOnly = true;` を設定し、切り離したウィンドウ内の画像・ギズモ上での左ドラッグによるウィンドウ誤移動を防止。
   - `ImGuiController::BeginFrame()` 内の `ImGui::NewFrame();` 直後に `ImGuizmo::BeginFrame();` を追加。
3. **編集: `Editor/GUIController/SceneViewWindowController.h` / `.cpp`**
   - `SceneGizmoController m_GizmoController;` をメンバとして保有。
   - `m_GizmoController.DrawToolbar();` を画像描画領域の直前に描画。
   - `ImGui::Image(...)` 描画後、`ImGui::GetItemRectMin()` / `ImGui::GetItemRectSize()` を取得してショートカット・ギズモ処理を実行。画像ホバー中の左/右クリックで `ImGui::SetWindowFocus()` を行う。
   - カメラ操作開始判定を `if (!m_GizmoController.IsUsing() && isImageHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right))` に変更。
4. **編集: `DirectX12.slnx` / `Editor/Editor.vcxproj` / `Editor/Editor.vcxproj.filters` / `Editor/AsteroidEditor.vcxproj`**
   - `ImGuizmo.vcxproj` および `SceneGizmoController.h` / `.cpp` の追加・参照設定。

### Engine / シーン保存形式への影響

- `Engine/Core` の公開 API、`Transform` のメンバ、`SceneSerializer`（`.scene.yaml` 形式）には変更を加えない。既存のシーンファイルとの後方・前方互換性を完全に維持する。

---

## 処理の流れと所有権

### 1 フレームの処理順序

1. `EditorApp::Update()`
   - `Engine::Update()` 内で `Input::Update()`、オブジェクト削除フラッシュ（`FlushRemovedObjects()`）、各 `Update()`（`EditorCameraController::Update()` を含む）が実行される。
2. `EditorApp::Draw()`
   - `m_Engine.RenderView(FindEditorCamera(), RenderTargetType::SCENE_VIEW)` が実行され、この中で `Camera::Draw()` が呼び出されて `EditorCamera` の `m_ViewMatrix` および `m_ProjectionMatrix` が最新化される。
   - `m_ImGuiController.BeginFrame()` が `ImGui::NewFrame()` と `ImGuizmo::BeginFrame()` を呼ぶ。
   - `m_WindowManager.DrawWindows()` が `SceneViewWindowController::Draw()` を呼ぶ。
     1. `ImGui::Image` で `SCENE_VIEW` テクスチャをレターボックス込みで描画する。
     2. `ImGui::GetItemRectMin()` / `ImGui::GetItemRectSize()` を取得し、`ImGuizmo::SetDrawlist(ImGui::GetWindowDrawList())` と `ImGuizmo::SetRect(rectMin.x, rectMin.y, rectSize.x, rectSize.y)` を設定する。
     3. `ImGuizmo::SetOrthographic(false)` を設定し、`ImGuizmo::Enable(!EditorCameraController::IsControlling())` でカメラ操作中はギズモ操作を無効化する。
     4. ショートカットおよびオーバーレイ UI を処理する。
     5. 表示条件を満たせば `ImGuizmo::Manipulate(...)` を実行し、戻り値が `true` かつ数値が有限値（`std::isfinite`）である場合に限り `Transform` へ書き戻す。
     6. `!m_GizmoController.IsUsing()` の場合のみ右クリックで `EditorCameraController::BeginControl()` を許可する。
   - `m_ImGuiController.EndFrame()` が `ImGui::Render()` と `RenderPlatformWindowsDefault()` を実行し、ImDrawList 上のギズモを描画する。

### 行列規約と Transform 変換（本リポジトリ固有の重要仕様）

#### (1) View / Projection 行列の取得とメモリレイアウト

- `Camera::Draw()`（`Engine/Source/Component/Camera/Camera.cpp:50-57, 121`）は以下を生成して保持している：
  - `m_ViewMatrix = XMMatrixLookAtLH(pos, eyev, up)`
  - `m_ProjectionMatrix = XMMatrixPerspectiveFovLH(XMConvertToRadians(m_Fov), 1920.0f / 1080.0f, m_Near, m_Far)`（G-Buffer 描画時は 1920x1080 固定アスペクトで計算され、`SceneViewWindowController` も同じ 16:9 等アスペクトで `drawSize` を算出しているため、`ImGui::Image` 矩形のアスペクト比と一致する）
- DirectXMath の `XMMATRIX` を `XMStoreFloat4x4(&m, mat)` で格納した `float[16]` は、行ベクトル前提で平行移動成分が第 4 行 `m[3][0..2]`（先頭から 12, 13, 14 番目）に配置される。これは `ImGuizmo` 内部の `matrix_t`（`v.position` = `m16[12..14]`）と同じメモリレイアウトであるため、**`ImGuizmo::Manipulate` にはシェーダー cbuffer 用の `XMMatrixTranspose` を掛けず、`XMStoreFloat4x4` の結果をそのまま渡す**。
  - ※ 実機検証（Phase 4）にて、左手系 + `XMMatrixPerspectiveFovLH` + `XMMatrixLookAtLH` との組み合わせで、各軸の色・矢印の向き・ドラッグ方向・回転方向がすべて一致することを必ず確認する。

#### (2) ワールド行列の構築

- `MeshRenderer::Draw()`（`Engine/Source/Component/Polygon/MeshRenderer.cpp:21-24`）および `FractalTreeRenderer::Draw()`（`Engine/Source/Component/Polygon/FractalTreeRenderer.cpp:44-47`）と完全に一致させるため、以下の順でワールド行列を構築する：
  $$W = S(\text{Scale}) \cdot R_{\text{RollPitchYaw}}(\text{Rotation.x}, \text{Rotation.y}, \text{Rotation.z}) \cdot T(\text{Position})$$
  （コード上は `XMMatrixScaling * XMMatrixRotationRollPitchYaw(rot.x, rot.y, rot.z) * XMMatrixTranslation`）
- `Scale` の各成分が `0.0f` に近い場合（例: `std::fabs(s) < 1e-4f`）は、行列構築前に符号を保って最小値へクランプする等で特異行列化を防ぐ。

#### (3) `Transform` への書き戻し（`XMMatrixRotationRollPitchYaw` 準拠の独自逆算）

- **注意点**: `ImGuizmo::DecomposeMatrixToComponents` は XYZ オイラー角・**度数法（degree）** を返すため、本エンジンの `Transform::Rotation`（`XMMatrixRotationRollPitchYaw(pitch, yaw, roll)` 準拠の**ラジアン**）と回転順・単位が一致しない。そのまま代入すると複数軸回転時に別姿勢へ崩れる。
- よって書き戻しには以下を使用する：
  1. `XMMatrixDecompose(&scaleVec, &rotQuat, &transVec, manipulatedWorld)` で拡大縮小・回転クォータニオン・平行移動を分離する。戻り値が `false` の場合は書き戻さない。
  2. `ROTATE` モード時は、`XMMatrixRotationQuaternion(rotQuat)` から回転行列 $R$ を得て、`XMMatrixRotationRollPitchYaw(pitch, yaw, roll)`（$R = R_z(\text{roll}) R_x(\text{pitch}) R_y(\text{yaw})$、行ベクトル規約）に対応する `(pitch, yaw, roll)` を逆算する：
     - $R_{21} = -\sin(\text{pitch})$ であるため、$\text{pitch} = \arcsin(\operatorname{clamp}(-R_{21}, -1.0f, 1.0f))$
     - 非ジンバルロック時（$|\cos(\text{pitch})| > 10^{-5}$）：
       $\text{yaw} = \operatorname{atan2}(R_{20}, R_{22})$、$\text{roll} = \operatorname{atan2}(R_{01}, R_{11})$
     - ジンバルロック時（$|\cos(\text{pitch})| \le 10^{-5}$）：
       $\text{roll} = 0.0f$、$\text{yaw} = \operatorname{atan2}(-R_{02}, R_{00})$
  3. **操作モード別の部分更新**:
     - `TRANSLATE`: `transform->Position` のみ更新（浮動小数誤差による `Rotation` / `Scale` のチラつきを防止）。
     - `ROTATE`: `transform->Rotation` のみ更新。
     - `SCALE`: `transform->Scale` のみ更新。

### GPU リソースと同期

- `ImGuizmo` は新規の D3D12 バッファ、テクスチャ、PSO、シェーダー、SRV ディスクリプタを作成しない。すべて既存の `ImGuiController` の `ImDrawList` 描画パス内で完結するため、GPU 同期や解放順序の追加制約は発生しない。

---

## 現在の実装と差異

調査時点でソースコードから直接確認した事項を整理する。

| 分類 | 内容 | 根拠（ファイル / シンボル） |
| --- | --- | --- |
| 実装済み | Scene View ウィンドウ描画、G-Buffer アスペクト比維持（レターボックス中央寄せ） | `Editor/GUIController/SceneViewWindowController.cpp` (`SceneViewWindowController::Draw`) |
| 実装済み | Scene View 右クリックによるエディタカメラ操作開始・制御 | `Editor/GUIController/SceneViewWindowController.cpp:65-68`, `Editor/Component/EditorCameraController.cpp` |
| 実装済み | ImGui 初期化・Docking・マルチビューポート（`ImGuiConfigFlags_ViewportsEnable`）・IME 制御 | `Editor/GUIController/ImGuiController.cpp` (`Initialize`, `BeginFrame`, `EndFrame`) |
| 実装済み | Dear ImGui バージョンは `1.92.8 WIP`（`IMGUI_VERSION_NUM 19271`） | `ThirdParty/ImGui/Code/imgui.h:32-33` |
| 実装済み | 選択オブジェクト管理・削除/シーン切替時の選択自動クリア | `Engine/Source/Manager/ObjectManager.h:67-73`, `ObjectManager.cpp:74-76, 153-155` |
| 実装済み | EditorCamera 生成・ID 保持・Scene View 描画時の `Camera::Draw()` 更新 | `Editor/EditorApp.cpp:50-64, 88-103, 114`, `Engine/Source/Component/Camera/Camera.cpp:37-133` |
| 実装済み | `Transform` 構造体・`MeshRenderer` 等のワールド行列構築式 | `Engine/Source/Component/Transform/Transform.h:11-15`, `Engine/Source/Component/Polygon/MeshRenderer.cpp:21-24` |
| 実装済み | IME 横取り非依存のデバイス入力層 | `Engine/Source/Input/Input.h:63-75` |
| 実装済み | `ThirdParty/ImGuizmo` の取り込みおよびビルド設定（`ImGuizmo.vcxproj` / `.slnx` / `Editor.vcxproj` / `AsteroidEditor.vcxproj`） | `ThirdParty/ImGuizmo/ImGuizmo.vcxproj`, `DirectX12.slnx` |
| 実装済み | `ImGuizmo::BeginFrame` / `SetRect` / `Manipulate` / ツールバー / 競合ガード | `Editor/GUIController/ImGuiController.cpp`, `SceneGizmoController.*`, `SceneViewWindowController.*` |
| 実装確認済み | 最新版 `ImGuizmo`（`v1.92.5 WIP`、内部 `#if IMGUI_VERSION_NUM < 19276` 対応済み）と `ImGui 1.92.8 WIP` のコンパイル可否 | `Debug|x64`・`Release|x64` ともに 0 エラー・該当ファイル警告 0 |
| 未確認 | `ImGuizmo` 上での `XMMatrixPerspectiveFovLH` / `XMMatrixLookAtLH` の軸・回転方向実機挙動 | Phase 4 で確認予定 |

### 既存実装上の注意点（ギャップ・制約）

1. **`Transform` の回転規約の二面性**:
   - メッシュ描画系（`MeshRenderer.cpp`、`FractalTreeRenderer.cpp`）は `XMMatrixRotationRollPitchYaw(rot.x, rot.y, rot.z)` を使用しているが、`Transform::GetForward()`（`Engine/Source/Component/Transform/Transform.cpp:8-14`）は独自三角関数式（`y=0` 時 `forward=(1, 0, 0)` 系）を使っており、`Camera.cpp` / `Light.cpp` / `EditorCameraController.cpp` がこれを参照している。
   - 通常のメッシュオブジェクトの移動・回転・拡縮には `XMMatrixRotationRollPitchYaw` 準拠が一致するが、`Light` やゲーム内 `Camera` をギズモで回転させた場合、ギズモのローカル軸と `Light` / `Camera` の向きが一致しない可能性がある。
2. **`Transform::Quaternion` フィールド**:
   - `Transform.h:14` に `Vector4 Quaternion` が宣言されているが、エンジン内の描画・シリアライズ（`SceneSerializer.cpp:320-324`）・Inspector（`TransformDrawer.cpp`）では参照されておらず未使用となっている。本機能でも `Rotation`（`Vector3`）のみを正として扱う。
3. **親子階層なし**:
   - `GameObject` / `Transform` に親子関係がないため、`Transform` の値そのものがワールド変換になる。

---

## 受け入れ条件と検証

### 1. 静的確認

- `Engine/Core.vcxproj` および `Player/Player.vcxproj` に `ImGuizmo` への依存・インクルードが混入していないこと。
- `Transform` 書き戻し時に有限値チェックと特異スケール保護があり、NaN / Inf を書き込まないこと。
- 選択オブジェクトが `EditorCamera` 自身のとき、および `Transform` 未所持のときギズモを呼び出さないこと。

### 2. C++ ビルド確認（実施済み・2026-12-05）

`vcvars64.bat`（Visual Studio 2026 Community / `v145`）で環境を初期化し、以下を確認した（Windows サンドボックス内では `mspdbsrv.exe` 通信による `error C1902` でブロックされたため、サンドボックス外で実行）。

- `msbuild Editor\AsteroidEditor.vcxproj /t:Build /p:Configuration=Debug /p:Platform=x64 /m`: **成功**（0 エラー、0 警告）
- `msbuild Editor\AsteroidEditor.vcxproj /t:Build /p:Configuration=Release /p:Platform=x64 /m`: **成功**（0 エラー、変更ファイルに関する警告 0）
- `msbuild Player\Player.vcxproj /t:Build /p:Configuration=Debug /p:Platform=x64 /m`: C++ コンパイルおよび `AsteroidPlayer.exe` リンクは **成功**（`ImGuizmo` 非依存を確認）。ビルド後ターゲット `AsteroidDeployPlayer` 内の `ShaderCompiler.exe` は未変更の既存シェーダー `Engine\Shader\ProcedualTexture.hlsl(63,19-48)`（`error X3013: 'fbm2': no matching 2 parameter function`）によりコード 1 で終了（本機能とは無関係な既存エラー）。

### 3. 実行・画面確認（Phase 4）

1. **基本操作と左手系整合性**:
   - Hierarchy でメッシュ付き `GameObject`（例: キューブ、モデル等）を選択し、Scene View にギズモが表示されること。
   - Translate（X/Y/Z 矢印および平面ハンドル）、Rotate（X/Y/Z リング）、Scale（X/Y/Z 軸および中央一括）をドラッグした際、見た目上の移動・回転・拡縮方向と `Inspector Window` の `Transform` 数値変化が一致すること。
   - 複数軸（Pitch/Yaw/Roll すべて非ゼロ）が回転した状態から Rotate ギズモを操作しても姿勢が急変・反転せず滑らかに回ること。
2. **座標系・スナップ・UI**:
   - `Local` / `World` 切替で回転済みオブジェクトのギズモ軸向きが切り替わること（`Scale` は `Local` で正しく軸に揃うこと）。
   - `Ctrl` 押下中（または Snap 有効時）に指定ステップ刻みで変化すること。
3. **レターボックス・マルチビューポート**:
   - Scene View のウィンドウ縦横比を大きく変えて上下または左右に黒帯（レターボックス／ピラーボックス）が出た状態でも、ギズモの見た目とマウスヒット判定がずれないこと。
   - Scene View をメインウィンドウ外へドラッグして独立 OS ウィンドウに切り離した状態でも、ギズモが正しく描画・操作できること。
4. **競合防止・境界条件**:
   - 右ドラッグでエディタカメラ操作中に `W`/`E` を押してもカメラ移動が正常に効き、ギズモ操作モードが勝手に切り替わったりギズモに吸われたりしないこと。
   - ギズモドラッグ中に右クリックしてもカメラ操作へ誤遷移しないこと。
   - Hierarchy で名前編集中（`WantTextInput`）や Meltype IME 有効環境でも文字入力やショートカットが誤動作しないこと。
   - `EditorCamera` を Hierarchy で選択してもギズモが出ないこと。
   - 選択オブジェクトを削除／シーン新規作成／Play → Stop 復元してもクラッシュしないこと。
   - Scale を `0.0` にしてもクラッシュや NaN 化が起きないこと。

---

## 決定済み事項（旧・未決定事項）

2026-11-30 の実装着手時に以下の方針で確定・実装した。

1. **ImGuizmo のプロジェクト統合方式**:
   - `ThirdParty/ImGuizmo/ImGuizmo.vcxproj` を静的ライブラリとして新設する案（案A）を採用。
2. **初期実装のスコープ**:
   - Transform ギズモ（Translate / Rotate / Scale、Local / World、Snap）のみを実装（`ViewManipulate` / `DrawGrid` は今回対象外）。
3. **操作ツールバーの配置**:
   - Scene View の画像領域（`ImGui::Image`）直上に 1 行の固定ツールバー行を配置し、クリック貫通を構造的に防ぐ方式を採用。
4. **ショートカットキー構成と入力取得経路**:
   - `W`（Translate）/ `E`（Rotate）/ `R`（Scale）/ `X`（Local/World トグル）、`Ctrl` 押下中一時 Snap。IME 環境でも確実に動作するよう `EngineCore::Input::Device::GetKeyDown` / `GetKey` を採用。
5. **Play Mode 中および非アクティブオブジェクト選択時の扱い**:
   - Play Mode 中も操作可（Stop 時にスナップショット復元されるため）。`IsActive() == false` のオブジェクト選択時はギズモを非表示。
6. **`Light` / ゲーム内 `Camera` 選択時の回転規約差の扱い**:
   - `MeshRenderer` 系の `XMMatrixRotationRollPitchYaw` 基準で統一。
