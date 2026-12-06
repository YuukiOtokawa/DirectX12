# ImGui スタイルカスタマイズ 仕様書

## 進捗
- **現在の状態:** 実装確認済み
- **作業ワークツリー:** `.claude/worktrees/imgui-style-customizer`（ブランチ: `feat/imgui-style-customizer`）
- **完了条件:**
  - [x] 仕様の合意（Claude Code による仕様レビュー完了・ユーザー承認済み）
  - [x] 実装完了（ワークツリー内）
  - [x] 検証完了（静的確認・ビルド・実行時シェーダー/動作確認）※静的確認・Debug/Release ビルド完了、ユーザー実機・画面動作確認完了（本機能でシェーダー変更なし）
  - [x] 最終コードレビュー完了（Claude Code による LGTM 判定）

---

## 1. 目的とスコープ

### 背景・解決したい課題
現在のエディタ（`Editor/GUIController/ImGuiController.cpp`）では、`ImGuiStyle` の設定がコード内にハードコードされており（`ItemSpacing.y = 8.0f`、`WindowPadding = (1, 1)`、`ViewportsEnable` 時の `WindowRounding = 0.0f` / `WindowBg.w = 1.0f` 等）、フォントも ImGui 内蔵のデフォルトフォント（ProggyClean、ASCII のみ）を使用している。そのため、エディタの配色・角丸・余白・フォントサイズ・日本語フォントなどをユーザーが画面上から自由に調整し、好みの見た目で作業することができない。

### やること（スコープ内）
1. **UI デザインカスタマイズウィンドウ（`StyleEditorWindowController`）の追加**
   - 2層構成のタブ UI：
     - **基本タブ（Basic）:** プリセット切替、代表的なカラーグループ、各種角丸（Rounding）、主要余白・枠線サイズ、フォント選択・フォントサイズ・UI 全体スケール。
     - **詳細タブ（Advanced）:** `ImGuiCol_*` 全カラー項目（検索フィルタ付き）および後述の「テーマ対象フィールド一覧」に含まれる全 `ImGuiStyle` 数値・bool・列挙プロパティ。
   - 編集中はリアルタイムでライブプレビュー反映する。
   - **明示的保存・復元:** `Save` ボタンで保存、`Revert` ボタンで最後に保存した状態に戻す、`Reset to Default` で作業中テーマを `Engine Default` へ戻す。
   - ウィンドウの初期状態は非表示（`m_IsActive = false`、他ウィンドウと同じくアクティブ状態は永続化しない）とし、`WindowManager` の一覧チェックボックスと Win32 メニューバー（`Window > Style Customizer`）の両方から開閉できる。
2. **組み込みプリセットとカスタムプリセット管理**
   - 組み込みプリセット（`Engine Default` / `ImGui Dark` / `ImGui Light` / `ImGui Classic`）の切替。
   - ユーザーが作成したスタイルを名前付きカスタムプリセットとして保存・切替・削除できる機能。
3. **フォントカスタマイズと日本語グリフ対応**
   - SIL OFL ライセンスの静的日本語フォント（**BIZ UDGothic Regular / Bold**: `BIZUDGothic-Regular.ttf` / `BIZUDGothic-Bold.ttf`、各 5MB 以下）とライセンス文書（`OFL.txt`）をリポジトリ内の `Editor/Resource/Fonts/` に同梱し、初期フォント（Regular）として採用する。
   - 実行時パスは `EngineCore::ResourcePath::GetEngineRoot()` + `Editor/Resource/Fonts/BIZUDGothic-Regular.ttf`（または `BIZUDGothic-Bold.ttf`）で解決する（Editor は `EditorApp.cpp:46` で `ResourcePath::Layout::Repository` モード固定のため、ビルド後コピーは不要）。
   - DirectWrite（`IDWriteFactory` / `IDWriteFontCollection`）により Windows システム／ユーザーフォントを**フォントファミリ＋実ウェイト（Regular / Medium / Bold 等、`.ttc` の `face_index` 含む）**単位で列挙して選択できる機能（DirectWrite 初期化失敗時は `FOLDERID_Fonts` フォルダ走査へフォールバック）。
   - Windows ファイルダイアログ（`Editor/Utility/FilePicker::OpenFileDialog`）で任意の `.ttf` / `.otf` / `.ttc` を指定できる機能。
   - フォントサイズ（px、`style.FontSizeBase` による即時変更）および UI 全体スケール（`style.FontScaleMain`）の変更。
   - Dear ImGui 1.92.8（`ImGuiBackendFlags_RendererHasTextures`）の動的フォント機構を使い、日本語グリフをオンデマンドで読み込み文字化けなく表示する。
4. **エディタ共通設定としての永続化**
   - `%APPDATA%\AsteroidEngine\ui_theme.yaml` に現在のテーマ設定を YAML 形式で保存し、起動時に自動適用する（`ProjectHub` 画面を含む全プロジェクト共通で反映）。
   - カスタムプリセットは `%APPDATA%\AsteroidEngine\themes\<preset_name>.yaml` に保存する。

