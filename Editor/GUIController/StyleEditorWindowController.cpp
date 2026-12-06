#include "StyleEditorWindowController.h"

#include <algorithm>
#include <cctype>
#include <string>

#include "Editor/Utility/FilePicker.h"
#include "UiThemeManager.h"

namespace GUIController::Window {

namespace {

void DrawHelpTooltip(const char *tooltip) {
    if (!tooltip || tooltip[0] == '\0') {
        return;
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort |
                             ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 28.0f);
        ImGui::TextUnformatted(tooltip);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

namespace Tooltips {

// Top action bar
constexpr const char *kPreset =
    "組み込みプリセットまたは保存済みカスタムプリセットを切り替えます。\n"
    "組み込みプリセット切替時はフォント設定を維持します。";
constexpr const char *kSave =
    "現在のテーマ設定を ui_theme.yaml に保存し、次回起動時にも反映します。";
constexpr const char *kRevert =
    "未保存の変更を破棄し、最後に保存した状態へ戻します。";
constexpr const char *kResetToDefault =
    "作業中のテーマとフォント設定を Engine Default に戻します。\n"
    "（Save するまでファイルは上書きされません）";
constexpr const char *kNewPresetName =
    "カスタムプリセットとして保存する名前を入力します。\n"
    "（組み込み名やファイル禁止文字は使用できません）";
constexpr const char *kSaveAsPreset =
    "現在のスタイルとフォント設定を名前付きカスタムプリセットとして保存します"
    "。";
constexpr const char *kDeletePreset =
    "現在選択中のカスタムプリセットファイルを削除します。\n"
    "（作業中のスタイルは維持されます）";

// Font section
constexpr const char *kFontSource =
    "UI に使用するフォントの取得元を選択します。\n"
    "（同梱日本語フォント / ImGui 内蔵 / システムフォント / 任意ファイル）";
constexpr const char *kSystemFont =
    "Windows のシステム・ユーザーフォント一覧から使用するフォントを選択します"
    "。";
constexpr const char *kFontFamily =
    "Windows にインストールされているフォントファミリを選択します。";
constexpr const char *kFontWeight =
    "選択中フォントの太さ（ウェイト）を選択します。\n"
    "対応するウェイトはフォントごとに異なります。";
constexpr const char *kRefreshFonts =
    "Windows のフォントフォルダを再スキャンして一覧を更新します。";
constexpr const char *kBrowseFont =
    "ファイルダイアログから任意の .ttf / .otf / .ttc "
    "フォントファイルを選択します。";
constexpr const char *kFontSize =
    "基準フォントサイズ（px）を設定します。即時に反映されます。";
constexpr const char *kUiScale =
    "UI 全体の表示倍率（FontScaleMain）を調整します。";

// Style Vars (53 items)
constexpr const char *kWindowPadding =
    "ウィンドウの外枠と内部コンテンツの間の余白（X, Y）。";
constexpr const char *kFramePadding =
    "ボタンや入力欄、スライダーなど枠付きウィジェット内側の余白（X, Y）。";
constexpr const char *kItemSpacing =
    "隣り合うウィジェットや行同士の間隔（X, Y）。";
constexpr const char *kItemInnerSpacing =
    "スライダーとラベルなど、複合ウィジェット内部の要素間隔（X, Y）。";
constexpr const char *kTouchExtraPadding =
    "操作しやすいようにウィジェットの当たり判定を拡張する余白（X, Y）。";
constexpr const char *kIndentSpacing =
    "ツリーノード等を展開した際の1段あたりのインデント幅。";
constexpr const char *kScrollbarSize =
    "縦スクロールバーの幅・横スクロールバーの高さ。";
constexpr const char *kScrollbarPadding =
    "スクロールバーの枠とつまみ（グラブ）の間の余白。";
constexpr const char *kGrabMinSize =
    "スライダーやスクロールバーのつまみの最小サイズ。";

constexpr const char *kWindowBorderSize =
    "通常ウィンドウ外枠の線幅（0 で枠線なし）。";
constexpr const char *kWindowBorderHoverPadding =
    "ウィンドウ枠でリサイズ判定が反応するホバー余白幅。";
constexpr const char *kChildBorderSize =
    "子ウィンドウ（BeginChild）外枠の線幅。";
constexpr const char *kPopupBorderSize =
    "ポップアップ・メニュー・ツールチップ外枠の線幅。";
constexpr const char *kFrameBorderSize =
    "ボタンや入力欄など枠付きウィジェットの線幅。";
constexpr const char *kImageBorderSize = "Image ウィジェット外枠の線幅。";
constexpr const char *kSeparatorSize = "Separator（区切り線）の太さ。";
constexpr const char *kSeparatorTextBorderSize =
    "見出し付き区切り線（SeparatorText）の線幅。";

constexpr const char *kWindowRounding =
    "ウィンドウ四隅の角丸半径（0 で直角）。\n"
    "マルチビューポートでメインウィンドウ外へ切り出したサブウィンドウは\n"
    "OS ウィンドウ形状の制約により角丸が反映されない場合があります。";
constexpr const char *kChildRounding = "子ウィンドウ四隅の角丸半径。";
constexpr const char *kFrameRounding =
    "ボタン・入力欄・スライダーなど枠付きウィジェットの角丸半径。";
constexpr const char *kPopupRounding =
    "ポップアップ・コンボ・ツールチップの角丸半径。";
constexpr const char *kScrollbarRounding =
    "スクロールバーおよびつまみの角丸半径。";
constexpr const char *kGrabRounding = "スライダーつまみの角丸半径。";
constexpr const char *kImageRounding = "Image ウィジェットの角丸半径。";
constexpr const char *kTabRounding = "タブ上側コーナーの角丸半径。";

constexpr const char *kWindowTitleAlign =
    "ウィンドウタイトル文字列の配置位置（0=左/上、0.5=中央、1=右/下）。";
constexpr const char *kWindowMenuButtonPosition =
    "タイトルバーの折りたたみ／ドッキングメニューボタンの位置（なし / 左 / "
    "右）。";
constexpr const char *kColorButtonPosition =
    "カラーピッカー行における色見本ボタンの位置（左 / 右）。";
constexpr const char *kButtonTextAlign =
    "ボタン内のテキスト配置位置（0=左/上、0.5=中央、1=右/下）。";
constexpr const char *kSelectableTextAlign =
    "Selectable 項目のテキスト配置位置（0=左/上、0.5=中央、1=右/下）。";
constexpr const char *kSeparatorTextAlign =
    "見出し付き区切り線（SeparatorText）のテキスト配置位置。";
constexpr const char *kSeparatorTextPadding =
    "見出し付き区切り線の端からのオフセットと上下余白（X, Y）。";
constexpr const char *kLogSliderDeadzone =
    "対数スライダーで 0 付近を操作しやすくするデッドゾーン幅（px）。";

constexpr const char *kTabBorderSize = "各タブの枠線幅。";
constexpr const char *kTabBarBorderSize = "タブバー下端の区切り線の太さ。";
constexpr const char *kTabBarOverlineSize =
    "選択中タブ上端に表示される強調ラインの太さ。";

constexpr const char *kCellPadding = "テーブル各セルの内側余白（X, Y）。";
constexpr const char *kColumnsMinSpacing = "カラム同士の最小間隔。";
constexpr const char *kTableAngledHeadersAngle =
    "テーブル斜めヘッダーの傾き角度（-50〜+50 度）。";
constexpr const char *kTableAngledHeadersTextAlign =
    "テーブル斜めヘッダー内のテキスト配置位置。";

constexpr const char *kAlpha =
    "UI 全体に掛かる基本不透明度（操作不能防止のため下限 0.20）。";
constexpr const char *kDisabledAlpha =
    "無効化（BeginDisabled）中のウィジェットに追加で掛かる不透明度倍率。";
constexpr const char *kWindowMinSize =
    "ウィンドウをリサイズできる最小サイズ（幅, 高さ）。";
constexpr const char *kDisplayWindowPadding =
    "通常ウィンドウを画面端へ移動した際に画面内へ残す最小マージン。";
constexpr const char *kDisplaySafeAreaPadding =
    "メニューやポップアップ等が画面端に切れ込まないための安全余白。";
constexpr const char *kDockingNodeHasCloseButton =
    "ドッキングノードにタブ一括クローズボタンを表示するか。";
constexpr const char *kDockingSeparatorSize =
    "ドッキングされたウィンドウ同士の境界（リサイズバー）の幅。";
constexpr const char *kMouseCursorScale =
    "ソフトウェア描画マウスカーソルの倍率。";
constexpr const char *kAntiAliasedLines =
    "線や枠線のアンチエイリアスを有効にするか。";
constexpr const char *kAntiAliasedLinesUseTex =
    "テクスチャを用いた高品質な線アンチエイリアスを有効にするか。";
constexpr const char *kAntiAliasedFill =
    "角丸矩形や円など塗りつぶし図形のアンチエイリアスを有効にするか。";
constexpr const char *kCurveTessellationTol =
    "ベジェ曲線の分割許容誤差（小さいほど滑らか、大きいほど軽量）。";
constexpr const char *kCircleTessellationMaxError =
    "円や角丸の分割最大誤差（px、小さいほど滑らか）。";

constexpr const char *kColorRevert = "この色の変更を保存済みの値に戻します。";

} // namespace Tooltips

const char *GetStyleColorTooltip(int colorIndex) {
    switch (colorIndex) {
    case ImGuiCol_Text:
        return "標準テキストの文字色。";
    case ImGuiCol_TextDisabled:
        return "無効状態や補助説明テキストの文字色。";
    case ImGuiCol_WindowBg:
        return "通常ウィンドウの背景色。\n"
               "マルチビューポートでメインウィンドウ外へ切り出したサブウィンド"
               "ウは\n"
               "プラットフォームやビューポート設定により不透明で描画される場合"
               "があります。";
    case ImGuiCol_ChildBg:
        return "子ウィンドウ（BeginChild）の背景色。";
    case ImGuiCol_PopupBg:
        return "ポップアップ・コンボ・メニュー・ツールチップの背景色。";
    case ImGuiCol_Border:
        return "ウィンドウやウィジェット外枠の線色。";
    case ImGuiCol_BorderShadow:
        return "枠線の外側に描画される影の色。";
    case ImGuiCol_FrameBg:
        return "入力欄・チェックボックス・スライダー等の通常時背景色。";
    case ImGuiCol_FrameBgHovered:
        return "入力欄・スライダー等のホバー時背景色。";
    case ImGuiCol_FrameBgActive:
        return "入力欄・スライダー等の操作・入力中背景色。";
    case ImGuiCol_TitleBg:
        return "非フォーカス時ウィンドウのタイトルバー背景色。";
    case ImGuiCol_TitleBgActive:
        return "フォーカス中ウィンドウのタイトルバー背景色。";
    case ImGuiCol_TitleBgCollapsed:
        return "折りたたみ状態ウィンドウのタイトルバー背景色。";
    case ImGuiCol_MenuBarBg:
        return "メニューバー背景色。";
    case ImGuiCol_ScrollbarBg:
        return "スクロールバー領域の背景色。";
    case ImGuiCol_ScrollbarGrab:
        return "スクロールバーつまみの通常色。";
    case ImGuiCol_ScrollbarGrabHovered:
        return "スクロールバーつまみのホバー時色。";
    case ImGuiCol_ScrollbarGrabActive:
        return "スクロールバーつまみのドラッグ中色。";
    case ImGuiCol_CheckMark:
        return "チェックボックスのチェックマークやラジオボタンの印の色。";
    case ImGuiCol_SliderGrab:
        return "スライダーつまみの通常色。";
    case ImGuiCol_SliderGrabActive:
        return "スライダーつまみのドラッグ中色。";
    case ImGuiCol_Button:
        return "ボタンの通常時背景色。";
    case ImGuiCol_ButtonHovered:
        return "ボタンのホバー時背景色。";
    case ImGuiCol_ButtonActive:
        return "ボタン押下時の背景色。";
    case ImGuiCol_Header:
        return "CollapsingHeader / TreeNode / Selectable / MenuItem "
               "の通常背景色。";
    case ImGuiCol_HeaderHovered:
        return "Header 系要素のホバー時背景色。";
    case ImGuiCol_HeaderActive:
        return "Header 系要素のクリック・選択中背景色。";
    case ImGuiCol_Separator:
        return "区切り線（Separator）の通常色。";
    case ImGuiCol_SeparatorHovered:
        return "操作可能な区切り線（スプリッター等）のホバー時色。";
    case ImGuiCol_SeparatorActive:
        return "操作可能な区切り線のドラッグ中色。";
    case ImGuiCol_ResizeGrip:
        return "ウィンドウ右下などのリサイズグリップ通常色。";
    case ImGuiCol_ResizeGripHovered:
        return "リサイズグリップのホバー時色。";
    case ImGuiCol_ResizeGripActive:
        return "リサイズグリップのドラッグ中色。";
    case ImGuiCol_InputTextCursor:
        return "テキスト入力欄（InputText）のキャレット（カーソル）色。";
    case ImGuiCol_TabHovered:
        return "タブのホバー時背景色。";
    case ImGuiCol_Tab:
        return "フォーカス中タブバーにおける非選択タブの背景色。";
    case ImGuiCol_TabSelected:
        return "フォーカス中タブバーにおける選択中タブの背景色。";
    case ImGuiCol_TabSelectedOverline:
        return "フォーカス中タブバーにおける選択中タブ上端の強調ライン色。";
    case ImGuiCol_TabDimmed:
        return "非フォーカスタブバーにおける非選択タブの背景色。";
    case ImGuiCol_TabDimmedSelected:
        return "非フォーカスタブバーにおける選択中タブの背景色。";
    case ImGuiCol_TabDimmedSelectedOverline:
        return "非フォーカスタブバーにおける選択中タブ上端の強調ライン色。";
    case ImGuiCol_DockingPreview:
        return "ウィンドウをドッキングしようとした際のドロップ先プレビュー色"
               "。";
    case ImGuiCol_DockingEmptyBg:
        return "空のドッキングノード（背景透過しない領域）の背景色。";
    case ImGuiCol_PlotLines:
        return "折れ線グラフ（PlotLines）の線色。";
    case ImGuiCol_PlotLinesHovered:
        return "折れ線グラフのホバー時ハイライト色。";
    case ImGuiCol_PlotHistogram:
        return "棒グラフ（PlotHistogram）の塗りつぶし色。";
    case ImGuiCol_PlotHistogramHovered:
        return "棒グラフのホバー時ハイライト色。";
    case ImGuiCol_TableHeaderBg:
        return "テーブルヘッダー行の背景色。";
    case ImGuiCol_TableBorderStrong:
        return "テーブルの外枠およびヘッダー境界線の色。";
    case ImGuiCol_TableBorderLight:
        return "テーブル内側のセル境界線の色。";
    case ImGuiCol_TableRowBg:
        return "テーブル偶数行の背景色。";
    case ImGuiCol_TableRowBgAlt:
        return "テーブル奇数行（ストライプ）の背景色。";
    case ImGuiCol_TextLink:
        return "ハイパーリンクテキストの色。";
    case ImGuiCol_TextSelectedBg:
        return "テキスト入力欄などで範囲選択された文字の背景色。";
    case ImGuiCol_TreeLines:
        return "ツリーノードの階層接続線の色。";
    case ImGuiCol_DragDropTarget:
        return "ドラッグ＆ドロップ受け入れ先を示す枠線の色。";
    case ImGuiCol_DragDropTargetBg:
        return "ドラッグ＆ドロップ受け入れ先を示す背景色。";
    case ImGuiCol_UnsavedMarker:
        return "未保存ドキュメントマーク（* 等）の色。";
    case ImGuiCol_NavCursor:
        return "キーボード・ゲームパッド操作時のフォーカスカーソル枠色。";
    case ImGuiCol_NavWindowingHighlight:
        return "Ctrl+Tab ウィンドウ切替時のハイライト枠色。";
    case ImGuiCol_NavWindowingDimBg:
        return "Ctrl+Tab ウィンドウ切替時に背後の画面を暗くする色。";
    case ImGuiCol_ModalWindowDimBg:
        return "モーダルダイアログ表示時に背後の画面を暗くする色。";
    default:
        return nullptr;
    }
}

void DrawWarningBanner(const char *prefix, const std::string &message) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.38f, 0.25f, 0.06f, 0.85f));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.90f, 0.65f, 0.15f, 1.0f));
    ImGui::BeginChild(prefix, ImVec2(0.0f, 0.0f),
                      ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
    ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.40f, 1.0f), "%s", message.c_str());
    ImGui::EndChild();
    ImGui::PopStyleColor(2);
}

