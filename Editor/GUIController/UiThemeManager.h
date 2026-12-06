#pragma once

#include <array>
#include <filesystem>
#include <string>
#include <vector>

#include "ThirdParty/ImGui/Code/imgui.h"

namespace Editor {

enum class FontSourceType {
    BundledDefault,
    ImGuiBuiltin,
    SystemFont,
    CustomFile
};

struct FontSettings {
    FontSourceType source = FontSourceType::BundledDefault;
    std::string fontPath;
    int fontWeight =
        400; // BundledDefault: 400(Regular)/700(Bold), SystemFont: 100..950
    int fontFaceIndex = 0;    // .ttc face index (ImFontConfig::FontNo)
    float fontSizePx = 16.0f; // [10.0f, 36.0f] -> style.FontSizeBase
    float uiScale = 1.0f;     // [0.75f, 2.0f] -> style.FontScaleMain
};

struct UiStyleParams {
    float alpha = 1.0f;
    float disabledAlpha = 0.6f;
    ImVec2 windowPadding = ImVec2(1.0f, 1.0f);
    float windowRounding = 0.0f;
    float windowBorderSize = 1.0f;
    float windowBorderHoverPadding = 4.0f;
    ImVec2 windowMinSize = ImVec2(32.0f, 32.0f);
    ImVec2 windowTitleAlign = ImVec2(0.0f, 0.5f);
    int windowMenuButtonPosition = static_cast<int>(ImGuiDir_Left);
    float childRounding = 0.0f;
    float childBorderSize = 1.0f;
    float popupRounding = 0.0f;
    float popupBorderSize = 1.0f;
    ImVec2 framePadding = ImVec2(4.0f, 3.0f);
    float frameRounding = 0.0f;
    float frameBorderSize = 0.0f;
    ImVec2 itemSpacing = ImVec2(8.0f, 8.0f);
    ImVec2 itemInnerSpacing = ImVec2(4.0f, 4.0f);
    ImVec2 cellPadding = ImVec2(4.0f, 2.0f);
    ImVec2 touchExtraPadding = ImVec2(0.0f, 0.0f);
    float indentSpacing = 21.0f;
    float columnsMinSpacing = 6.0f;
    float scrollbarSize = 14.0f;
    float scrollbarRounding = 9.0f;
    float scrollbarPadding = 2.0f;
    float grabMinSize = 12.0f;
    float grabRounding = 0.0f;
    float logSliderDeadzone = 4.0f;
    float imageRounding = 0.0f;
    float imageBorderSize = 0.0f;
    float tabRounding = 5.0f;
    float tabBorderSize = 0.0f;
    float tabBarBorderSize = 1.0f;
    float tabBarOverlineSize = 1.0f;
    float tableAngledHeadersAngleDeg =
        35.0f; // [-50, 50] deg, convert to rad when applying to ImGuiStyle
    ImVec2 tableAngledHeadersTextAlign = ImVec2(0.5f, 0.0f);
    int colorButtonPosition = static_cast<int>(ImGuiDir_Right);
    ImVec2 buttonTextAlign = ImVec2(0.5f, 0.5f);
    ImVec2 selectableTextAlign = ImVec2(0.0f, 0.0f);
    float separatorSize = 1.0f;
    float separatorTextBorderSize = 3.0f;
    ImVec2 separatorTextAlign = ImVec2(0.0f, 0.5f);
    ImVec2 separatorTextPadding = ImVec2(20.0f, 3.0f);
    ImVec2 displayWindowPadding = ImVec2(19.0f, 19.0f);
    ImVec2 displaySafeAreaPadding = ImVec2(3.0f, 3.0f);
    bool dockingNodeHasCloseButton = true;
    float dockingSeparatorSize = 2.0f;
    float mouseCursorScale = 1.0f;
    bool antiAliasedLines = true;
    bool antiAliasedLinesUseTex = true;
    bool antiAliasedFill = true;
    float curveTessellationTol = 1.25f;
    float circleTessellationMaxError = 0.30f;
    std::array<ImVec4, ImGuiCol_COUNT> colors{};
};

struct UiThemeData {
    int schemaVersion = 1;
    std::string activePresetName = "Engine Default";
    FontSettings font;
    UiStyleParams style;
};

struct SystemFontEntry {
    std::string displayName;
    std::string fullPathUtf8;
};

struct SystemFontVariant {
    int weight = 400;
    std::string weightLabel;
    std::string fullPathUtf8;
    int faceIndex = 0;
};

struct SystemFontFamily {
    std::string familyName;
    std::vector<SystemFontVariant> variants; // weight ascending
};

class UiThemeManager {
  public:
    static constexpr const char *kPresetEngineDefault = "Engine Default";
    static constexpr const char *kPresetImGuiDark = "ImGui Dark";
    static constexpr const char *kPresetImGuiLight = "ImGui Light";
    static constexpr const char *kPresetImGuiClassic = "ImGui Classic";
    static constexpr const char *kPresetCustom = "Custom";

    void Initialize();

    UiThemeData &GetWorkingTheme() { return m_WorkingTheme; }
    const UiThemeData &GetWorkingTheme() const { return m_WorkingTheme; }
    const UiThemeData &GetSavedTheme() const { return m_SavedTheme; }

    bool IsDirty() const;

    void ApplyWorkingStyleImmediate();
    void RequestFontReload();
    void ProcessPendingFontReload();

    bool SaveWorkingTheme(std::string *outError = nullptr);
    void RevertToSaved();
    void ResetWorkingToEngineDefault();

    static std::vector<std::string> GetBuiltinPresetNames();
    static bool IsBuiltinOrReservedPresetName(const std::string &name);

    const std::vector<std::string> &GetCustomPresetNames() const {
        return m_CustomPresetNames;
    }
    void RefreshCustomPresets();

    bool ApplyPreset(const std::string &presetName,
                     std::string *outError = nullptr);
    bool SaveWorkingAsCustomPreset(const std::string &presetName,
                                   std::string *outError = nullptr);
    bool DeleteCustomPreset(const std::string &presetName,
                            std::string *outError = nullptr);

    const std::vector<SystemFontEntry> &GetSystemFonts() const {
        return m_SystemFonts;
    }
    const std::vector<SystemFontFamily> &GetSystemFontFamilies() const {
        return m_SystemFontFamilies;
    }
    void RefreshSystemFonts();

    const std::string &GetFontFallbackWarning() const {
        return m_FontFallbackWarning;
    }
    bool WasSafeModeTriggered() const { return m_SafeModeTriggered; }

    static std::filesystem::path GetThemeFilePath();
    static std::filesystem::path GetCustomThemesDirPath();
    static std::filesystem::path GetBundledFontPath(int weight = 400);

    static UiThemeData MakeEngineDefaultTheme();
    static UiStyleParams MakeBuiltinStyle(const std::string &presetName);
    static void SanitizeTheme(UiThemeData &theme);
    static bool ThemesEqual(const UiThemeData &a, const UiThemeData &b);

  private:
    UiThemeData m_WorkingTheme;
    UiThemeData m_SavedTheme;
    std::vector<std::string> m_CustomPresetNames;
    std::vector<SystemFontEntry> m_SystemFonts;
    std::vector<SystemFontFamily> m_SystemFontFamilies;
    std::string m_FontFallbackWarning;
    bool m_PendingFontReload = false;
    bool m_SafeModeTriggered = false;
    ImFont *m_BuiltinFont = nullptr;
    ImFont *m_LoadedCustomFont = nullptr;
};

} // namespace Editor