### やらないこと（スコープ外）
- プロジェクトごと（`ProjectSettings/` 配下）の個別テーマ切替。
- Player（ランタイム製品ビルド）への UI テーマ適用（エディタ専用機能とする）。
- `ProjectHub` 画面から直接 `Style Customizer` を開くこと（`WindowManager` は `AppMode::Editor` のみ描画されるため、編集はプロジェクトを開いたエディタ画面で行う。保存済みテーマは `ProjectHub` にも反映される）。
- ImGuizmo のカスタム配色や、DirectX 12 シーン背景色（クリアカラー）のカスタマイズ。
- フォントの太字・斜体など複数ウェイト同時ブレンドや、部分ウィジェット単位の個別フォント指定。
- 自動保存および終了時のテーマ未保存確認モーダル（明示的 `Save` のみで永続化し、未保存のまま終了した場合は破棄する）。

---

## 2. 設計・詳細仕様

### 事前ソース確認済み事項（ImGui 1.92.8 / 既存コード）
- `ThirdParty/ImGui/Code/imgui.cpp:2566-2581`: `ImFileOpen()` は Windows (MSVC) で `MultiByteToWideChar(CP_UTF8, ...)` による UTF-8 → UTF-16 変換を行うため、`AddFontFromFileTTF` へ UTF-8 パスを直接渡せる。
- `Editor/Utility/FilePicker.cpp:25-39`: `OpenFileDialog()` の戻り値 `std::string` は `WideCharToMultiByte(CP_UTF8, ...)` により UTF-8 で返却される。
- `ThirdParty/ImGui/Code/imstb_truetype.h:1304`: `stbtt_tag(font, "OTTO")` により CFF ベースの `.otf` に対応している（ただし読み込み失敗・異常フォント時は安全にフォールバックする）。
- `ThirdParty/ImGui/Code/imgui_impl_dx12.cpp:7,1004`: `ImGuiBackendFlags_RendererHasTextures` および `ImGui_ImplDX12_UpdateTexture()` が有効。
- `Editor/Utility/FileOperations.h:19`: `ValidateFileName()` が空文字・`.`/`..`・末尾空白/ドット・禁止文字・制御文字・Windows 予約デバイス名を検証済み。

---

### データ構造・クラス設計

#### 1. テーマ対象フィールド一覧（`ImGuiStyle` の適用・比較・YAML 保存対象）

`ImGuiStyle` を丸ごとコピー・`memcmp` すると、ImGui が毎フレーム／DPI 変化時に更新する内部フィールド（`FontSizeBase`, `FontScaleDpi`, `_MainScale`, `_NextFrameFontSizeBase`）を破壊し、さらにパディングによる `IsDirty()` 誤検知や `FontSettings::uiScale` との二重管理を引き起こす。
そのため、テーマとして保持・適用・比較・YAML 化するフィールドは **以下の明示リストに限定** する。

- **対象外（絶対にテーマ側から丸ごとコピーしない）:**
  - `FontSizeBase`（`FontSettings::fontSizePx` から単方向で適用）
  - `FontScaleMain`（`FontSettings::uiScale` から単方向で適用）
  - `FontScaleDpi`（ImGui 管理）
  - `_MainScale`, `_NextFrameFontSizeBase`（ImGui 内部フィールド）
  - `HoverStationaryDelay`, `HoverDelayShort`, `HoverDelayNormal`, `HoverFlagsForTooltipMouse`, `HoverFlagsForTooltipNav`（挙動系パラメータ）

- **テーマ対象スタイルフィールド（`UiStyleParams` 構造体として明示定義、全項目を YAML 化・比較・適用）:**