bool EqualsIgnoreCase(const std::string &a, const std::string &b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

bool HasCustomPresetIgnoreCase(const Editor::UiThemeManager &manager,
                               const std::string &name) {
    for (const auto &existing : manager.GetCustomPresetNames()) {
        if (EqualsIgnoreCase(existing, name)) {
            return true;
        }
    }
    return false;
}

} // namespace

StyleEditorWindowController::StyleEditorWindowController() {
    m_WindowName = "Style Customizer";
    m_IsActive = false;
}

void StyleEditorWindowController::Setup(Editor::UiThemeManager *themeManager,
                                        HWND ownerWindow) {
    m_ThemeManager = themeManager;
    m_OwnerWindow = ownerWindow;
}

void StyleEditorWindowController::RequestFocus() { m_PendingFocus = true; }

void StyleEditorWindowController::Initialize() {}

void StyleEditorWindowController::Update() {}

void StyleEditorWindowController::Draw() {
    if (!m_ThemeManager) {
        ImGui::TextDisabled("UiThemeManager is not initialized.");
        return;
    }

    DrawTopActionBar();
    ImGui::Separator();

    if (ImGui::BeginTabBar("StyleCustomizerTabs")) {
        if (ImGui::BeginTabItem("Basic")) {
            DrawBasicTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Advanced")) {
            DrawAdvancedTab();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}

void StyleEditorWindowController::AfterDraw() {
    if (m_PendingFocus) {
        m_PendingFocus = false;
        ImGui::SetWindowFocus();
    }
    DefaultWindowController::AfterDraw();
}

void StyleEditorWindowController::Finalize() {}

void StyleEditorWindowController::DrawTopActionBar() {
    auto &working = m_ThemeManager->GetWorkingTheme();
    const bool isDirty = m_ThemeManager->IsDirty();

    // Preset selector combo
    ImGui::SetNextItemWidth(200.0f);
    if (ImGui::BeginCombo("Preset", working.activePresetName.c_str())) {
        const auto &builtins = m_ThemeManager->GetBuiltinPresetNames();
        for (const auto &name : builtins) {
            const bool isSelected = (working.activePresetName == name);
            if (ImGui::Selectable(name.c_str(), isSelected)) {
                std::string err;
                if (!m_ThemeManager->ApplyPreset(name, &err)) {
                    m_PresetErrorMessage = err;
                } else {
                    m_PresetErrorMessage.clear();
                }
            }
            if (isSelected) {
                ImGui::SetItemDefaultFocus();
            }
        }

        const auto &customs = m_ThemeManager->GetCustomPresetNames();
        if (!customs.empty()) {
            ImGui::Separator();
            for (const auto &name : customs) {
                const bool isSelected = (working.activePresetName == name);
                if (ImGui::Selectable(name.c_str(), isSelected)) {
                    std::string err;
                    if (!m_ThemeManager->ApplyPreset(name, &err)) {
                        m_PresetErrorMessage = err;
                    } else {
                        m_PresetErrorMessage.clear();
                    }
                }
                if (isSelected) {
                    ImGui::SetItemDefaultFocus();
                }
            }
        }
        ImGui::EndCombo();
    }
    DrawHelpTooltip(Tooltips::kPreset);

    ImGui::SameLine();

    // Save button (highlighted with '*' when dirty)
    if (isDirty) {
        ImGui::PushStyleColor(ImGuiCol_Button,
                              ImVec4(0.20f, 0.50f, 0.25f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                              ImVec4(0.25f, 0.62f, 0.30f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive,
                              ImVec4(0.18f, 0.45f, 0.22f, 1.0f));
    }
    const char *saveLabel = isDirty ? "Save*" : "Save";
    if (ImGui::Button(saveLabel)) {
        if (working.style.colors[ImGuiCol_Text].w < 0.2f) {
            m_PendingSaveAsPreset = false;
            m_OpenLowTextAlphaModal = true;
        } else {
            std::string err;
            if (!m_ThemeManager->SaveWorkingTheme(&err)) {
                m_PresetErrorMessage = err;
            } else {
                m_PresetErrorMessage.clear();
            }
        }
    }
    if (isDirty) {
        ImGui::PopStyleColor(3);
    }
    DrawHelpTooltip(Tooltips::kSave);

    ImGui::SameLine();
    ImGui::BeginDisabled(!isDirty);
    if (ImGui::Button("Revert")) {
        m_ThemeManager->RevertToSaved();
        m_PresetErrorMessage.clear();
    }
    DrawHelpTooltip(Tooltips::kRevert);
    ImGui::EndDisabled();

    ImGui::SameLine();
    if (ImGui::Button("Reset to Default")) {
        m_ThemeManager->ResetWorkingToEngineDefault();
        m_PresetErrorMessage.clear();
    }
    DrawHelpTooltip(Tooltips::kResetToDefault);

    // Custom preset row
    ImGui::SetNextItemWidth(180.0f);
    ImGui::InputTextWithHint("##NewPresetName", "New preset name...",
                             m_PresetNameBuffer, sizeof(m_PresetNameBuffer));
    DrawHelpTooltip(Tooltips::kNewPresetName);
    ImGui::SameLine();
    if (ImGui::Button("Save As Preset")) {
        if (working.style.colors[ImGuiCol_Text].w < 0.2f) {
            m_PendingSaveAsPreset = true;
            m_OpenLowTextAlphaModal = true;
        } else if (HasCustomPresetIgnoreCase(*m_ThemeManager,
                                             m_PresetNameBuffer)) {
            m_PendingOverwritePresetName = m_PresetNameBuffer;
            m_OpenOverwritePresetModal = true;
        } else {
            std::string err;
            if (!m_ThemeManager->SaveWorkingAsCustomPreset(m_PresetNameBuffer,
                                                           &err)) {
                m_PresetErrorMessage = err;
            } else {
                m_PresetNameBuffer[0] = '\0';
                m_PresetErrorMessage.clear();
            }
        }
    }
    DrawHelpTooltip(Tooltips::kSaveAsPreset);

    const auto &customNames = m_ThemeManager->GetCustomPresetNames();
    const bool isCustomPresetActive =
        std::find(customNames.begin(), customNames.end(),
                  working.activePresetName) != customNames.end();
    if (isCustomPresetActive) {
        ImGui::SameLine();
        if (ImGui::Button("Delete Preset")) {
            m_PendingDeletePresetName = working.activePresetName;
            m_OpenDeletePresetModal = true;
        }
        DrawHelpTooltip(Tooltips::kDeletePreset);
    }

    if (!m_PresetErrorMessage.empty()) {
        ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "%s",
                           m_PresetErrorMessage.c_str());
    }

    // Warning banners
    if (m_ThemeManager->WasSafeModeTriggered()) {
        DrawWarningBanner("SafeModeBanner",
                          "Safe Mode: Started with Engine Default theme "
                          "(Left Shift + Left Ctrl held).");
    }

    const std::string &fontWarning = m_ThemeManager->GetFontFallbackWarning();
    if (!fontWarning.empty()) {
        DrawWarningBanner("FontFallbackBanner", fontWarning);
    }

    // Low Text Alpha confirmation modal
    if (m_OpenLowTextAlphaModal) {
        ImGui::OpenPopup("Low Text Alpha Warning");
        m_OpenLowTextAlphaModal = false;
    }
    if (ImGui::BeginPopupModal("Low Text Alpha Warning", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped(
            "Text color alpha (%.2f) is below 0.20. "
            "Saving with very low alpha may make UI text invisible.",
            working.style.colors[ImGuiCol_Text].w);
        ImGui::Separator();
        if (ImGui::Button("Clamp Alpha >= 0.20 & Save")) {
            working.style.colors[ImGuiCol_Text].w = 0.2f;
            m_ThemeManager->ApplyWorkingStyleImmediate();
            std::string err;
            if (m_PendingSaveAsPreset) {
                if (HasCustomPresetIgnoreCase(*m_ThemeManager,
                                              m_PresetNameBuffer)) {
                    m_PendingOverwritePresetName = m_PresetNameBuffer;
                    m_OpenOverwritePresetModal = true;
                } else if (!m_ThemeManager->SaveWorkingAsCustomPreset(
                               m_PresetNameBuffer, &err)) {
                    m_PresetErrorMessage = err;
                } else {
                    m_PresetNameBuffer[0] = '\0';
                    m_PresetErrorMessage.clear();
                }
            } else {
                if (!m_ThemeManager->SaveWorkingTheme(&err)) {
                    m_PresetErrorMessage = err;
                } else {
                    m_PresetErrorMessage.clear();
                }
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    // Delete Preset confirmation modal
    if (m_OpenDeletePresetModal) {
        ImGui::OpenPopup("Delete Custom Preset?");
        m_OpenDeletePresetModal = false;
    }
    if (ImGui::BeginPopupModal("Delete Custom Preset?", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Delete custom preset \"%s\"?",
                    m_PendingDeletePresetName.c_str());
        ImGui::Separator();
        if (ImGui::Button("Delete")) {
            std::string err;
            if (!m_ThemeManager->DeleteCustomPreset(m_PendingDeletePresetName,
                                                    &err)) {
                m_PresetErrorMessage = err;
            } else {
                m_PresetErrorMessage.clear();
            }
            m_PendingDeletePresetName.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            m_PendingDeletePresetName.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    // Overwrite Preset confirmation modal
    if (m_OpenOverwritePresetModal) {
        ImGui::OpenPopup("Overwrite Custom Preset?");
        m_OpenOverwritePresetModal = false;
    }
    if (ImGui::BeginPopupModal("Overwrite Custom Preset?", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Custom preset \"%s\" already exists. Overwrite?",
                    m_PendingOverwritePresetName.c_str());
        ImGui::Separator();
        if (ImGui::Button("Overwrite")) {
            std::string err;
            if (!m_ThemeManager->SaveWorkingAsCustomPreset(
                    m_PendingOverwritePresetName, &err)) {
                m_PresetErrorMessage = err;
            } else {
                m_PresetNameBuffer[0] = '\0';
                m_PresetErrorMessage.clear();
            }
            m_PendingOverwritePresetName.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            m_PendingOverwritePresetName.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void StyleEditorWindowController::DrawBasicTab() {
    auto &style = m_ThemeManager->GetWorkingTheme().style;

    if (ImGui::CollapsingHeader("Font", ImGuiTreeNodeFlags_DefaultOpen)) {
        DrawFontSection();
    }

    if (ImGui::CollapsingHeader("Rounding", ImGuiTreeNodeFlags_DefaultOpen)) {
        bool changed = false;
        changed |= ImGui::SliderFloat("WindowRounding", &style.windowRounding,
                                      0.0f, 24.0f, "%.0f");
        DrawHelpTooltip(Tooltips::kWindowRounding);
        changed |= ImGui::SliderFloat("ChildRounding", &style.childRounding,
                                      0.0f, 24.0f, "%.0f");
        DrawHelpTooltip(Tooltips::kChildRounding);
        changed |= ImGui::SliderFloat("FrameRounding", &style.frameRounding,
                                      0.0f, 24.0f, "%.0f");
        DrawHelpTooltip(Tooltips::kFrameRounding);
        changed |= ImGui::SliderFloat("PopupRounding", &style.popupRounding,
                                      0.0f, 24.0f, "%.0f");
        DrawHelpTooltip(Tooltips::kPopupRounding);
        changed |= ImGui::SliderFloat(
            "ScrollbarRounding", &style.scrollbarRounding, 0.0f, 24.0f, "%.0f");
        DrawHelpTooltip(Tooltips::kScrollbarRounding);
        changed |= ImGui::SliderFloat("GrabRounding", &style.grabRounding, 0.0f,
                                      24.0f, "%.0f");
        DrawHelpTooltip(Tooltips::kGrabRounding);
        changed |= ImGui::SliderFloat("TabRounding", &style.tabRounding, 0.0f,
                                      24.0f, "%.0f");
        DrawHelpTooltip(Tooltips::kTabRounding);
        if (changed) {
            m_ThemeManager->ApplyWorkingStyleImmediate();
        }
    }

    if (ImGui::CollapsingHeader("Spacing & Border",
                                ImGuiTreeNodeFlags_DefaultOpen)) {
        bool changed = false;
        changed |= ImGui::SliderFloat2("WindowPadding", &style.windowPadding.x,
                                       0.0f, 32.0f, "%.0f");
        DrawHelpTooltip(Tooltips::kWindowPadding);
        changed |= ImGui::SliderFloat2("FramePadding", &style.framePadding.x,
                                       0.0f, 32.0f, "%.0f");
        DrawHelpTooltip(Tooltips::kFramePadding);
        changed |= ImGui::SliderFloat2("ItemSpacing", &style.itemSpacing.x,
                                       0.0f, 32.0f, "%.0f");
        DrawHelpTooltip(Tooltips::kItemSpacing);
        changed |= ImGui::SliderFloat2(
            "ItemInnerSpacing", &style.itemInnerSpacing.x, 0.0f, 32.0f, "%.0f");
        DrawHelpTooltip(Tooltips::kItemInnerSpacing);
        changed |= ImGui::SliderFloat(
            "WindowBorderSize", &style.windowBorderSize, 0.0f, 4.0f, "%.1f");
        DrawHelpTooltip(Tooltips::kWindowBorderSize);
        changed |= ImGui::SliderFloat("FrameBorderSize", &style.frameBorderSize,
                                      0.0f, 4.0f, "%.1f");
        DrawHelpTooltip(Tooltips::kFrameBorderSize);
        if (changed) {
            m_ThemeManager->ApplyWorkingStyleImmediate();
        }
    }

    if (ImGui::CollapsingHeader("Main Colors",
                                ImGuiTreeNodeFlags_DefaultOpen)) {
        DrawColorEditRow("WindowBg", ImGuiCol_WindowBg, false);
        DrawColorEditRow("ChildBg", ImGuiCol_ChildBg, false);
        DrawColorEditRow("PopupBg", ImGuiCol_PopupBg, false);
        DrawColorEditRow("Text", ImGuiCol_Text, false);
        DrawColorEditRow("TextDisabled", ImGuiCol_TextDisabled, false);
        DrawColorEditRow("Border", ImGuiCol_Border, false);
        DrawColorEditRow("FrameBg", ImGuiCol_FrameBg, false);
        DrawColorEditRow("FrameBgHovered", ImGuiCol_FrameBgHovered, false);
        DrawColorEditRow("FrameBgActive", ImGuiCol_FrameBgActive, false);
        DrawColorEditRow("TitleBg", ImGuiCol_TitleBg, false);
        DrawColorEditRow("TitleBgActive", ImGuiCol_TitleBgActive, false);
        DrawColorEditRow("Button", ImGuiCol_Button, false);
        DrawColorEditRow("ButtonHovered", ImGuiCol_ButtonHovered, false);
        DrawColorEditRow("ButtonActive", ImGuiCol_ButtonActive, false);
        DrawColorEditRow("Header", ImGuiCol_Header, false);
        DrawColorEditRow("HeaderHovered", ImGuiCol_HeaderHovered, false);
        DrawColorEditRow("HeaderActive", ImGuiCol_HeaderActive, false);
        DrawColorEditRow("Tab", ImGuiCol_Tab, false);
        DrawColorEditRow("TabHovered", ImGuiCol_TabHovered, false);
        DrawColorEditRow("TabSelected", ImGuiCol_TabSelected, false);
        DrawColorEditRow("CheckMark", ImGuiCol_CheckMark, false);
        DrawColorEditRow("SliderGrab", ImGuiCol_SliderGrab, false);
        DrawColorEditRow("DockingPreview", ImGuiCol_DockingPreview, false);
    }
}

void StyleEditorWindowController::DrawFontSection() {
    auto &font = m_ThemeManager->GetWorkingTheme().font;

    int sourceIdx = 0;
    switch (font.source) {
    case Editor::FontSourceType::BundledDefault:
        sourceIdx = 0;
        break;
    case Editor::FontSourceType::ImGuiBuiltin:
        sourceIdx = 1;
        break;
    case Editor::FontSourceType::SystemFont:
        sourceIdx = 2;
        break;
    case Editor::FontSourceType::CustomFile:
        sourceIdx = 3;
        break;
    }

    const char *sourceItems[] = {"Bundled Default", "ImGui Builtin",
                                 "System Font", "Custom File"};
    if (ImGui::Combo("Font Source", &sourceIdx, sourceItems, 4)) {
        const auto newSource = static_cast<Editor::FontSourceType>(sourceIdx);
        if (newSource != font.source) {
            font.source = newSource;
            if (font.source == Editor::FontSourceType::BundledDefault) {
                font.fontPath.clear();
                font.fontFaceIndex = 0;
                font.fontWeight = (font.fontWeight >= 600) ? 700 : 400;
                m_ThemeManager->RequestFontReload();
            } else if (font.source == Editor::FontSourceType::ImGuiBuiltin) {
                font.fontPath.clear();
                font.fontFaceIndex = 0;
                font.fontWeight = 400;
                m_ThemeManager->RequestFontReload();
            } else if (!font.fontPath.empty()) {
                m_ThemeManager->RequestFontReload();
            }
        }
    }
    DrawHelpTooltip(Tooltips::kFontSource);

    if (font.source == Editor::FontSourceType::BundledDefault) {
        int weightIdx = (font.fontWeight >= 600) ? 1 : 0;
        const char *weightItems[] = {"Regular (400)", "Bold (700)"};
        if (ImGui::Combo("Font Weight", &weightIdx, weightItems, 2)) {
            const int newWeight = (weightIdx == 1) ? 700 : 400;
            if (newWeight != font.fontWeight) {
                font.fontWeight = newWeight;
                m_ThemeManager->RequestFontReload();
            }
        }
        DrawHelpTooltip(Tooltips::kFontWeight);
    } else if (font.source == Editor::FontSourceType::SystemFont) {
        const auto &families = m_ThemeManager->GetSystemFontFamilies();
        int matchedFamilyIdx = -1;
        int matchedVariantIdx = -1;

        for (int fi = 0; fi < static_cast<int>(families.size()); ++fi) {
            for (int vi = 0;
                 vi < static_cast<int>(families[fi].variants.size()); ++vi) {
                const auto &var = families[fi].variants[vi];
                if (var.fullPathUtf8 == font.fontPath &&
                    var.faceIndex == font.fontFaceIndex) {
                    matchedFamilyIdx = fi;
                    matchedVariantIdx = vi;
                    break;
                }
            }
            if (matchedFamilyIdx >= 0) {
                break;
            }
        }
        if (matchedFamilyIdx < 0 && !font.fontPath.empty()) {
            for (int fi = 0; fi < static_cast<int>(families.size()); ++fi) {
                for (int vi = 0;
                     vi < static_cast<int>(families[fi].variants.size());
                     ++vi) {
                    if (families[fi].variants[vi].fullPathUtf8 ==
                        font.fontPath) {
                        matchedFamilyIdx = fi;
                        matchedVariantIdx = vi;
                        break;
                    }
                }
                if (matchedFamilyIdx >= 0) {
                    break;
                }
            }
        }

        std::string currentFamilyDisplay = "(Select Font Family)";
        if (matchedFamilyIdx >= 0) {
            currentFamilyDisplay = families[matchedFamilyIdx].familyName;
        } else if (!font.fontPath.empty()) {
            currentFamilyDisplay = font.fontPath;
        }

        if (ImGui::BeginCombo("Font Family", currentFamilyDisplay.c_str())) {
            m_SystemFontFilter.Draw("Search##SystemFont", -1.0f);
            ImGui::Separator();
            for (int fi = 0; fi < static_cast<int>(families.size()); ++fi) {
                const auto &fam = families[fi];
                if (!m_SystemFontFilter.PassFilter(fam.familyName.c_str())) {
                    continue;
                }
                const bool isSelected = (fi == matchedFamilyIdx);
                if (ImGui::Selectable(fam.familyName.c_str(), isSelected)) {
                    if (!fam.variants.empty()) {
                        int bestIdx = 0;
                        int bestDiff =
                            std::abs(fam.variants[0].weight - font.fontWeight);
                        for (int vi = 1;
                             vi < static_cast<int>(fam.variants.size()); ++vi) {
                            const int diff = std::abs(fam.variants[vi].weight -
                                                      font.fontWeight);
                            if (diff < bestDiff) {
                                bestDiff = diff;
                                bestIdx = vi;
                            }
                        }
                        const auto &chosen = fam.variants[bestIdx];
                        if (font.fontPath != chosen.fullPathUtf8 ||
                            font.fontFaceIndex != chosen.faceIndex ||
                            font.fontWeight != chosen.weight) {
                            font.fontPath = chosen.fullPathUtf8;
                            font.fontFaceIndex = chosen.faceIndex;
                            font.fontWeight = chosen.weight;
                            m_ThemeManager->RequestFontReload();
                        }
                    }
                }
                if (isSelected) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
        DrawHelpTooltip(Tooltips::kFontFamily);
        ImGui::SameLine();
        if (ImGui::Button("Refresh")) {
            m_ThemeManager->RefreshSystemFonts();
        }
        DrawHelpTooltip(Tooltips::kRefreshFonts);

        const bool hasFamily = (matchedFamilyIdx >= 0 &&
                                !families[matchedFamilyIdx].variants.empty());
        const bool canSelectWeight =
            hasFamily && (families[matchedFamilyIdx].variants.size() > 1);
        const char *weightPreview = "(No Weights)";
        if (hasFamily) {
            const int vIdx = (matchedVariantIdx >= 0) ? matchedVariantIdx : 0;
            weightPreview =
                families[matchedFamilyIdx].variants[vIdx].weightLabel.c_str();
        }
        ImGui::BeginDisabled(!canSelectWeight);
        if (ImGui::BeginCombo("Font Weight", weightPreview)) {
            if (hasFamily) {
                const auto &variants = families[matchedFamilyIdx].variants;
                for (int vi = 0; vi < static_cast<int>(variants.size()); ++vi) {
                    const bool isSelected = (vi == matchedVariantIdx);
                    if (ImGui::Selectable(variants[vi].weightLabel.c_str(),
                                          isSelected)) {
                        const auto &chosen = variants[vi];
                        if (font.fontPath != chosen.fullPathUtf8 ||
                            font.fontFaceIndex != chosen.faceIndex ||
                            font.fontWeight != chosen.weight) {
                            font.fontPath = chosen.fullPathUtf8;
                            font.fontFaceIndex = chosen.faceIndex;
                            font.fontWeight = chosen.weight;
                            m_ThemeManager->RequestFontReload();
                        }
                    }
                    if (isSelected) {
                        ImGui::SetItemDefaultFocus();
                    }
                }
            }
            ImGui::EndCombo();
        }
        DrawHelpTooltip(Tooltips::kFontWeight);
        ImGui::EndDisabled();
    } else if (font.source == Editor::FontSourceType::CustomFile) {
        ImGui::TextWrapped("Path: %s", font.fontPath.empty()
                                           ? "(No file selected)"
                                           : font.fontPath.c_str());
        if (ImGui::Button("Browse...")) {
            static const COMDLG_FILTERSPEC fontFilters[] = {
                {L"Font Files (*.ttf;*.otf;*.ttc)", L"*.ttf;*.otf;*.ttc"},
            };
            const std::string selectedPath =
                OpenFileDialog(fontFilters, 1, nullptr, m_OwnerWindow);
            if (!selectedPath.empty() && selectedPath != font.fontPath) {
                font.fontPath = selectedPath;
                font.fontFaceIndex = 0;
                font.fontWeight = 400;
                m_ThemeManager->RequestFontReload();
            }
        }
        DrawHelpTooltip(Tooltips::kBrowseFont);
    }

    if (ImGui::SliderFloat("Font Size", &font.fontSizePx, 10.0f, 36.0f,
                           "%.1f px")) {
        m_ThemeManager->ApplyWorkingStyleImmediate();
    }
    DrawHelpTooltip(Tooltips::kFontSize);
    if (ImGui::SliderFloat("UI Scale", &font.uiScale, 0.75f, 2.0f, "%.2f")) {
        m_ThemeManager->ApplyWorkingStyleImmediate();
    }
    DrawHelpTooltip(Tooltips::kUiScale);

    ImGui::TextWrapped(
        "Preview: The quick brown fox 0123456789 / 日本語フォント表示テスト");
}

void StyleEditorWindowController::DrawAdvancedTab() {
    auto &style = m_ThemeManager->GetWorkingTheme().style;

    if (ImGui::CollapsingHeader("All Style Vars",
                                ImGuiTreeNodeFlags_DefaultOpen)) {
        bool changed = false;

        if (ImGui::TreeNodeEx("Main", ImGuiTreeNodeFlags_DefaultOpen)) {
            changed |= ImGui::SliderFloat2(
                "WindowPadding", &style.windowPadding.x, 0.0f, 32.0f, "%.0f");
            DrawHelpTooltip(Tooltips::kWindowPadding);
            changed |= ImGui::SliderFloat2(
                "FramePadding", &style.framePadding.x, 0.0f, 32.0f, "%.0f");
            DrawHelpTooltip(Tooltips::kFramePadding);
            changed |= ImGui::SliderFloat2("ItemSpacing", &style.itemSpacing.x,
                                           0.0f, 32.0f, "%.0f");
            DrawHelpTooltip(Tooltips::kItemSpacing);
            changed |= ImGui::SliderFloat2("ItemInnerSpacing",
                                           &style.itemInnerSpacing.x, 0.0f,
                                           32.0f, "%.0f");
            DrawHelpTooltip(Tooltips::kItemInnerSpacing);
            changed |= ImGui::SliderFloat2("TouchExtraPadding",
                                           &style.touchExtraPadding.x, 0.0f,
                                           16.0f, "%.0f");
            DrawHelpTooltip(Tooltips::kTouchExtraPadding);
            changed |= ImGui::SliderFloat("IndentSpacing", &style.indentSpacing,
                                          0.0f, 64.0f, "%.0f");
            DrawHelpTooltip(Tooltips::kIndentSpacing);
            changed |= ImGui::SliderFloat("ScrollbarSize", &style.scrollbarSize,
                                          4.0f, 32.0f, "%.0f");
            DrawHelpTooltip(Tooltips::kScrollbarSize);
            changed |=
                ImGui::SliderFloat("ScrollbarPadding", &style.scrollbarPadding,
                                   0.0f, 16.0f, "%.0f");
            DrawHelpTooltip(Tooltips::kScrollbarPadding);
            changed |= ImGui::SliderFloat("GrabMinSize", &style.grabMinSize,
                                          4.0f, 32.0f, "%.0f");
            DrawHelpTooltip(Tooltips::kGrabMinSize);
            ImGui::TreePop();
        }

        if (ImGui::TreeNode("Borders")) {
            changed |=
                ImGui::SliderFloat("WindowBorderSize", &style.windowBorderSize,
                                   0.0f, 4.0f, "%.1f");
            DrawHelpTooltip(Tooltips::kWindowBorderSize);
            changed |= ImGui::SliderFloat("WindowBorderHoverPadding",
                                          &style.windowBorderHoverPadding, 0.0f,
                                          16.0f, "%.1f");
            DrawHelpTooltip(Tooltips::kWindowBorderHoverPadding);
            changed |= ImGui::SliderFloat(
                "ChildBorderSize", &style.childBorderSize, 0.0f, 4.0f, "%.1f");
            DrawHelpTooltip(Tooltips::kChildBorderSize);
            changed |= ImGui::SliderFloat(
                "PopupBorderSize", &style.popupBorderSize, 0.0f, 4.0f, "%.1f");
            DrawHelpTooltip(Tooltips::kPopupBorderSize);
            changed |= ImGui::SliderFloat(
                "FrameBorderSize", &style.frameBorderSize, 0.0f, 4.0f, "%.1f");
            DrawHelpTooltip(Tooltips::kFrameBorderSize);
            changed |= ImGui::SliderFloat(
                "ImageBorderSize", &style.imageBorderSize, 0.0f, 4.0f, "%.1f");
            DrawHelpTooltip(Tooltips::kImageBorderSize);
            changed |= ImGui::SliderFloat("SeparatorSize", &style.separatorSize,
                                          0.0f, 8.0f, "%.1f");
            DrawHelpTooltip(Tooltips::kSeparatorSize);
            changed |= ImGui::SliderFloat("SeparatorTextBorderSize",
                                          &style.separatorTextBorderSize, 0.0f,
                                          8.0f, "%.1f");
            DrawHelpTooltip(Tooltips::kSeparatorTextBorderSize);
            ImGui::TreePop();
        }

        if (ImGui::TreeNode("Rounding")) {
            changed |= ImGui::SliderFloat(
                "WindowRounding", &style.windowRounding, 0.0f, 24.0f, "%.0f");
            DrawHelpTooltip(Tooltips::kWindowRounding);
            changed |= ImGui::SliderFloat("ChildRounding", &style.childRounding,
                                          0.0f, 24.0f, "%.0f");
            DrawHelpTooltip(Tooltips::kChildRounding);
            changed |= ImGui::SliderFloat("FrameRounding", &style.frameRounding,
                                          0.0f, 24.0f, "%.0f");
            DrawHelpTooltip(Tooltips::kFrameRounding);
            changed |= ImGui::SliderFloat("PopupRounding", &style.popupRounding,
                                          0.0f, 24.0f, "%.0f");
            DrawHelpTooltip(Tooltips::kPopupRounding);
            changed |= ImGui::SliderFloat("ScrollbarRounding",
                                          &style.scrollbarRounding, 0.0f, 24.0f,
                                          "%.0f");
            DrawHelpTooltip(Tooltips::kScrollbarRounding);
            changed |= ImGui::SliderFloat("GrabRounding", &style.grabRounding,
                                          0.0f, 24.0f, "%.0f");
            DrawHelpTooltip(Tooltips::kGrabRounding);
            changed |= ImGui::SliderFloat("ImageRounding", &style.imageRounding,
                                          0.0f, 24.0f, "%.0f");
            DrawHelpTooltip(Tooltips::kImageRounding);
            changed |= ImGui::SliderFloat("TabRounding", &style.tabRounding,
                                          0.0f, 24.0f, "%.0f");
            DrawHelpTooltip(Tooltips::kTabRounding);
            ImGui::TreePop();
        }

        if (ImGui::TreeNode("Widgets")) {
            changed |= ImGui::SliderFloat2("WindowTitleAlign",
                                           &style.windowTitleAlign.x, 0.0f,
                                           1.0f, "%.2f");
            DrawHelpTooltip(Tooltips::kWindowTitleAlign);
            int menuBtnIdx = 1;
            if (style.windowMenuButtonPosition == ImGuiDir_None) {
                menuBtnIdx = 0;
            } else if (style.windowMenuButtonPosition == ImGuiDir_Right) {
                menuBtnIdx = 2;
            }
            const char *menuBtnItems[] = {"None", "Left", "Right"};
            if (ImGui::Combo("WindowMenuButtonPosition", &menuBtnIdx,
                             menuBtnItems, 3)) {
                if (menuBtnIdx == 0) {
                    style.windowMenuButtonPosition = ImGuiDir_None;
                } else if (menuBtnIdx == 1) {
                    style.windowMenuButtonPosition = ImGuiDir_Left;
                } else {
                    style.windowMenuButtonPosition = ImGuiDir_Right;
                }
                changed = true;
            }
            DrawHelpTooltip(Tooltips::kWindowMenuButtonPosition);

            int colorBtnIdx =
                (style.colorButtonPosition == ImGuiDir_Left) ? 0 : 1;
            const char *colorBtnItems[] = {"Left", "Right"};
            if (ImGui::Combo("ColorButtonPosition", &colorBtnIdx, colorBtnItems,
                             2)) {
                style.colorButtonPosition =
                    (colorBtnIdx == 0) ? ImGuiDir_Left : ImGuiDir_Right;
                changed = true;
            }
            DrawHelpTooltip(Tooltips::kColorButtonPosition);

            changed |=
                ImGui::SliderFloat2("ButtonTextAlign", &style.buttonTextAlign.x,
                                    0.0f, 1.0f, "%.2f");
            DrawHelpTooltip(Tooltips::kButtonTextAlign);
            changed |= ImGui::SliderFloat2("SelectableTextAlign",
                                           &style.selectableTextAlign.x, 0.0f,
                                           1.0f, "%.2f");
            DrawHelpTooltip(Tooltips::kSelectableTextAlign);
            changed |= ImGui::SliderFloat2("SeparatorTextAlign",
                                           &style.separatorTextAlign.x, 0.0f,
                                           1.0f, "%.2f");
            DrawHelpTooltip(Tooltips::kSeparatorTextAlign);
            changed |= ImGui::SliderFloat2("SeparatorTextPadding",
                                           &style.separatorTextPadding.x, 0.0f,
                                           48.0f, "%.0f");
            DrawHelpTooltip(Tooltips::kSeparatorTextPadding);
            changed |= ImGui::SliderFloat("LogSliderDeadzone",
                                          &style.logSliderDeadzone, 0.0f, 16.0f,
                                          "%.1f");
            DrawHelpTooltip(Tooltips::kLogSliderDeadzone);
            ImGui::TreePop();
        }

        if (ImGui::TreeNode("Tabs")) {
            changed |= ImGui::SliderFloat("TabBorderSize", &style.tabBorderSize,
                                          0.0f, 4.0f, "%.1f");
            DrawHelpTooltip(Tooltips::kTabBorderSize);
            changed |=
                ImGui::SliderFloat("TabBarBorderSize", &style.tabBarBorderSize,
                                   0.0f, 4.0f, "%.1f");
            DrawHelpTooltip(Tooltips::kTabBarBorderSize);
            changed |= ImGui::SliderFloat("TabBarOverlineSize",
                                          &style.tabBarOverlineSize, 0.0f, 4.0f,
                                          "%.1f");
            DrawHelpTooltip(Tooltips::kTabBarOverlineSize);
            ImGui::TreePop();
        }

        if (ImGui::TreeNode("Tables")) {
            changed |= ImGui::SliderFloat2("CellPadding", &style.cellPadding.x,
                                           0.0f, 32.0f, "%.0f");
            DrawHelpTooltip(Tooltips::kCellPadding);
            changed |= ImGui::SliderFloat("ColumnsMinSpacing",
                                          &style.columnsMinSpacing, 0.0f, 64.0f,
                                          "%.0f");
            DrawHelpTooltip(Tooltips::kColumnsMinSpacing);
            changed |= ImGui::SliderFloat("TableAngledHeadersAngle",
                                          &style.tableAngledHeadersAngleDeg,
                                          -50.0f, 50.0f, "%.1f deg");
            DrawHelpTooltip(Tooltips::kTableAngledHeadersAngle);
            changed |= ImGui::SliderFloat2("TableAngledHeadersTextAlign",
                                           &style.tableAngledHeadersTextAlign.x,
                                           0.0f, 1.0f, "%.2f");
            DrawHelpTooltip(Tooltips::kTableAngledHeadersTextAlign);
            ImGui::TreePop();
        }

        if (ImGui::TreeNode("Misc")) {
            changed |=
                ImGui::SliderFloat("Alpha", &style.alpha, 0.2f, 1.0f, "%.2f");
            DrawHelpTooltip(Tooltips::kAlpha);
            changed |= ImGui::SliderFloat("DisabledAlpha", &style.disabledAlpha,
                                          0.1f, 1.0f, "%.2f");
            DrawHelpTooltip(Tooltips::kDisabledAlpha);
            changed |= ImGui::SliderFloat2(
                "WindowMinSize", &style.windowMinSize.x, 16.0f, 512.0f, "%.0f");
            DrawHelpTooltip(Tooltips::kWindowMinSize);
            changed |= ImGui::SliderFloat2("DisplayWindowPadding",
                                           &style.displayWindowPadding.x, 0.0f,
                                           64.0f, "%.0f");
            DrawHelpTooltip(Tooltips::kDisplayWindowPadding);
            changed |= ImGui::SliderFloat2("DisplaySafeAreaPadding",
                                           &style.displaySafeAreaPadding.x,
                                           0.0f, 64.0f, "%.0f");
            DrawHelpTooltip(Tooltips::kDisplaySafeAreaPadding);
            changed |= ImGui::Checkbox("DockingNodeHasCloseButton",
                                       &style.dockingNodeHasCloseButton);
            DrawHelpTooltip(Tooltips::kDockingNodeHasCloseButton);
            changed |= ImGui::SliderFloat("DockingSeparatorSize",
                                          &style.dockingSeparatorSize, 0.0f,
                                          12.0f, "%.0f");
            DrawHelpTooltip(Tooltips::kDockingSeparatorSize);
            changed |=
                ImGui::SliderFloat("MouseCursorScale", &style.mouseCursorScale,
                                   0.5f, 3.0f, "%.2f");
            DrawHelpTooltip(Tooltips::kMouseCursorScale);
            changed |=
                ImGui::Checkbox("AntiAliasedLines", &style.antiAliasedLines);
            DrawHelpTooltip(Tooltips::kAntiAliasedLines);
            changed |= ImGui::Checkbox("AntiAliasedLinesUseTex",
                                       &style.antiAliasedLinesUseTex);
            DrawHelpTooltip(Tooltips::kAntiAliasedLinesUseTex);
            changed |=
                ImGui::Checkbox("AntiAliasedFill", &style.antiAliasedFill);
            DrawHelpTooltip(Tooltips::kAntiAliasedFill);
            changed |= ImGui::SliderFloat("CurveTessellationTol",
                                          &style.curveTessellationTol, 0.1f,
                                          10.0f, "%.2f");
            DrawHelpTooltip(Tooltips::kCurveTessellationTol);
            changed |= ImGui::SliderFloat("CircleTessellationMaxError",
                                          &style.circleTessellationMaxError,
                                          0.1f, 10.0f, "%.2f");
            DrawHelpTooltip(Tooltips::kCircleTessellationMaxError);
            ImGui::TreePop();
        }

        if (changed) {
            m_ThemeManager->ApplyWorkingStyleImmediate();
        }
    }

    if (ImGui::CollapsingHeader("All Colors", ImGuiTreeNodeFlags_DefaultOpen)) {
        m_AllColorsFilter.Draw("Filter Colors##AllColors");
        ImGui::Separator();

        for (int i = 0; i < ImGuiCol_COUNT; ++i) {
            const char *colorName = ImGui::GetStyleColorName(i);
            if (!m_AllColorsFilter.PassFilter(colorName)) {
                continue;
            }
            ImGui::PushID(i);
            DrawColorEditRow(colorName, i, true);
            ImGui::PopID();
        }
    }
}

void StyleEditorWindowController::DrawColorEditRow(const char *label,
                                                   int colorIndex,
                                                   bool showRevertButton,
                                                   const char *tooltip) {
    auto &working = m_ThemeManager->GetWorkingTheme();
    const auto &saved = m_ThemeManager->GetSavedTheme();

    if (showRevertButton) {
        if (ImGui::Button("Revert")) {
            working.style.colors[colorIndex] = saved.style.colors[colorIndex];
            m_ThemeManager->ApplyWorkingStyleImmediate();
        }
        DrawHelpTooltip(Tooltips::kColorRevert);
        ImGui::SameLine();
    }

    const ImGuiColorEditFlags flags =
        ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf;
    if (ImGui::ColorEdit4(label, &working.style.colors[colorIndex].x, flags)) {
        m_ThemeManager->ApplyWorkingStyleImmediate();
    }
    const char *resolvedTooltip =
        tooltip ? tooltip : GetStyleColorTooltip(colorIndex);
    DrawHelpTooltip(resolvedTooltip);
}

} // namespace GUIController::Window