| YAML キー | 型 | クランプ範囲 | 既定値（Engine Default） |
| --- | --- | --- | --- |
| `alpha` | `float` | `[0.2f, 1.0f]` | `1.0f` |
| `disabled_alpha` | `float` | `[0.1f, 1.0f]` | `0.6f` |
| `window_padding` | `ImVec2` | `[0.0f, 32.0f]` | `(1.0f, 1.0f)` |
| `window_rounding` | `float` | `[0.0f, 24.0f]` | `0.0f` |
| `window_border_size` | `float` | `[0.0f, 4.0f]` | `1.0f` |
| `window_border_hover_padding` | `float` | `[0.0f, 16.0f]` | `4.0f` |
| `window_min_size` | `ImVec2` | `[16.0f, 512.0f]` | `(32.0f, 32.0f)` |
| `window_title_align` | `ImVec2` | `[0.0f, 1.0f]` | `(0.0f, 0.5f)` |
| `window_menu_button_position` | `int` (`ImGuiDir`) | `None(-1) / Left(0) / Right(1)` | `Left (0)` |
| `child_rounding` | `float` | `[0.0f, 24.0f]` | `0.0f` |
| `child_border_size` | `float` | `[0.0f, 4.0f]` | `1.0f` |
| `popup_rounding` | `float` | `[0.0f, 24.0f]` | `0.0f` |
| `popup_border_size` | `float` | `[0.0f, 4.0f]` | `1.0f` |
| `frame_padding` | `ImVec2` | `[0.0f, 32.0f]` | `(4.0f, 3.0f)` |
| `frame_rounding` | `float` | `[0.0f, 24.0f]` | `0.0f` |
| `frame_border_size` | `float` | `[0.0f, 4.0f]` | `0.0f` |
| `item_spacing` | `ImVec2` | `[0.0f, 32.0f]` | `(8.0f, 8.0f)` |
| `item_inner_spacing` | `ImVec2` | `[0.0f, 32.0f]` | `(4.0f, 4.0f)` |
| `cell_padding` | `ImVec2` | `[0.0f, 32.0f]` | `(4.0f, 2.0f)` |
| `touch_extra_padding` | `ImVec2` | `[0.0f, 16.0f]` | `(0.0f, 0.0f)` |
| `indent_spacing` | `float` | `[0.0f, 64.0f]` | `21.0f` |
| `columns_min_spacing` | `float` | `[0.0f, 64.0f]` | `6.0f` |
| `scrollbar_size` | `float` | `[4.0f, 32.0f]` | `14.0f` |
| `scrollbar_rounding` | `float` | `[0.0f, 24.0f]` | `9.0f` |
| `scrollbar_padding` | `float` | `[0.0f, 16.0f]` | `2.0f` |
| `grab_min_size` | `float` | `[4.0f, 32.0f]` | `12.0f` |
| `grab_rounding` | `float` | `[0.0f, 24.0f]` | `0.0f` |
| `log_slider_deadzone` | `float` | `[0.0f, 16.0f]` | `4.0f` |
| `image_rounding` | `float` | `[0.0f, 24.0f]` | `0.0f` |
| `image_border_size` | `float` | `[0.0f, 4.0f]` | `0.0f` |
| `tab_rounding` | `float` | `[0.0f, 24.0f]` | `5.0f` |
| `tab_border_size` | `float` | `[0.0f, 4.0f]` | `0.0f` |
| `tab_bar_border_size` | `float` | `[0.0f, 4.0f]` | `1.0f` |
| `tab_bar_overline_size` | `float` | `[0.0f, 4.0f]` | `1.0f` |
| `table_angled_headers_angle` | `float` | `[-50.0f, 50.0f]` (deg) | `35.0f` |
| `table_angled_headers_text_align` | `ImVec2` | `[0.0f, 1.0f]` | `(0.5f, 0.0f)` |
| `color_button_position` | `int` (`ImGuiDir`) | `Left(0) / Right(1)` | `Right (1)` |
| `button_text_align` | `ImVec2` | `[0.0f, 1.0f]` | `(0.5f, 0.5f)` |
| `selectable_text_align` | `ImVec2` | `[0.0f, 1.0f]` | `(0.0f, 0.0f)` |
| `separator_size` | `float` | `[0.0f, 8.0f]` | `1.0f` |
| `separator_text_border_size` | `float` | `[0.0f, 8.0f]` | `3.0f` |
| `separator_text_align` | `ImVec2` | `[0.0f, 1.0f]` | `(0.0f, 0.5f)` |
| `separator_text_padding` | `ImVec2` | `[0.0f, 48.0f]` | `(20.0f, 3.0f)` |
| `display_window_padding` | `ImVec2` | `[0.0f, 64.0f]` | `(19.0f, 19.0f)` |
| `display_safe_area_padding` | `ImVec2` | `[0.0f, 64.0f]` | `(3.0f, 3.0f)` |
| `docking_node_has_close_button` | `bool` | `true / false` | `true` |
| `docking_separator_size` | `float` | `[0.0f, 12.0f]` | `2.0f` |
| `mouse_cursor_scale` | `float` | `[0.5f, 3.0f]` | `1.0f` |
| `anti_aliased_lines` | `bool` | `true / false` | `true` |
| `anti_aliased_lines_use_tex` | `bool` | `true / false` | `true` |
| `anti_aliased_fill` | `bool` | `true / false` | `true` |
| `curve_tessellation_tol` | `float` | `[0.1f, 10.0f]` | `1.25f` |
| `circle_tessellation_max_error` | `float` | `[0.1f, 10.0f]` | `0.30f` |
| `colors` | `ImVec4[ImGuiCol_COUNT]` | 各要素 `[0.0f, 1.0f]` | `StyleColorsDark` + `WindowBg.w = 1.0f` |

- NaN / Inf 対策: YAML 読み込み時および適用前に `std::isfinite()` を確認し、非有限値は既定値へ戻した上で上記範囲へクランプする。
- **Engine Default の確定:** 現行 `ImGuiController.cpp:166-172` の見た目（`StyleColorsDark` ベース、`WindowPadding = (1, 1)`、`ItemSpacing = (8, 8)`、`WindowRounding = 0.0f`、`Colors[ImGuiCol_WindowBg].w = 1.0f`）をそのまま `Engine Default` プリセットの初期値として固定し、既存の `ImGuiController.cpp` での強制上書き処理は削除する（既定の見た目回帰を防ぎつつ、ユーザー編集値を上書きしないようにする）。

#### 2. `Editor::UiThemeData`
配置: `Editor/GUIController/UiThemeManager.h` / `.cpp`

```cpp
namespace Editor {

    enum class FontSourceType {
        BundledDefault, // 同梱デフォルトフォント (Editor/Resource/Fonts/BIZUDGothic-Regular.ttf)
        ImGuiBuiltin,   // ImGui 内蔵 ProggyClean
        SystemFont,     // FOLDERID_Fonts / ユーザーフォント配下のファイル
        CustomFile      // 任意の .ttf / .otf / .ttc 絶対パス
    };

    struct FontSettings {
        FontSourceType source = FontSourceType::BundledDefault;
        std::string fontPath;      // SystemFont / CustomFile 時の UTF-8 パス（BundledDefault / ImGuiBuiltin 時は空）
        int fontWeight = 400;      // BundledDefault: 400(Regular)/700(Bold), SystemFont: 100..950
        int fontFaceIndex = 0;     // .ttc 内のフェイス番号 (ImFontConfig::FontNo)
        float fontSizePx = 16.0f;  // 基準フォントサイズ (範囲: 10.0f ～ 36.0f) -> style.FontSizeBase へ単方向反映
        float uiScale = 1.0f;      // UI 全体スケール (範囲: 0.75f ～ 2.0f) -> style.FontScaleMain へ単方向反映
    };

    struct UiThemeData {
        int schemaVersion = 1;
        std::string activePresetName = "Engine Default";
        FontSettings font;
        UiStyleParams style;
    };

}
```

- `IsDirty()` 判定は `UiThemeData` の全対象フィールド（`font` と `style` の各メンバー。float は `std::fabs(a - b) > 1e-4f` で比較）をフィールド単位で比較する。`activePresetName` の差異も含める。
- **YAML スキーマ（`ui_theme.yaml` / `themes/<name>.yaml`）:**
  - `schema_version`: `1`（将来版 `> 1` を読んだ場合は Warning ログを出し、読めるキーのみ取り込んで未認識キーは無視するベストエフォート読み込みとする）
  - `preset_name`: 文字列（`themes/<file>.yaml` 読み込み時はファイル名のステムを正とし、`preset_name` と食い違った場合はファイル名側を採用する）
  - `font`: `source`, `path`, `weight`, `face_index`, `size_px`, `ui_scale`
  - `style`: 上記テーブルの全キー + `colors`（`ImGui::GetStyleColorName(i)` をキーとする `[r, g, b, a]` 配列）

#### 3. `Editor::UiThemeManager`
配置: `Editor/GUIController/UiThemeManager.h` / `.cpp`

責務:
- テーマの読み込み・保存（`%APPDATA%\AsteroidEngine\ui_theme.yaml`）。原子的書き込み（`.tmp` → `rename`）は `ProjectManager.cpp` の `WriteTextFileUtf8` を `Editor::FileOperations::WriteTextFileUtf8` へ共通化して利用する（複製しない）。
- 組み込みプリセット（`Engine Default` / `ImGui Dark` / `ImGui Light` / `ImGui Classic`）の生成。
- カスタムプリセット管理（`%APPDATA%\AsteroidEngine\themes\*.yaml` の列挙・読み込み・保存・削除）。
- **プリセット・リセット・フォールバックの挙動仕様:**
  - **プリセット切替:** 組み込みプリセット切替時は**スタイル（色・角丸・余白）のみを切り替え、ユーザーのフォント設定（`font`）は維持**する（`Engine Default` のみ `Reset to Default` でフォントも含めて完全初期化する）。カスタムプリセットは `font` も YAML に含めて保存・復元する。
  - **`Reset to Default`:** **作業中の状態（`m_WorkingTheme`）のみ**を `Engine Default`（同梱フォント 16px・スケール 1.0 を含む）に戻す。保存済みファイル（`ui_theme.yaml`）は上書きしないため、気が変わったら `Revert` で保存済み状態に戻せる。
  - **起動時フォントフォールバック:** 指定フォントの読み込みに失敗した場合、描画用フォントのみフォールバック（同梱フォント → ProggyClean）して Warning ログと UI 警告バナーを表示する。**`m_SavedTheme.font` / `m_WorkingTheme.font` の設定値自体は自動書き換えしない**（ユーザーが意図せず `Save` して元のパスを消さないため）。
  - **選択中カスタムプリセットを削除した場合:** ファイルを削除した上で、`m_WorkingTheme.activePresetName` を `"Custom"` に変更し、現在の作業スタイルは維持する。
- **フォントの遅延適用（フレーム境界処理）とサイズ即時変更:**
  - `ApplyWorkingStyleImmediate()`: `UiStyleParams` の各フィールド、`font.fontSizePx`（→ `style.FontSizeBase`）、`font.uiScale`（→ `style.FontScaleMain`）を `ImGui::GetStyle()` へ即時反映する。
  - **フォントサイズ変更（B5 対応）:** Dear ImGui 1.92 の動的フォントにより、サイズ変更は `AddFontFromFileTTF` / アトラス再構築を行わず、`style.FontSizeBase = font.fontSizePx` の即時更新のみで反映する（スライダードラッグ中でも高負荷・ちらつきが発生しない）。
  - **フォントソース／パス変更時のみ再読込:** `RequestFontReload()` は `source` または `fontPath` が変わった場合のみ呼び出し、フラグを立てる。
  - `ProcessPendingFontReload()`: `ImGuiController::BeginFrame()` の先頭（`ImGui_ImplDX12_NewFrame()` / `ImGui::NewFrame()` より前）から呼び出し、新フォントの `AddFontFromFileTTF`（`.ttc` は `cfg.FontNo = 0`）・`io.FontDefault` 差し替え・旧カスタム `ImFont*` の `io.Fonts->RemoveFont()` を行う。
- **システムフォント列挙:**
  - `SHGetKnownFolderPath(FOLDERID_Fonts)` および `%LOCALAPPDATA%\Microsoft\Windows\Fonts` を走査し、拡張子 `.ttf` / `.otf` / `.ttc` のファイルを列挙する。
  - 表示名は「ファイル名（拡張子なし）+ 拡張子」（例: `BIZ-UDGothicR (ttc)`）とし、大文字小文字を無視した昇順でソートしてキャッシュする。シンボル系フォント等を選んだ場合は UI 上で別フォントへ戻せる（または `Reset to Default` / `Revert` で即時復帰可能）。

#### 4. `GUIController::Window::StyleEditorWindowController`
配置: `Editor/GUIController/StyleEditorWindowController.h` / `.cpp`
継承: `DefaultWindowController`（コンストラクタで `m_WindowName = "Style Customizer"`、`m_IsActive = false`）

依存注入とフォーカス制御:
- `void Setup(Editor::UiThemeManager* themeManager, HWND ownerWindow);` を用意し、`EditorApp::Initialize()` 内で `WindowManager::Initialize()` 後に `FindWindow<StyleEditorWindowController>()->Setup(&m_UiThemeManager, m_WindowHandle)` を呼ぶ。
- `void RequestFocus();` を用意し、メニューバーから開いた際に `m_PendingFocus = true` を立て、`DrawSystem()` / `Draw()` 内で `ImGui::SetWindowFocus(GetWindowLabel().c_str())` を実行する（`ImGuiWindowController` 既存 API を変更しない）。

UI 構成:
- **上部アクションバー（常時表示）:**
  - プリセット選択コンボボックス（組み込みプリセット + カスタムプリセット）
  - `Save` ボタン（未保存変更がある場合は `*` インジケータ付きで強調表示）
  - `Revert` ボタン（`IsDirty()` が true のとき有効、保存済み状態へ戻す）
  - `Reset to Default` ボタン（作業状態を `Engine Default` へ戻す）
  - カスタムプリセット保存欄（プリセット名入力 + `Save As Preset` ボタン、カスタムプリセット選択時は `Delete Preset` ボタン＋確認ポップアップ）
  - フォントフォールバック警告バナー（起動時または切替時にフォント読込失敗があった場合に表示）
- **タブ 1: `Basic`（基本）**
  - **Font セクション:**
    - ソース切替（Bundled Default / ImGui Builtin / System Font / Custom File）
    - System Font 選択時の検索フィルタ付きドロップダウン + `Refresh` ボタン
    - Custom File 選択時のパス表示 + `Browse...` ボタン（`OpenFileDialog` で `*.ttf;*.otf;*.ttc` を選択）
    - Font Size スライダー（`10.0` ～ `36.0` px、即時 `FontSizeBase` 更新）
    - UI Scale スライダー（`0.75` ～ `2.0`、`FontScaleMain` 更新）
    - 日本語・英数字のリアルタイムプレビュー文字列（`The quick brown fox 0123456789 / 日本語フォント表示テスト`）
  - **Rounding（角丸）セクション:**
    - `WindowRounding`（※ツールチップ: 「マルチビューポートでメインウィンドウ外へ切り出したサブウィンドウは OS ウィンドウ形状の制約により角丸が反映されない場合があります」）
    - `ChildRounding`, `FrameRounding`, `PopupRounding`, `ScrollbarRounding`, `GrabRounding`, `TabRounding`
  - **Spacing & Border（余白・枠線）セクション:**
    - `WindowPadding`, `FramePadding`, `ItemSpacing`, `ItemInnerSpacing`, `WindowBorderSize`, `FrameBorderSize`
  - **Main Colors（主要カラー）セクション:**
    - 代表色（`WindowBg` ※サブビューポート時の不透明度に関するツールチップ補足付き、`ChildBg`, `PopupBg`, `Text`, `TextDisabled`, `Border`, `FrameBg`, `FrameBgHovered`, `FrameBgActive`, `TitleBg`, `TitleBgActive`, `Button`, `ButtonHovered`, `ButtonActive`, `Header`, `HeaderHovered`, `HeaderActive`, `Tab`, `TabHovered`, `TabSelected`, `CheckMark`, `SliderGrab`, `DockingPreview`）をカラーピッカー（`ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf`）で編集。
- **タブ 2: `Advanced`（詳細）**
  - **All Style Vars:** 上記「テーマ対象スタイルフィールド」の全項目をセクション（Main / Borders / Rounding / Widgets / Tabs / Tables / Misc）に分けて編集。
  - **All Colors:** 検索フィルタ（`ImGuiTextFilter`）付きで全 `ImGuiCol_COUNT` 色を一覧表示・編集。各行に「保存済み値に戻す」ボタンを配置。
- **全パラメータ ホバーツールチップ:** 上部アクションバー・Font セクション・全 Style Vars（53 項目）・全カラー（`ImGuiCol_COUNT` 62 色）・各色 Revert ボタンにマウスホバーで折り返し付きの日本語説明ツールチップを表示する（無効化中のコントロールでも表示可能）。

---

### 処理フロー・初期化順・接続設計

1. **起動時（`EditorApp::Initialize` — `EditorApp.cpp:62-66` 周辺）:**
   1. `m_ImGuiController.Initialize(hWnd);`
   2. `m_UiThemeManager.Initialize();`
      - `%APPDATA%\AsteroidEngine\ui_theme.yaml` を読み込み（未存在時は `Engine Default`）。
      - `ApplyWorkingStyleImmediate()` で `ImGui::GetStyle()` へ適用。
      - `ProcessPendingFontReload()` で初回フォントロードを実行（`ImGui::NewFrame()` 前なので即時ロード可能）。
   3. `m_ImGuiController.SetThemeManager(&m_UiThemeManager);`
   4. `m_WindowManager.Initialize();`
   5. `if (auto* w = m_WindowManager.FindWindow<StyleEditorWindowController>()) { w->Setup(&m_UiThemeManager, m_WindowHandle); }`
   - この時点で `ProjectHub` 画面にもテーマと日本語フォントが適用される。

2. **通常フレーム更新（`ImGuiController::BeginFrame` → `Draw`）:**
   - `ImGuiController::BeginFrame()` の先頭（`ImGui_ImplDX12_NewFrame()` より前）で `if (m_ThemeManager) { m_ThemeManager->ProcessPendingFontReload(); }` を呼ぶ。
   - 描画中に色・角丸・余白・サイズ・UI スケールが変更された場合は `ApplyWorkingStyleImmediate()` で即時反映。
   - フォントソース・パスが変更された場合は `RequestFontReload()` で次フレーム先頭へ予約。

3. **メニューバーからの開閉（`Main.cpp` → `EditorApp`）:**
   - `Editor/Resource/resource.h` に `ID_WINDOW_STYLECUSTOMIZER`（`40010`、`_APS_NEXT_COMMAND_VALUE` を `40011` に更新）を追加。
   - `Editor/Resource/Resource.rc` の `Window` ポップアップメニューに `MENUITEM "Style Customizer", ID_WINDOW_STYLECUSTOMIZER` を追加。
   - `Editor/Main.cpp` の `EngineMenuBarCommand()` に `case ID_WINDOW_STYLECUSTOMIZER:` を追加し、`g_EditorApp->MenuBarCommand(wParam)` へ転送。
   - `EditorApp::UpdateMenuState()` で `ID_WINDOW_STYLECUSTOMIZER` を `AppMode::Editor` 時のみ有効化。
   - `EditorApp::MenuBarCommand()` で `StyleEditorWindowController` の `*GetIsActive()` をトグルし、開いた場合は `RequestFocus()` を呼ぶ。

---

### エッジケース・異常系・安全策
1. **フォントファイル欠損・破損・読み込み失敗:**
   - `AddFontFromFileTTF` が `nullptr` を返した場合、またはファイル未存在時は `Editor/Resource/Fonts/BIZUDGothic-Regular.ttf` → `io.Fonts->AddFontDefault()` の順にフォールバックし、`EngineCore::Log::Write(Warning, ...)` と UI 警告バナーを出力する。
2. **UI 操作不能設定への安全策（R5 対応）:**
   - `Alpha` の下限を `0.2f` にクランプする。
   - `Save` 時に `Colors[ImGuiCol_Text].w < 0.2f` の場合は確認警告を表示（または `0.2f` 以上へクランプ）し、文字が完全不可視のまま保存される事故を防ぐ。
   - **緊急復旧手段:** 起動時に `Left Shift + Left Ctrl` を押し続けている場合、または `%APPDATA%\AsteroidEngine\ui_theme.yaml` を削除した場合に `Engine Default` で起動できる仕様とし、起動ログにテーマファイルパスを出力する。
3. **YAML 破損・未知のキー・異常値:**
   - `yaml-cpp` の例外を `try-catch` で捕捉し、破損時は `Engine Default` へフォールバックして Error ログを出力する。
   - すべての数値フィールドは `std::isfinite()` チェックとテーブル定義のクランプ範囲で保護する。
4. **カスタムプリセット名の検証（R2 対応）:**
   - `Editor::FileOperations::ValidateFileName(name, &err)` を呼び出して空文字・禁止文字・予約デバイス名（拡張子付き `CON.txt` 含む）を拒否する。
   - 追加ルールとして、組み込みプリセット名（`Engine Default`, `ImGui Dark`, `ImGui Light`, `ImGui Classic`）および `"Custom"` との**大文字小文字を無視した一致**を拒否する。
   - 削除・読込時は `FileOperations::IsPathUnderDirectory()` で `themes/` ディレクトリ配下であることを検証する。
5. **同梱フォントのライセンスと著作権表示:**
   - `Editor/Resource/Fonts/OFL.txt` に SIL Open Font License 全文および著作権表示を同梱する。

---

## 3. 変更対象ファイルと実装ステップ

プロジェクトのファイル分担:
- `Editor/Editor.vcxproj`（静的ライブラリ）: `GUIController/*`, `Utility/*`, `Project/*`
- `Editor/AsteroidEditor.vcxproj`（実行ファイル）: `Main.cpp`, `EditorApp.h/.cpp`, `Resource/resource.h`, `Resource/Resource.rc`

実装ステップ:
1. `Editor/Resource/Fonts/BIZUDGothic-Regular.ttf` / `BIZUDGothic-Bold.ttf` および `Editor/Resource/Fonts/OFL.txt`（新規配置）
   - SIL OFL の静的 Regular / Bold 日本語フォントとライセンス文書を配置する。
2. `Editor/Utility/FileOperations.h` / `Editor/Utility/FileOperations.cpp` および `Editor/Project/ProjectManager.cpp`
   - `ProjectManager.cpp` 内の原子的書き込みヘルパー `WriteTextFileUtf8` を `Editor::FileOperations::WriteTextFileUtf8`（`parent_path()` の `create_directories` を含む）へ共通化し、`ProjectManager` からもそれを呼ぶように整理する。
3. `Editor/GUIController/UiThemeManager.h` / `Editor/GUIController/UiThemeManager.cpp`（新規）
   - `UiStyleParams`, `FontSettings`, `UiThemeData`, `UiThemeManager` を実装。
4. `Editor/GUIController/StyleEditorWindowController.h` / `Editor/GUIController/StyleEditorWindowController.cpp`（新規）
   - 2層タブ構成（`Basic` / `Advanced`）のカスタマイズ UI を実装。
5. `Editor/GUIController/ImGuiController.h` / `Editor/GUIController/ImGuiController.cpp`
   - `SetThemeManager(Editor::UiThemeManager*)` を追加し、`BeginFrame()` 先頭で `ProcessPendingFontReload()` を呼ぶ。`Initialize()` 内の `ViewportsEnable` 時強制上書きを削除（`Engine Default` プリセットへ移行）。
6. `Editor/GUIController/WindowManager.cpp`
   - `WindowManager::Initialize()` で `NewWindow<StyleEditorWindowController>()` を登録する。
7. `Editor/Resource/resource.h` / `Editor/Resource/Resource.rc` / `Editor/Main.cpp`
   - `ID_WINDOW_STYLECUSTOMIZER` を定義し、`Window > Style Customizer` メニュー項目と `EngineMenuBarCommand` の転送 `case` を追加する。
8. `Editor/EditorApp.h` / `Editor/EditorApp.cpp`
   - `m_UiThemeManager` を所有し、`Initialize()` で初期化・接続、`UpdateMenuState()` / `MenuBarCommand()` に `ID_WINDOW_STYLECUSTOMIZER` を追加する。
9. `Editor/Editor.vcxproj` / `Editor/Editor.vcxproj.filters`
   - 新規追加した `UiThemeManager.h/.cpp` と `StyleEditorWindowController.h/.cpp` を登録する（`AsteroidEditor.vcxproj` 側は既存ファイルの変更のみのため追加登録不要）。
   - あわせて `StyleEditorWindowController.cpp` 等の UTF-8 日本語リテラルを正しく扱うため、`Editor/Editor.vcxproj` の Debug|x64 / Release|x64 の `<AdditionalOptions>` に `/utf-8` を追加する。

---

## 4. 検証計画・確認記録

### 実施済み確認（2026-12-06〜2026-12-07 ワークツリー `.claude/worktrees/imgui-style-customizer`）
- **静的確認（完了）:**
  - `Editor/Resource/Resource.rc` の UTF-16 LE BOM（`FF FE`）保持を確認。
  - `Editor/Resource/Fonts/BIZUDGothic-Regular.ttf`（4,667,380 bytes / TrueType ヘッダ `00 01 00 00`）および `OFL.txt` の配置を確認。
  - `ImGuiStyle` 内部管理フィールドの非破壊、`TableAngledHeadersAngle` の度→ラジアン変換、フォント事前チェック＋`ImFontFlags_NoLoadError`、`RemoveFont` 前の `io.FontDefault` 差し替え、`NewFrame` 前の `ProcessPendingFontReload()` 実行、プリセット名検証、NaN/Inf/範囲クランプ、UTF-8 パス変換、`.clang-format` 適用を確認。
- **ビルド確認（完了・VS 18 `vcvars64.bat` + MSBuild）:**
  - `Editor/Editor.vcxproj`（Debug x64）: エラー 0・警告 0
  - `Editor/AsteroidEditor.vcxproj`（Debug x64）: エラー 0・警告 0
  - `Editor/AsteroidEditor.vcxproj`（Release x64）: エラー 0・警告 0
- **Claude Code コードレビュー（完了・LGTM 判定）:**
  - Round 1・2 の指摘に加え、再実行時の指摘（`StyleEditorWindowController.h/.cpp` の `.clang-format` 適用・80 桁整形・`Save As Preset` 上書き確認モーダル、日本語ツールチップ文言、`SaveWorkingTheme`/`SaveWorkingAsCustomPreset` での空フォントパス保存拒否、仕様書 §3 ステップ 9 更新）をすべて修正し、Debug/Release 再ビルド（エラー 0・警告 0）後に **LGTM** 判定を取得（任意対応の軽微メモ：`Common.props` と `Editor.vcxproj` の `/utf-8` 重複、`Save As Preset` 後の `IsDirty()` 状態）。
- **実機・画面・動作確認（完了・2026-12-07 ユーザー確認済み）:**
  - ユーザーによる実機起動・画面・操作確認で問題なく動作することを確認（本機能による HLSL シェーダー変更なし）。

### 検証計画（詳細）

- **静的確認:**
  - `.clang-format` 準拠、警告なし、UTF-8 パス変換（`FileOperations::PathFromUtf8` / `PathToUtf8`）の統一確認。
  - `ImGui::NewFrame()` 中にフォントアトラスを変更していないこと、`RemoveFont` 前に `io.FontDefault` を差し替えていることを確認。
  - `ImGuiStyle` の ImGui 管理フィールド（`FontSizeBase`, `FontScaleDpi`, `_MainScale`, `_NextFrameFontSizeBase`）がスタイル適用時に破壊されないことを確認。
  - 異常入力チェック項目（コードレビュー・手動テスト対象）:
    - プリセット名: `""`, `"   "`, `"."`, `".."`, `"a/b"`, `"CON"`, `"con.yaml"`, `"engine default"`, `"Custom"` が拒否されること。
    - YAML 異常値: `size_px: -5` / `999` / `.nan`、`ui_scale: 0` / `10`、`alpha: 0.0`、`colors.Text: [1,1,1,-2]` が安全にクランプ・既定値化されること。
    - YAML 部分欠損: `colors` に 1 色だけ記載した場合、残りの色がベースプリセット値で補完されること。
- **ビルド確認:**
  - `Editor/Editor.vcxproj` および `Editor/AsteroidEditor.vcxproj`（`PlatformToolset: v145`、x64 Debug / Release）が Visual Studio 環境でエラーなくビルドできること。
- **実行・画面確認:**
  - 初回起動時に同梱日本語フォント（`BIZUDGothic-Regular.ttf`）と `Engine Default` が適用され、`ProjectHub` とエディタ画面の両方で日本語が文字化けなく表示されること。また、同梱フォントを一時リネームした状態で起動した際に警告ログ＋フォールバックが機能すること。
  - `Window > Style Customizer`（`Main.cpp` → `EditorApp` 経由）および `WindowManager` チェックボックスからウィンドウを開閉でき、メニューから開いた際にフォーカスが移ること（初期状態は閉じていること）。
  - `Basic` / `Advanced` タブで色・角丸・余白を変更するとライブプレビュー反映され、`Revert` で元に戻り、`Save` 後にアプリ再起動しても設定が維持されること。
  - フォントサイズスライダーを連続ドラッグしてもクラッシュや異常なフレーム落ち・ちらつきが出ないこと。
  - Windows システムフォント選択、ファイルダイアログからの任意 `.ttf`/`.otf`/`.ttc` 選択、日本語を含むパス（日本語ユーザー名の `%APPDATA%` や日本語ファイル名のフォント）での保存・読込が動作すること。
  - 組み込みプリセット切替（フォント設定が維持されること）、カスタムプリセットの名前付き保存・再読込・削除（削除後に起動してもクラッシュしないこと）が動作すること。
  - `Text` のアルファを極端に下げた場合の保存時保護、および `ui_theme.yaml` 削除／起動時 `Left Shift + Left Ctrl` による既定テーマ復旧が動作すること。
  - マルチビューポートでメインウィンドウ外へ切り出したサブウィンドウが、`Engine Default` で半透明化（回帰）せず不透明で表示されること。

---

## 5. 変更履歴・レビュー記録
- 2026-12-06: 初版作成（ドラフト）
- 2026-12-06: Claude Code 仕様レビュー反映（B1〜B5・R1〜R10・確認事項 1〜7・検証計画の補強を反映）
  - B1: `Editor/Main.cpp` の `EngineMenuBarCommand` への転送追加を §2・§3 に明記
  - B2: 同梱フォントを `BIZUDGothic-Regular.ttf`（静的 Regular）とし、`ResourcePath::GetEngineRoot()` + `Editor/Resource/Fonts/` でのパス解決と Repository モード前提を明記
  - B3: `ImGuiStyle` 丸ごとコピーを廃止し、`UiStyleParams` の明示フィールド一覧（適用・比較・YAML 対象）と対象外フィールドを定義
  - B4: `Engine Default` の既定値を現行実装と完全一致（`WindowPadding=(1,1)`, `ItemSpacing=(8,8)`, `WindowRounding=0`, `WindowBg.w=1`）で固定
  - B5: フォントサイズ変更を `style.FontSizeBase` の即時反映に変更し、フォント再読込はソース／パス変更時のみに限定
  - R1〜R10 / 確認事項: `FileOperations::WriteTextFileUtf8` 共通化、`ValidateFileName` 再利用、YAML 全項目・クランプ範囲定義、プリセット／リセット／フォールバックの意味明確化、UI 操作不能防止策（`Alpha` 下限・`Text` アルファ保護・起動時セーフモード）、`FOLDERID_Fonts`＋ユーザーフォント列挙、`SetThemeManager` / `Setup` 依存注入、`Editor.vcxproj` と `AsteroidEditor.vcxproj` の責務分離、`ImFileOpen`/`FilePicker`/`stb_truetype(.otf)` の実コード確認結果を追記
- 2026-12-06: ワークツリー `.claude/worktrees/imgui-style-customizer` にて実装完了（フォント同梱・`FileOperations::WriteTextFileUtf8` 共通化・`UiThemeManager`・`StyleEditorWindowController`・`EditorApp`/`ImGuiController`/`WindowManager`/メニュー/プロジェクトファイル結線）
- 2026-12-06: 静的確認・Debug/Release ビルド・Claude Code レビュー Round 1・2 の指摘修正と再ビルド完了（0 errors / 0 warnings）。Round 3 LGTM 再実行は Claude Code セッション上限（22:30 JST リセット）のため保留。
- 2026-12-07: Claude Code レビュー再実行にて出た指摘（`.clang-format`・80 桁整形、`Save As Preset` 上書き確認モーダル、日本語ツールチップ文言、`SystemFont`/`CustomFile` 空パス時の保存拒否、仕様書 §3 追記）を修正・Debug/Release 再ビルド（0 errors / 0 warnings）し、Claude Code 最終コードレビューで **LGTM** 判定を取得。
- 2026-12-07: ユーザーによる実機・画面動作確認完了。進捗を「実装確認済み」へ更新。
- 2026-12-07: ユーザー要望により、Style Customizer の全パラメータ（アクションバー・Font・全 53 Style Vars・全 62 カラー・Revert ボタン）にホバー説明ツールチップを追加。
- 2026-12-07: 案 4（DirectWrite によるシステムフォントファミリ＋ウェイト列挙＆`.ttc` の `face_index` 指定、および `BIZUDGothic-Bold.ttf` 同梱による Bundled Default の Regular/Bold 切替）を実装。
