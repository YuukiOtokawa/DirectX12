#include "Editor/GUIController/UiThemeManager.h"

// clang-format off
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <KnownFolders.h>
#include <ShlObj.h>
#include <dwrite.h>
#include <wrl/client.h>
// clang-format on

#pragma comment(lib, "dwrite.lib")

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string_view>

#include <yaml-cpp/yaml.h>

#include "Editor/Utility/FileOperations.h"
#include "Engine/Source/Utility/Log.h"
#include "Engine/Source/Utility/ResourcePath.h"

namespace Editor {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kFloatCompareEpsilon = 1e-4f;

void SetError(std::string *outError, const std::string &message) {
    if (outError) {
        *outError = message;
    }
}

std::string ToLowerAscii(std::string value) {
    std::transform(
        value.begin(), value.end(), value.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

bool EqualsIgnoreCase(std::string_view a, std::string_view b) {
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

float SanitizeFloat(float value, float fallback, float minVal, float maxVal) {
    if (!std::isfinite(value)) {
        value = fallback;
    }
    return std::clamp(value, minVal, maxVal);
}

ImVec2 SanitizeVec2(ImVec2 value, ImVec2 fallback, float minVal, float maxVal) {
    value.x = SanitizeFloat(value.x, fallback.x, minVal, maxVal);
    value.y = SanitizeFloat(value.y, fallback.y, minVal, maxVal);
    return value;
}

ImVec4 SanitizeColor(ImVec4 value, ImVec4 fallback) {
    value.x = SanitizeFloat(value.x, fallback.x, 0.0f, 1.0f);
    value.y = SanitizeFloat(value.y, fallback.y, 0.0f, 1.0f);
    value.z = SanitizeFloat(value.z, fallback.z, 0.0f, 1.0f);
    value.w = SanitizeFloat(value.w, fallback.w, 0.0f, 1.0f);
    return value;
}

bool FloatEqual(float a, float b) {
    return std::fabs(a - b) <= kFloatCompareEpsilon;
}

bool Vec2Equal(const ImVec2 &a, const ImVec2 &b) {
    return FloatEqual(a.x, b.x) && FloatEqual(a.y, b.y);
}

bool Vec4Equal(const ImVec4 &a, const ImVec4 &b) {
    return FloatEqual(a.x, b.x) && FloatEqual(a.y, b.y) &&
           FloatEqual(a.z, b.z) && FloatEqual(a.w, b.w);
}

const char *FontSourceToString(FontSourceType source) {
    switch (source) {
    case FontSourceType::BundledDefault:
        return "BundledDefault";
    case FontSourceType::ImGuiBuiltin:
        return "ImGuiBuiltin";
    case FontSourceType::SystemFont:
        return "SystemFont";
    case FontSourceType::CustomFile:
        return "CustomFile";
    }
    return "BundledDefault";
}

FontSourceType FontSourceFromString(const std::string &str) {
    if (EqualsIgnoreCase(str, "ImGuiBuiltin")) {
        return FontSourceType::ImGuiBuiltin;
    }
    if (EqualsIgnoreCase(str, "SystemFont")) {
        return FontSourceType::SystemFont;
    }
    if (EqualsIgnoreCase(str, "CustomFile")) {
        return FontSourceType::CustomFile;
    }
    return FontSourceType::BundledDefault;
}

bool IsBuiltinPresetName(const std::string &name) {
    return name == UiThemeManager::kPresetEngineDefault ||
           name == UiThemeManager::kPresetImGuiDark ||
           name == UiThemeManager::kPresetImGuiLight ||
           name == UiThemeManager::kPresetImGuiClassic;
}

UiStyleParams ExtractStyleParamsFromImGuiStyle(const ImGuiStyle &src) {
    UiStyleParams dst;
    dst.alpha = src.Alpha;
    dst.disabledAlpha = src.DisabledAlpha;
    dst.windowPadding = src.WindowPadding;
    dst.windowRounding = src.WindowRounding;
    dst.windowBorderSize = src.WindowBorderSize;
    dst.windowBorderHoverPadding = src.WindowBorderHoverPadding;
    dst.windowMinSize = src.WindowMinSize;
    dst.windowTitleAlign = src.WindowTitleAlign;
    dst.windowMenuButtonPosition =
        static_cast<int>(src.WindowMenuButtonPosition);
    dst.childRounding = src.ChildRounding;
    dst.childBorderSize = src.ChildBorderSize;
    dst.popupRounding = src.PopupRounding;
    dst.popupBorderSize = src.PopupBorderSize;
    dst.framePadding = src.FramePadding;
    dst.frameRounding = src.FrameRounding;
    dst.frameBorderSize = src.FrameBorderSize;
    dst.itemSpacing = src.ItemSpacing;
    dst.itemInnerSpacing = src.ItemInnerSpacing;
    dst.cellPadding = src.CellPadding;
    dst.touchExtraPadding = src.TouchExtraPadding;
    dst.indentSpacing = src.IndentSpacing;
    dst.columnsMinSpacing = src.ColumnsMinSpacing;
    dst.scrollbarSize = src.ScrollbarSize;
    dst.scrollbarRounding = src.ScrollbarRounding;
    dst.scrollbarPadding = src.ScrollbarPadding;
    dst.grabMinSize = src.GrabMinSize;
    dst.grabRounding = src.GrabRounding;
    dst.logSliderDeadzone = src.LogSliderDeadzone;
    dst.imageRounding = src.ImageRounding;
    dst.imageBorderSize = src.ImageBorderSize;
    dst.tabRounding = src.TabRounding;
    dst.tabBorderSize = src.TabBorderSize;
    dst.tabBarBorderSize = src.TabBarBorderSize;
    dst.tabBarOverlineSize = src.TabBarOverlineSize;
    dst.tableAngledHeadersAngleDeg =
        src.TableAngledHeadersAngle * (180.0f / kPi);
    dst.tableAngledHeadersTextAlign = src.TableAngledHeadersTextAlign;
    dst.colorButtonPosition = static_cast<int>(src.ColorButtonPosition);
    dst.buttonTextAlign = src.ButtonTextAlign;
    dst.selectableTextAlign = src.SelectableTextAlign;
    dst.separatorSize = src.SeparatorSize;
    dst.separatorTextBorderSize = src.SeparatorTextBorderSize;
    dst.separatorTextAlign = src.SeparatorTextAlign;
    dst.separatorTextPadding = src.SeparatorTextPadding;
    dst.displayWindowPadding = src.DisplayWindowPadding;
    dst.displaySafeAreaPadding = src.DisplaySafeAreaPadding;
    dst.dockingNodeHasCloseButton = src.DockingNodeHasCloseButton;
    dst.dockingSeparatorSize = src.DockingSeparatorSize;
    dst.mouseCursorScale = src.MouseCursorScale;
    dst.antiAliasedLines = src.AntiAliasedLines;
    dst.antiAliasedLinesUseTex = src.AntiAliasedLinesUseTex;
    dst.antiAliasedFill = src.AntiAliasedFill;
    dst.curveTessellationTol = src.CurveTessellationTol;
    dst.circleTessellationMaxError = src.CircleTessellationMaxError;
    for (int i = 0; i < ImGuiCol_COUNT; ++i) {
        dst.colors[i] = src.Colors[i];
    }
    return dst;
}

void SanitizeStyleParams(UiStyleParams &s, const UiStyleParams &defaults) {
    s.alpha = SanitizeFloat(s.alpha, defaults.alpha, 0.2f, 1.0f);
    s.disabledAlpha =
        SanitizeFloat(s.disabledAlpha, defaults.disabledAlpha, 0.1f, 1.0f);
    s.windowPadding =
        SanitizeVec2(s.windowPadding, defaults.windowPadding, 0.0f, 32.0f);
    s.windowRounding =
        SanitizeFloat(s.windowRounding, defaults.windowRounding, 0.0f, 24.0f);
    s.windowBorderSize = SanitizeFloat(s.windowBorderSize,
                                       defaults.windowBorderSize, 0.0f, 4.0f);
    s.windowBorderHoverPadding =
        SanitizeFloat(s.windowBorderHoverPadding,
                      defaults.windowBorderHoverPadding, 0.0f, 16.0f);
    s.windowMinSize =
        SanitizeVec2(s.windowMinSize, defaults.windowMinSize, 16.0f, 512.0f);
    s.windowTitleAlign =
        SanitizeVec2(s.windowTitleAlign, defaults.windowTitleAlign, 0.0f, 1.0f);
    if (s.windowMenuButtonPosition != static_cast<int>(ImGuiDir_None) &&
        s.windowMenuButtonPosition != static_cast<int>(ImGuiDir_Left) &&
        s.windowMenuButtonPosition != static_cast<int>(ImGuiDir_Right)) {
        s.windowMenuButtonPosition = static_cast<int>(ImGuiDir_Left);
    }
    s.childRounding =
        SanitizeFloat(s.childRounding, defaults.childRounding, 0.0f, 24.0f);
    s.childBorderSize =
        SanitizeFloat(s.childBorderSize, defaults.childBorderSize, 0.0f, 4.0f);
    s.popupRounding =
        SanitizeFloat(s.popupRounding, defaults.popupRounding, 0.0f, 24.0f);
    s.popupBorderSize =
        SanitizeFloat(s.popupBorderSize, defaults.popupBorderSize, 0.0f, 4.0f);
    s.framePadding =
        SanitizeVec2(s.framePadding, defaults.framePadding, 0.0f, 32.0f);
    s.frameRounding =
        SanitizeFloat(s.frameRounding, defaults.frameRounding, 0.0f, 24.0f);
    s.frameBorderSize =
        SanitizeFloat(s.frameBorderSize, defaults.frameBorderSize, 0.0f, 4.0f);
    s.itemSpacing =
        SanitizeVec2(s.itemSpacing, defaults.itemSpacing, 0.0f, 32.0f);
    s.itemInnerSpacing = SanitizeVec2(s.itemInnerSpacing,
                                      defaults.itemInnerSpacing, 0.0f, 32.0f);
    s.cellPadding =
        SanitizeVec2(s.cellPadding, defaults.cellPadding, 0.0f, 32.0f);
    s.touchExtraPadding = SanitizeVec2(s.touchExtraPadding,
                                       defaults.touchExtraPadding, 0.0f, 16.0f);
    s.indentSpacing =
        SanitizeFloat(s.indentSpacing, defaults.indentSpacing, 0.0f, 64.0f);
    s.columnsMinSpacing = SanitizeFloat(
        s.columnsMinSpacing, defaults.columnsMinSpacing, 0.0f, 64.0f);
    s.scrollbarSize =
        SanitizeFloat(s.scrollbarSize, defaults.scrollbarSize, 4.0f, 32.0f);
    s.scrollbarRounding = SanitizeFloat(
        s.scrollbarRounding, defaults.scrollbarRounding, 0.0f, 24.0f);
    s.scrollbarPadding = SanitizeFloat(s.scrollbarPadding,
                                       defaults.scrollbarPadding, 0.0f, 16.0f);
    s.grabMinSize =
        SanitizeFloat(s.grabMinSize, defaults.grabMinSize, 4.0f, 32.0f);
    s.grabRounding =
        SanitizeFloat(s.grabRounding, defaults.grabRounding, 0.0f, 24.0f);
    s.logSliderDeadzone = SanitizeFloat(
        s.logSliderDeadzone, defaults.logSliderDeadzone, 0.0f, 16.0f);
    s.imageRounding =
        SanitizeFloat(s.imageRounding, defaults.imageRounding, 0.0f, 24.0f);
    s.imageBorderSize =
        SanitizeFloat(s.imageBorderSize, defaults.imageBorderSize, 0.0f, 4.0f);
    s.tabRounding =
        SanitizeFloat(s.tabRounding, defaults.tabRounding, 0.0f, 24.0f);
    s.tabBorderSize =
        SanitizeFloat(s.tabBorderSize, defaults.tabBorderSize, 0.0f, 4.0f);
    s.tabBarBorderSize = SanitizeFloat(s.tabBarBorderSize,
                                       defaults.tabBarBorderSize, 0.0f, 4.0f);
    s.tabBarOverlineSize = SanitizeFloat(
        s.tabBarOverlineSize, defaults.tabBarOverlineSize, 0.0f, 4.0f);
    s.tableAngledHeadersAngleDeg =
        SanitizeFloat(s.tableAngledHeadersAngleDeg,
                      defaults.tableAngledHeadersAngleDeg, -50.0f, 50.0f);
    s.tableAngledHeadersTextAlign =
        SanitizeVec2(s.tableAngledHeadersTextAlign,
                     defaults.tableAngledHeadersTextAlign, 0.0f, 1.0f);
    if (s.colorButtonPosition != static_cast<int>(ImGuiDir_Left) &&
        s.colorButtonPosition != static_cast<int>(ImGuiDir_Right)) {
        s.colorButtonPosition = static_cast<int>(ImGuiDir_Right);
    }
    s.buttonTextAlign =
        SanitizeVec2(s.buttonTextAlign, defaults.buttonTextAlign, 0.0f, 1.0f);
    s.selectableTextAlign = SanitizeVec2(
        s.selectableTextAlign, defaults.selectableTextAlign, 0.0f, 1.0f);
    s.separatorSize =
        SanitizeFloat(s.separatorSize, defaults.separatorSize, 0.0f, 8.0f);
    s.separatorTextBorderSize =
        SanitizeFloat(s.separatorTextBorderSize,
                      defaults.separatorTextBorderSize, 0.0f, 8.0f);
    s.separatorTextAlign = SanitizeVec2(
        s.separatorTextAlign, defaults.separatorTextAlign, 0.0f, 1.0f);
    s.separatorTextPadding = SanitizeVec2(
        s.separatorTextPadding, defaults.separatorTextPadding, 0.0f, 48.0f);
    s.displayWindowPadding = SanitizeVec2(
        s.displayWindowPadding, defaults.displayWindowPadding, 0.0f, 64.0f);
    s.displaySafeAreaPadding = SanitizeVec2(
        s.displaySafeAreaPadding, defaults.displaySafeAreaPadding, 0.0f, 64.0f);
    s.dockingSeparatorSize = SanitizeFloat(
        s.dockingSeparatorSize, defaults.dockingSeparatorSize, 0.0f, 12.0f);
    s.mouseCursorScale = SanitizeFloat(s.mouseCursorScale,
                                       defaults.mouseCursorScale, 0.5f, 3.0f);
    s.curveTessellationTol = SanitizeFloat(
        s.curveTessellationTol, defaults.curveTessellationTol, 0.1f, 10.0f);
    s.circleTessellationMaxError =
        SanitizeFloat(s.circleTessellationMaxError,
                      defaults.circleTessellationMaxError, 0.1f, 10.0f);
    for (int i = 0; i < ImGuiCol_COUNT; ++i) {
        s.colors[i] = SanitizeColor(s.colors[i], defaults.colors[i]);
    }
}

void EmitVec2(YAML::Emitter &out, const char *key, const ImVec2 &v) {
    out << YAML::Key << key << YAML::Value << YAML::Flow << YAML::BeginSeq
        << v.x << v.y << YAML::EndSeq;
}

void EmitVec4(YAML::Emitter &out, const char *key, const ImVec4 &v) {
    out << YAML::Key << key << YAML::Value << YAML::Flow << YAML::BeginSeq
        << v.x << v.y << v.z << v.w << YAML::EndSeq;
}

void ReadFloat(const YAML::Node &node, const char *key, float &outVal) {
    if (!node[key] || !node[key].IsScalar()) {
        return;
    }
    try {
        outVal = node[key].as<float>();
    } catch (...) {
    }
}

void ReadInt(const YAML::Node &node, const char *key, int &outVal) {
    if (!node[key] || !node[key].IsScalar()) {
        return;
    }
    try {
        outVal = node[key].as<int>();
    } catch (...) {
    }
}

void ReadBool(const YAML::Node &node, const char *key, bool &outVal) {
    if (!node[key] || !node[key].IsScalar()) {
        return;
    }
    try {
        outVal = node[key].as<bool>();
    } catch (...) {
    }
}

void ReadString(const YAML::Node &node, const char *key, std::string &outVal) {
    if (!node[key] || !node[key].IsScalar()) {
        return;
    }
    try {
        outVal = node[key].as<std::string>();
    } catch (...) {
    }
}

void ReadVec2(const YAML::Node &node, const char *key, ImVec2 &outVal) {
    const YAML::Node seq = node[key];
    if (!seq || !seq.IsSequence() || seq.size() != 2) {
        return;
    }
    try {
        outVal.x = seq[0].as<float>();
        outVal.y = seq[1].as<float>();
    } catch (...) {
    }
}

void ReadVec4(const YAML::Node &node, ImVec4 &outVal) {
    if (!node || !node.IsSequence() || node.size() != 4) {
        return;
    }
    try {
        outVal.x = node[0].as<float>();
        outVal.y = node[1].as<float>();
        outVal.z = node[2].as<float>();
        outVal.w = node[3].as<float>();
    } catch (...) {
    }
}

std::string SerializeThemeToYaml(const UiThemeData &theme) {
    YAML::Emitter out;
    out << YAML::BeginMap;
    out << YAML::Key << "schema_version" << YAML::Value << theme.schemaVersion;
    out << YAML::Key << "preset_name" << YAML::Value << theme.activePresetName;

    out << YAML::Key << "font" << YAML::Value << YAML::BeginMap;
    out << YAML::Key << "source" << YAML::Value
        << FontSourceToString(theme.font.source);
    out << YAML::Key << "path" << YAML::Value << theme.font.fontPath;
    out << YAML::Key << "weight" << YAML::Value << theme.font.fontWeight;
    out << YAML::Key << "face_index" << YAML::Value << theme.font.fontFaceIndex;
    out << YAML::Key << "size_px" << YAML::Value << theme.font.fontSizePx;
    out << YAML::Key << "ui_scale" << YAML::Value << theme.font.uiScale;
    out << YAML::EndMap;

    const UiStyleParams &s = theme.style;
    out << YAML::Key << "style" << YAML::Value << YAML::BeginMap;
    out << YAML::Key << "alpha" << YAML::Value << s.alpha;
    out << YAML::Key << "disabled_alpha" << YAML::Value << s.disabledAlpha;
    EmitVec2(out, "window_padding", s.windowPadding);
    out << YAML::Key << "window_rounding" << YAML::Value << s.windowRounding;
    out << YAML::Key << "window_border_size" << YAML::Value
        << s.windowBorderSize;
    out << YAML::Key << "window_border_hover_padding" << YAML::Value
        << s.windowBorderHoverPadding;
    EmitVec2(out, "window_min_size", s.windowMinSize);
    EmitVec2(out, "window_title_align", s.windowTitleAlign);
    out << YAML::Key << "window_menu_button_position" << YAML::Value
        << s.windowMenuButtonPosition;
    out << YAML::Key << "child_rounding" << YAML::Value << s.childRounding;
    out << YAML::Key << "child_border_size" << YAML::Value << s.childBorderSize;
    out << YAML::Key << "popup_rounding" << YAML::Value << s.popupRounding;
    out << YAML::Key << "popup_border_size" << YAML::Value << s.popupBorderSize;
    EmitVec2(out, "frame_padding", s.framePadding);
    out << YAML::Key << "frame_rounding" << YAML::Value << s.frameRounding;
    out << YAML::Key << "frame_border_size" << YAML::Value << s.frameBorderSize;
    EmitVec2(out, "item_spacing", s.itemSpacing);
    EmitVec2(out, "item_inner_spacing", s.itemInnerSpacing);
    EmitVec2(out, "cell_padding", s.cellPadding);
    EmitVec2(out, "touch_extra_padding", s.touchExtraPadding);
    out << YAML::Key << "indent_spacing" << YAML::Value << s.indentSpacing;
    out << YAML::Key << "columns_min_spacing" << YAML::Value
        << s.columnsMinSpacing;
    out << YAML::Key << "scrollbar_size" << YAML::Value << s.scrollbarSize;
    out << YAML::Key << "scrollbar_rounding" << YAML::Value
        << s.scrollbarRounding;
    out << YAML::Key << "scrollbar_padding" << YAML::Value
        << s.scrollbarPadding;
    out << YAML::Key << "grab_min_size" << YAML::Value << s.grabMinSize;
    out << YAML::Key << "grab_rounding" << YAML::Value << s.grabRounding;
    out << YAML::Key << "log_slider_deadzone" << YAML::Value
        << s.logSliderDeadzone;
    out << YAML::Key << "image_rounding" << YAML::Value << s.imageRounding;
    out << YAML::Key << "image_border_size" << YAML::Value << s.imageBorderSize;
    out << YAML::Key << "tab_rounding" << YAML::Value << s.tabRounding;
    out << YAML::Key << "tab_border_size" << YAML::Value << s.tabBorderSize;
    out << YAML::Key << "tab_bar_border_size" << YAML::Value
        << s.tabBarBorderSize;
    out << YAML::Key << "tab_bar_overline_size" << YAML::Value
        << s.tabBarOverlineSize;
    out << YAML::Key << "table_angled_headers_angle" << YAML::Value
        << s.tableAngledHeadersAngleDeg;
    EmitVec2(out, "table_angled_headers_text_align",
             s.tableAngledHeadersTextAlign);
    out << YAML::Key << "color_button_position" << YAML::Value
        << s.colorButtonPosition;
    EmitVec2(out, "button_text_align", s.buttonTextAlign);
    EmitVec2(out, "selectable_text_align", s.selectableTextAlign);
    out << YAML::Key << "separator_size" << YAML::Value << s.separatorSize;
    out << YAML::Key << "separator_text_border_size" << YAML::Value
        << s.separatorTextBorderSize;
    EmitVec2(out, "separator_text_align", s.separatorTextAlign);
    EmitVec2(out, "separator_text_padding", s.separatorTextPadding);
    EmitVec2(out, "display_window_padding", s.displayWindowPadding);
    EmitVec2(out, "display_safe_area_padding", s.displaySafeAreaPadding);
    out << YAML::Key << "docking_node_has_close_button" << YAML::Value
        << s.dockingNodeHasCloseButton;
    out << YAML::Key << "docking_separator_size" << YAML::Value
        << s.dockingSeparatorSize;
    out << YAML::Key << "mouse_cursor_scale" << YAML::Value
        << s.mouseCursorScale;
    out << YAML::Key << "anti_aliased_lines" << YAML::Value
        << s.antiAliasedLines;
    out << YAML::Key << "anti_aliased_lines_use_tex" << YAML::Value
        << s.antiAliasedLinesUseTex;
    out << YAML::Key << "anti_aliased_fill" << YAML::Value << s.antiAliasedFill;
    out << YAML::Key << "curve_tessellation_tol" << YAML::Value
        << s.curveTessellationTol;
    out << YAML::Key << "circle_tessellation_max_error" << YAML::Value
        << s.circleTessellationMaxError;

    out << YAML::Key << "colors" << YAML::Value << YAML::BeginMap;
    for (int i = 0; i < ImGuiCol_COUNT; ++i) {
        const char *colName = ImGui::GetStyleColorName(i);
        if (colName) {
            EmitVec4(out, colName, s.colors[i]);
        }
    }
    out << YAML::EndMap; // colors
    out << YAML::EndMap; // style
    out << YAML::EndMap; // root

    return std::string(out.c_str()) + "\n";
}

void DeserializeThemeFromYaml(const YAML::Node &root, UiThemeData &outTheme,
                              std::string *outWarning) {
    outTheme = UiThemeManager::MakeEngineDefaultTheme();
    if (!root || !root.IsMap()) {
        return;
    }

    int schemaVersion = 1;
    ReadInt(root, "schema_version", schemaVersion);
    if (schemaVersion > 1) {
        if (outWarning) {
            *outWarning = "Theme YAML schema_version (" +
                          std::to_string(schemaVersion) +
                          ") is newer than supported (1); loading best-effort.";
        }
    }
    outTheme.schemaVersion = 1;

    std::string presetName = UiThemeManager::kPresetEngineDefault;
    ReadString(root, "preset_name", presetName);
    if (presetName.empty()) {
        presetName = UiThemeManager::kPresetEngineDefault;
    }
    outTheme.activePresetName = presetName;

    if (IsBuiltinPresetName(presetName)) {
        outTheme.style = UiThemeManager::MakeBuiltinStyle(presetName);
    }

    if (const YAML::Node fontNode = root["font"];
        fontNode && fontNode.IsMap()) {
        std::string sourceStr;
        ReadString(fontNode, "source", sourceStr);
        if (!sourceStr.empty()) {
            outTheme.font.source = FontSourceFromString(sourceStr);
        }
        ReadString(fontNode, "path", outTheme.font.fontPath);
        ReadInt(fontNode, "weight", outTheme.font.fontWeight);
        ReadInt(fontNode, "face_index", outTheme.font.fontFaceIndex);
        ReadFloat(fontNode, "size_px", outTheme.font.fontSizePx);
        ReadFloat(fontNode, "ui_scale", outTheme.font.uiScale);
    }

    if (const YAML::Node styleNode = root["style"];
        styleNode && styleNode.IsMap()) {
        UiStyleParams &s = outTheme.style;
        ReadFloat(styleNode, "alpha", s.alpha);
        ReadFloat(styleNode, "disabled_alpha", s.disabledAlpha);
        ReadVec2(styleNode, "window_padding", s.windowPadding);
        ReadFloat(styleNode, "window_rounding", s.windowRounding);
        ReadFloat(styleNode, "window_border_size", s.windowBorderSize);
        ReadFloat(styleNode, "window_border_hover_padding",
                  s.windowBorderHoverPadding);
        ReadVec2(styleNode, "window_min_size", s.windowMinSize);
        ReadVec2(styleNode, "window_title_align", s.windowTitleAlign);
        ReadInt(styleNode, "window_menu_button_position",
                s.windowMenuButtonPosition);
        ReadFloat(styleNode, "child_rounding", s.childRounding);
        ReadFloat(styleNode, "child_border_size", s.childBorderSize);
        ReadFloat(styleNode, "popup_rounding", s.popupRounding);
        ReadFloat(styleNode, "popup_border_size", s.popupBorderSize);
        ReadVec2(styleNode, "frame_padding", s.framePadding);
        ReadFloat(styleNode, "frame_rounding", s.frameRounding);
        ReadFloat(styleNode, "frame_border_size", s.frameBorderSize);
        ReadVec2(styleNode, "item_spacing", s.itemSpacing);
        ReadVec2(styleNode, "item_inner_spacing", s.itemInnerSpacing);
        ReadVec2(styleNode, "cell_padding", s.cellPadding);
        ReadVec2(styleNode, "touch_extra_padding", s.touchExtraPadding);
        ReadFloat(styleNode, "indent_spacing", s.indentSpacing);
        ReadFloat(styleNode, "columns_min_spacing", s.columnsMinSpacing);
        ReadFloat(styleNode, "scrollbar_size", s.scrollbarSize);
        ReadFloat(styleNode, "scrollbar_rounding", s.scrollbarRounding);
        ReadFloat(styleNode, "scrollbar_padding", s.scrollbarPadding);
        ReadFloat(styleNode, "grab_min_size", s.grabMinSize);
        ReadFloat(styleNode, "grab_rounding", s.grabRounding);
        ReadFloat(styleNode, "log_slider_deadzone", s.logSliderDeadzone);
        ReadFloat(styleNode, "image_rounding", s.imageRounding);
        ReadFloat(styleNode, "image_border_size", s.imageBorderSize);
        ReadFloat(styleNode, "tab_rounding", s.tabRounding);
        ReadFloat(styleNode, "tab_border_size", s.tabBorderSize);
        ReadFloat(styleNode, "tab_bar_border_size", s.tabBarBorderSize);
        ReadFloat(styleNode, "tab_bar_overline_size", s.tabBarOverlineSize);
        ReadFloat(styleNode, "table_angled_headers_angle",
                  s.tableAngledHeadersAngleDeg);
        ReadVec2(styleNode, "table_angled_headers_text_align",
                 s.tableAngledHeadersTextAlign);
        ReadInt(styleNode, "color_button_position", s.colorButtonPosition);
        ReadVec2(styleNode, "button_text_align", s.buttonTextAlign);
        ReadVec2(styleNode, "selectable_text_align", s.selectableTextAlign);
        ReadFloat(styleNode, "separator_size", s.separatorSize);
        ReadFloat(styleNode, "separator_text_border_size",
                  s.separatorTextBorderSize);
        ReadVec2(styleNode, "separator_text_align", s.separatorTextAlign);
        ReadVec2(styleNode, "separator_text_padding", s.separatorTextPadding);
        ReadVec2(styleNode, "display_window_padding", s.displayWindowPadding);
        ReadVec2(styleNode, "display_safe_area_padding",
                 s.displaySafeAreaPadding);
        ReadBool(styleNode, "docking_node_has_close_button",
                 s.dockingNodeHasCloseButton);
        ReadFloat(styleNode, "docking_separator_size", s.dockingSeparatorSize);
        ReadFloat(styleNode, "mouse_cursor_scale", s.mouseCursorScale);
        ReadBool(styleNode, "anti_aliased_lines", s.antiAliasedLines);
        ReadBool(styleNode, "anti_aliased_lines_use_tex",
                 s.antiAliasedLinesUseTex);
        ReadBool(styleNode, "anti_aliased_fill", s.antiAliasedFill);
        ReadFloat(styleNode, "curve_tessellation_tol", s.curveTessellationTol);
        ReadFloat(styleNode, "circle_tessellation_max_error",
                  s.circleTessellationMaxError);

        if (const YAML::Node colorsNode = styleNode["colors"];
            colorsNode && colorsNode.IsMap()) {
            for (int i = 0; i < ImGuiCol_COUNT; ++i) {
                const char *colName = ImGui::GetStyleColorName(i);
                if (colName && colorsNode[colName]) {
                    ReadVec4(colorsNode[colName], s.colors[i]);
                }
            }
        }
    }

    UiThemeManager::SanitizeTheme(outTheme);
    // Hand-edited YAML protection: prevent invisible text on startup.
    if (outTheme.style.colors[ImGuiCol_Text].w < 0.2f) {
        outTheme.style.colors[ImGuiCol_Text].w = 0.2f;
    }
}

bool LoadThemeFromFile(const std::filesystem::path &path, UiThemeData &outTheme,
                       std::string *outError) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream.is_open()) {
        SetError(outError, "Failed to open theme file: " +
                               FileOperations::PathToUtf8(path));
        return false;
    }
    std::ostringstream ss;
    ss << stream.rdbuf();

    try {
        const YAML::Node root = YAML::Load(ss.str());
        std::string warning;
        DeserializeThemeFromYaml(root, outTheme, &warning);
        if (!warning.empty()) {
            EngineCore::Log::Write(EngineCore::Log::Level::Warning,
                                   "UiThemeManager: " + warning);
        }
        return true;
    } catch (const std::exception &e) {
        SetError(outError, std::string("YAML parse error: ") + e.what());
        return false;
    }
}

bool HasValidFontMagicHeader(const std::filesystem::path &path,
                             std::string &outFailReason) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec) {
        outFailReason = "Font file does not exist or is not a regular file";
        return false;
    }
    const std::uintmax_t fileSize = std::filesystem::file_size(path, ec);
    if (ec || fileSize <= 100) {
        outFailReason = "Font file is too small or unreadable";
        return false;
    }

    std::ifstream stream(path, std::ios::binary);
    if (!stream.is_open()) {
        outFailReason = "Failed to open font file";
        return false;
    }

    unsigned char header[4]{};
    stream.read(reinterpret_cast<char *>(header), 4);
    if (stream.gcount() != 4) {
        outFailReason = "Failed to read font file header";
        return false;
    }

    const bool isTtf = (header[0] == 0x00 && header[1] == 0x01 &&
                        header[2] == 0x00 && header[3] == 0x00) ||
                       (header[0] == 't' && header[1] == 'r' &&
                        header[2] == 'u' && header[3] == 'e');
    const bool isOtf = (header[0] == 'O' && header[1] == 'T' &&
                        header[2] == 'T' && header[3] == 'O');
    const bool isTtc = (header[0] == 't' && header[1] == 't' &&
                        header[2] == 'c' && header[3] == 'f');

    if (!isTtf && !isOtf && !isTtc) {
        outFailReason = "Unsupported or corrupted font header";
        return false;
    }
    return true;
}

ImFont *TryLoadFontFile(ImGuiIO &io, const std::filesystem::path &path,
                        int faceIndex, std::string &outFailReason) {
    if (path.empty()) {
        outFailReason = "Font path is empty";
        return nullptr;
    }
    if (!HasValidFontMagicHeader(path, outFailReason)) {
        return nullptr;
    }

    ImFontConfig cfg;
    cfg.Flags |= ImFontFlags_NoLoadError;
    cfg.FontNo = static_cast<ImU32>(std::max(0, faceIndex));

    const std::string utf8Path = FileOperations::PathToUtf8(path);
    ImFont *font = io.Fonts->AddFontFromFileTTF(utf8Path.c_str(), 0.0f, &cfg);
    if (!font) {
        outFailReason = "ImGui AddFontFromFileTTF returned null";
        return nullptr;
    }
    return font;
}

std::string FormatFontWeightLabel(int weight) {
    switch (weight) {
    case 100:
        return "Thin (100)";
    case 200:
        return "ExtraLight (200)";
    case 300:
        return "Light (300)";
    case 350:
        return "SemiLight (350)";
    case 400:
        return "Regular (400)";
    case 500:
        return "Medium (500)";
    case 600:
        return "SemiBold (600)";
    case 700:
        return "Bold (700)";
    case 800:
        return "ExtraBold (800)";
    case 900:
        return "Black (900)";
    case 950:
        return "ExtraBlack (950)";
    default:
        return "Weight (" + std::to_string(weight) + ")";
    }
}

std::string GetLocalizedFamilyName(IDWriteLocalizedStrings *names) {
    if (!names) {
        return {};
    }
    UINT32 index = 0;
    BOOL exists = FALSE;
    if (FAILED(names->FindLocaleName(L"ja-jp", &index, &exists)) || !exists) {
        if (FAILED(names->FindLocaleName(L"en-us", &index, &exists)) ||
            !exists) {
            index = 0;
        }
    }
    if (names->GetCount() == 0) {
        return {};
    }

    UINT32 len = 0;
    if (FAILED(names->GetStringLength(index, &len)) || len == 0) {
        return {};
    }
    std::wstring wide(static_cast<size_t>(len) + 1, L'\0');
    if (FAILED(names->GetString(index, wide.data(), len + 1))) {
        return {};
    }
    wide.resize(len);
    return FileOperations::WideToUtf8(wide);
}

bool EnumerateFontsWithDirectWrite(std::vector<SystemFontFamily> &outFamilies) {
    using Microsoft::WRL::ComPtr;

    ComPtr<IDWriteFactory> factory;
    if (FAILED(DWriteCreateFactory(
            DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown **>(factory.GetAddressOf()))) ||
        !factory) {
        return false;
    }

    ComPtr<IDWriteFontCollection> collection;
    if (FAILED(factory->GetSystemFontCollection(&collection, TRUE)) ||
        !collection) {
        return false;
    }

    const UINT32 familyCount = collection->GetFontFamilyCount();
    outFamilies.reserve(familyCount);

    for (UINT32 fi = 0; fi < familyCount; ++fi) {
        ComPtr<IDWriteFontFamily> dwFamily;
        if (FAILED(collection->GetFontFamily(fi, &dwFamily)) || !dwFamily) {
            continue;
        }

        ComPtr<IDWriteLocalizedStrings> names;
        if (FAILED(dwFamily->GetFamilyNames(&names)) || !names) {
            continue;
        }
        const std::string familyName = GetLocalizedFamilyName(names.Get());
        if (familyName.empty()) {
            continue;
        }

        struct Candidate {
            SystemFontVariant variant;
            int stretchDiff = 0;
        };
        std::vector<Candidate> candidates;

        const UINT32 fontCount = dwFamily->GetFontCount();
        for (UINT32 i = 0; i < fontCount; ++i) {
            ComPtr<IDWriteFont> dwFont;
            if (FAILED(dwFamily->GetFont(i, &dwFont)) || !dwFont) {
                continue;
            }
            // Skip synthetic bold/italic because stb_truetype cannot simulate.
            if (dwFont->GetSimulations() != DWRITE_FONT_SIMULATIONS_NONE) {
                continue;
            }
            if (dwFont->GetStyle() != DWRITE_FONT_STYLE_NORMAL) {
                continue;
            }

            ComPtr<IDWriteFontFace> dwFace;
            if (FAILED(dwFont->CreateFontFace(&dwFace)) || !dwFace) {
                continue;
            }
            const DWRITE_FONT_FACE_TYPE faceType = dwFace->GetType();
            if (faceType != DWRITE_FONT_FACE_TYPE_TRUETYPE &&
                faceType != DWRITE_FONT_FACE_TYPE_TRUETYPE_COLLECTION &&
                faceType != DWRITE_FONT_FACE_TYPE_CFF) {
                continue;
            }

            UINT32 fileCount = 0;
            if (FAILED(dwFace->GetFiles(&fileCount, nullptr)) ||
                fileCount == 0) {
                continue;
            }
            std::vector<IDWriteFontFile *> rawFiles(fileCount, nullptr);
            if (FAILED(dwFace->GetFiles(&fileCount, rawFiles.data()))) {
                continue;
            }

            ComPtr<IDWriteFontFile> fontFile;
            fontFile.Attach(rawFiles[0]);
            for (UINT32 k = 1; k < fileCount; ++k) {
                if (rawFiles[k]) {
                    rawFiles[k]->Release();
                }
            }

            const void *refKey = nullptr;
            UINT32 refKeySize = 0;
            if (FAILED(fontFile->GetReferenceKey(&refKey, &refKeySize)) ||
                !refKey) {
                continue;
            }

            ComPtr<IDWriteFontFileLoader> loader;
            if (FAILED(fontFile->GetLoader(&loader)) || !loader) {
                continue;
            }
            ComPtr<IDWriteLocalFontFileLoader> localLoader;
            if (FAILED(loader.As(&localLoader)) || !localLoader) {
                continue;
            }

            UINT32 pathLen = 0;
            if (FAILED(localLoader->GetFilePathLengthFromKey(refKey, refKeySize,
                                                             &pathLen)) ||
                pathLen == 0) {
                continue;
            }
            std::wstring widePath(static_cast<size_t>(pathLen) + 1, L'\0');
            if (FAILED(localLoader->GetFilePathFromKey(
                    refKey, refKeySize, widePath.data(), pathLen + 1))) {
                continue;
            }
            widePath.resize(pathLen);

            const std::filesystem::path fsPath(widePath);
            const std::string extLower =
                ToLowerAscii(FileOperations::PathToUtf8(fsPath.extension()));
            if (extLower != ".ttf" && extLower != ".otf" &&
                extLower != ".ttc") {
                continue;
            }

            const int weight = static_cast<int>(dwFont->GetWeight());
            const int faceIndex = static_cast<int>(dwFace->GetIndex());
            const int stretchDiff =
                std::abs(static_cast<int>(dwFont->GetStretch()) -
                         static_cast<int>(DWRITE_FONT_STRETCH_NORMAL));

            Candidate cand;
            cand.variant.weight = weight;
            cand.variant.weightLabel = FormatFontWeightLabel(weight);
            cand.variant.fullPathUtf8 = FileOperations::PathToUtf8(fsPath);
            cand.variant.faceIndex = faceIndex;
            cand.stretchDiff = stretchDiff;

            bool replaced = false;
            bool duplicate = false;
            for (auto &existing : candidates) {
                if (existing.variant.weight == weight) {
                    duplicate = true;
                    if (cand.stretchDiff < existing.stretchDiff) {
                        existing = std::move(cand);
                        replaced = true;
                    }
                    break;
                }
            }
            if (!duplicate && !replaced) {
                candidates.push_back(std::move(cand));
            }
        }

        if (candidates.empty()) {
            continue;
        }

        SystemFontFamily fam;
        fam.familyName = familyName;
        fam.variants.reserve(candidates.size());
        for (auto &c : candidates) {
            fam.variants.push_back(std::move(c.variant));
        }
        std::sort(fam.variants.begin(), fam.variants.end(),
                  [](const SystemFontVariant &a, const SystemFontVariant &b) {
                      return a.weight < b.weight;
                  });
        outFamilies.push_back(std::move(fam));
    }

    std::sort(outFamilies.begin(), outFamilies.end(),
              [](const SystemFontFamily &a, const SystemFontFamily &b) {
                  const std::string la = ToLowerAscii(a.familyName);
                  const std::string lb = ToLowerAscii(b.familyName);
                  if (la != lb) {
                      return la < lb;
                  }
                  return a.familyName < b.familyName;
              });
    return !outFamilies.empty();
}

void ScanFontsDirectory(const std::filesystem::path &dir,
                        std::vector<SystemFontEntry> &outEntries) {
    std::error_code ec;
    if (dir.empty() || !std::filesystem::exists(dir, ec) ||
        !std::filesystem::is_directory(dir, ec)) {
        return;
    }

    for (const auto &entry : std::filesystem::directory_iterator(
             dir, std::filesystem::directory_options::skip_permission_denied,
             ec)) {
        if (ec) {
            continue;
        }
        std::error_code fileEc;
        if (!entry.is_regular_file(fileEc) || fileEc) {
            continue;
        }
        const std::filesystem::path &p = entry.path();
        const std::string extLower =
            ToLowerAscii(FileOperations::PathToUtf8(p.extension()));
        if (extLower != ".ttf" && extLower != ".otf" && extLower != ".ttc") {
            continue;
        }
        const std::string stemUtf8 = FileOperations::PathToUtf8(p.stem());
        const std::string extNoDot = extLower.substr(1);
        SystemFontEntry item;
        item.displayName = stemUtf8 + " (" + extNoDot + ")";
        item.fullPathUtf8 = FileOperations::PathToUtf8(p);
        outEntries.push_back(std::move(item));
    }
}

} // namespace

void UiThemeManager::Initialize() {
    const std::filesystem::path themePath = GetThemeFilePath();
    EngineCore::Log::Write(EngineCore::Log::Level::Info,
                           "UiThemeManager: theme file path = " +
                               FileOperations::PathToUtf8(themePath));

    m_SafeModeTriggered = false;
    const bool shiftDown = (GetAsyncKeyState(VK_LSHIFT) & 0x8000) != 0;
    const bool ctrlDown = (GetAsyncKeyState(VK_LCONTROL) & 0x8000) != 0;

    if (shiftDown && ctrlDown) {
        m_SafeModeTriggered = true;
        m_WorkingTheme = MakeEngineDefaultTheme();
        EngineCore::Log::Write(
            EngineCore::Log::Level::Warning,
            "UiThemeManager: Safe mode triggered (Left Shift + Left Ctrl). "
            "Starting with Engine Default.");
    } else {
        std::error_code ec;
        if (std::filesystem::exists(themePath, ec) && !ec) {
            std::string loadError;
            if (!LoadThemeFromFile(themePath, m_WorkingTheme, &loadError)) {
                EngineCore::Log::Write(
                    EngineCore::Log::Level::Error,
                    "UiThemeManager: Failed to load ui_theme.yaml (" +
                        loadError + "). Falling back to Engine Default.");
                m_WorkingTheme = MakeEngineDefaultTheme();
            }
        } else {
            m_WorkingTheme = MakeEngineDefaultTheme();
        }
    }

    SanitizeTheme(m_WorkingTheme);
    m_SavedTheme = m_WorkingTheme;

    ApplyWorkingStyleImmediate();
    m_PendingFontReload = true;
    ProcessPendingFontReload();
    RefreshCustomPresets();
    RefreshSystemFonts();
}

bool UiThemeManager::IsDirty() const {
    return !ThemesEqual(m_WorkingTheme, m_SavedTheme);
}

void UiThemeManager::ApplyWorkingStyleImmediate() {
    SanitizeTheme(m_WorkingTheme);

    ImGuiStyle &dst = ImGui::GetStyle();
    const UiStyleParams &src = m_WorkingTheme.style;

    dst.Alpha = src.alpha;
    dst.DisabledAlpha = src.disabledAlpha;
    dst.WindowPadding = src.windowPadding;
    dst.WindowRounding = src.windowRounding;
    dst.WindowBorderSize = src.windowBorderSize;
    dst.WindowBorderHoverPadding = src.windowBorderHoverPadding;
    dst.WindowMinSize = src.windowMinSize;
    dst.WindowTitleAlign = src.windowTitleAlign;
    dst.WindowMenuButtonPosition =
        static_cast<ImGuiDir>(src.windowMenuButtonPosition);
    dst.ChildRounding = src.childRounding;
    dst.ChildBorderSize = src.childBorderSize;
    dst.PopupRounding = src.popupRounding;
    dst.PopupBorderSize = src.popupBorderSize;
    dst.FramePadding = src.framePadding;
    dst.FrameRounding = src.frameRounding;
    dst.FrameBorderSize = src.frameBorderSize;
    dst.ItemSpacing = src.itemSpacing;
    dst.ItemInnerSpacing = src.itemInnerSpacing;
    dst.CellPadding = src.cellPadding;
    dst.TouchExtraPadding = src.touchExtraPadding;
    dst.IndentSpacing = src.indentSpacing;
    dst.ColumnsMinSpacing = src.columnsMinSpacing;
    dst.ScrollbarSize = src.scrollbarSize;
    dst.ScrollbarRounding = src.scrollbarRounding;
    dst.ScrollbarPadding = src.scrollbarPadding;
    dst.GrabMinSize = src.grabMinSize;
    dst.GrabRounding = src.grabRounding;
    dst.LogSliderDeadzone = src.logSliderDeadzone;
    dst.ImageRounding = src.imageRounding;
    dst.ImageBorderSize = src.imageBorderSize;
    dst.TabRounding = src.tabRounding;
    dst.TabBorderSize = src.tabBorderSize;
    dst.TabBarBorderSize = src.tabBarBorderSize;
    dst.TabBarOverlineSize = src.tabBarOverlineSize;
    dst.TableAngledHeadersAngle =
        src.tableAngledHeadersAngleDeg * (kPi / 180.0f);
    dst.TableAngledHeadersTextAlign = src.tableAngledHeadersTextAlign;
    dst.ColorButtonPosition = static_cast<ImGuiDir>(src.colorButtonPosition);
    dst.ButtonTextAlign = src.buttonTextAlign;
    dst.SelectableTextAlign = src.selectableTextAlign;
    dst.SeparatorSize = src.separatorSize;
    dst.SeparatorTextBorderSize = src.separatorTextBorderSize;
    dst.SeparatorTextAlign = src.separatorTextAlign;
    dst.SeparatorTextPadding = src.separatorTextPadding;
    dst.DisplayWindowPadding = src.displayWindowPadding;
    dst.DisplaySafeAreaPadding = src.displaySafeAreaPadding;
    dst.DockingNodeHasCloseButton = src.dockingNodeHasCloseButton;
    dst.DockingSeparatorSize = src.dockingSeparatorSize;
    dst.MouseCursorScale = src.mouseCursorScale;
    dst.AntiAliasedLines = src.antiAliasedLines;
    dst.AntiAliasedLinesUseTex = src.antiAliasedLinesUseTex;
    dst.AntiAliasedFill = src.antiAliasedFill;
    dst.CurveTessellationTol = src.curveTessellationTol;
    dst.CircleTessellationMaxError = src.circleTessellationMaxError;

    for (int i = 0; i < ImGuiCol_COUNT; ++i) {
        dst.Colors[i] = src.colors[i];
    }

    dst.FontSizeBase = m_WorkingTheme.font.fontSizePx;
    dst.FontScaleMain = m_WorkingTheme.font.uiScale;
}

void UiThemeManager::RequestFontReload() { m_PendingFontReload = true; }

void UiThemeManager::ProcessPendingFontReload() {
    if (!m_PendingFontReload) {
        return;
    }
    m_PendingFontReload = false;
    m_FontFallbackWarning.clear();

    ImGuiIO &io = ImGui::GetIO();
    if (!m_BuiltinFont) {
        m_BuiltinFont = io.Fonts->AddFontDefault();
    }

    ImFont *newFont = nullptr;
    const FontSettings &fontCfg = m_WorkingTheme.font;

    if (fontCfg.source == FontSourceType::ImGuiBuiltin) {
        newFont = m_BuiltinFont;
    } else if (fontCfg.source == FontSourceType::BundledDefault) {
        std::string failReason;
        const std::filesystem::path bundledPath =
            GetBundledFontPath(fontCfg.fontWeight);
        newFont = TryLoadFontFile(io, bundledPath, 0, failReason);
        if (!newFont && fontCfg.fontWeight >= 600) {
            std::string regFailReason;
            newFont =
                TryLoadFontFile(io, GetBundledFontPath(400), 0, regFailReason);
            if (newFont) {
                m_FontFallbackWarning =
                    "Bundled bold font failed to load (" + failReason +
                    "); falling back to bundled regular font.";
                EngineCore::Log::Write(EngineCore::Log::Level::Warning,
                                       "UiThemeManager: " +
                                           m_FontFallbackWarning);
            }
        }
        if (!newFont) {
            m_FontFallbackWarning = "Bundled default font failed to load (" +
                                    failReason +
                                    "); falling back to ImGui builtin font.";
            EngineCore::Log::Write(EngineCore::Log::Level::Warning,
                                   "UiThemeManager: " + m_FontFallbackWarning);
            newFont = m_BuiltinFont;
        }
    } else {
        std::string failReason;
        const std::filesystem::path customPath =
            FileOperations::PathFromUtf8(fontCfg.fontPath);
        newFont =
            TryLoadFontFile(io, customPath, fontCfg.fontFaceIndex, failReason);
        if (!newFont) {
            std::string bundledFailReason;
            const std::filesystem::path bundledPath = GetBundledFontPath(400);
            ImFont *bundledFont =
                TryLoadFontFile(io, bundledPath, 0, bundledFailReason);
            if (bundledFont) {
                m_FontFallbackWarning =
                    "Font '" + fontCfg.fontPath + "' failed to load (" +
                    failReason + "); falling back to bundled default font.";
                newFont = bundledFont;
            } else {
                m_FontFallbackWarning =
                    "Font '" + fontCfg.fontPath + "' failed to load (" +
                    failReason + ") and bundled font fallback also failed (" +
                    bundledFailReason +
                    "); falling back to ImGui builtin font.";
                newFont = m_BuiltinFont;
            }
            EngineCore::Log::Write(EngineCore::Log::Level::Warning,
                                   "UiThemeManager: " + m_FontFallbackWarning);
        }
    }

    if (!newFont) {
        newFont = m_BuiltinFont;
    }

    ImFont *oldCustomFont = m_LoadedCustomFont;
    io.FontDefault = newFont;
    if (oldCustomFont && oldCustomFont != newFont &&
        oldCustomFont != m_BuiltinFont) {
        io.Fonts->RemoveFont(oldCustomFont);
    }
    m_LoadedCustomFont = (newFont != m_BuiltinFont) ? newFont : nullptr;

    ImGui::GetStyle().FontSizeBase = m_WorkingTheme.font.fontSizePx;
}

bool UiThemeManager::SaveWorkingTheme(std::string *outError) {
    if ((m_WorkingTheme.font.source == FontSourceType::SystemFont ||
         m_WorkingTheme.font.source == FontSourceType::CustomFile) &&
        m_WorkingTheme.font.fontPath.empty()) {
        SetError(outError, "Please select a font file before saving.");
        return false;
    }
    SanitizeTheme(m_WorkingTheme);
    const std::string yamlText = SerializeThemeToYaml(m_WorkingTheme);
    if (!FileOperations::WriteTextFileUtf8(GetThemeFilePath(), yamlText,
                                           outError)) {
        return false;
    }
    m_SavedTheme = m_WorkingTheme;
    return true;
}

void UiThemeManager::RevertToSaved() {
    const bool fontChanged =
        (m_WorkingTheme.font.source != m_SavedTheme.font.source) ||
        (m_WorkingTheme.font.fontPath != m_SavedTheme.font.fontPath) ||
        (m_WorkingTheme.font.fontWeight != m_SavedTheme.font.fontWeight) ||
        (m_WorkingTheme.font.fontFaceIndex != m_SavedTheme.font.fontFaceIndex);
    m_WorkingTheme = m_SavedTheme;
    ApplyWorkingStyleImmediate();
    if (fontChanged) {
        RequestFontReload();
    }
}

void UiThemeManager::ResetWorkingToEngineDefault() {
    const UiThemeData defaultTheme = MakeEngineDefaultTheme();
    const bool fontChanged =
        (m_WorkingTheme.font.source != defaultTheme.font.source) ||
        (m_WorkingTheme.font.fontPath != defaultTheme.font.fontPath) ||
        (m_WorkingTheme.font.fontWeight != defaultTheme.font.fontWeight) ||
        (m_WorkingTheme.font.fontFaceIndex != defaultTheme.font.fontFaceIndex);
    m_WorkingTheme = defaultTheme;
    ApplyWorkingStyleImmediate();
    if (fontChanged) {
        RequestFontReload();
    }
}

std::vector<std::string> UiThemeManager::GetBuiltinPresetNames() {
    return {kPresetEngineDefault, kPresetImGuiDark, kPresetImGuiLight,
            kPresetImGuiClassic};
}

bool UiThemeManager::IsBuiltinOrReservedPresetName(const std::string &name) {
    return EqualsIgnoreCase(name, kPresetEngineDefault) ||
           EqualsIgnoreCase(name, kPresetImGuiDark) ||
           EqualsIgnoreCase(name, kPresetImGuiLight) ||
           EqualsIgnoreCase(name, kPresetImGuiClassic) ||
           EqualsIgnoreCase(name, kPresetCustom);
}

void UiThemeManager::RefreshCustomPresets() {
    m_CustomPresetNames.clear();

    const std::filesystem::path dir = GetCustomThemesDirPath();
    std::error_code ec;
    if (!std::filesystem::exists(dir, ec) ||
        !std::filesystem::is_directory(dir, ec)) {
        return;
    }

    for (const auto &entry : std::filesystem::directory_iterator(
             dir, std::filesystem::directory_options::skip_permission_denied,
             ec)) {
        if (ec) {
            continue;
        }
        std::error_code fileEc;
        if (!entry.is_regular_file(fileEc) || fileEc) {
            continue;
        }
        const std::filesystem::path &p = entry.path();
        if (ToLowerAscii(FileOperations::PathToUtf8(p.extension())) !=
            ".yaml") {
            continue;
        }
        const std::string stem = FileOperations::PathToUtf8(p.stem());
        if (!stem.empty() && !IsBuiltinOrReservedPresetName(stem)) {
            m_CustomPresetNames.push_back(stem);
        }
    }

    std::sort(m_CustomPresetNames.begin(), m_CustomPresetNames.end(),
              [](const std::string &a, const std::string &b) {
                  const std::string la = ToLowerAscii(a);
                  const std::string lb = ToLowerAscii(b);
                  if (la != lb) {
                      return la < lb;
                  }
                  return a < b;
              });
}

bool UiThemeManager::ApplyPreset(const std::string &presetName,
                                 std::string *outError) {
    if (IsBuiltinPresetName(presetName)) {
        m_WorkingTheme.activePresetName = presetName;
        m_WorkingTheme.style = MakeBuiltinStyle(presetName);
        ApplyWorkingStyleImmediate();
        return true;
    }

    if (IsBuiltinOrReservedPresetName(presetName)) {
        SetError(outError, "Preset name is reserved: " + presetName);
        return false;
    }

    if (!FileOperations::ValidateFileName(presetName, outError)) {
        return false;
    }

    const std::filesystem::path themesDir = GetCustomThemesDirPath();
    const std::filesystem::path targetPath =
        themesDir / FileOperations::PathFromUtf8(presetName + ".yaml");
    if (!FileOperations::IsPathUnderDirectory(targetPath, themesDir)) {
        SetError(outError, "Invalid preset path");
        return false;
    }

    UiThemeData loaded;
    if (!LoadThemeFromFile(targetPath, loaded, outError)) {
        return false;
    }

    // File stem is authoritative for activePresetName
    loaded.activePresetName = presetName;
    SanitizeTheme(loaded);

    const bool fontChanged =
        (m_WorkingTheme.font.source != loaded.font.source) ||
        (m_WorkingTheme.font.fontPath != loaded.font.fontPath) ||
        (m_WorkingTheme.font.fontWeight != loaded.font.fontWeight) ||
        (m_WorkingTheme.font.fontFaceIndex != loaded.font.fontFaceIndex);
    m_WorkingTheme = std::move(loaded);
    ApplyWorkingStyleImmediate();
    if (fontChanged) {
        RequestFontReload();
    }
    return true;
}

bool UiThemeManager::SaveWorkingAsCustomPreset(const std::string &presetName,
                                               std::string *outError) {
    if ((m_WorkingTheme.font.source == FontSourceType::SystemFont ||
         m_WorkingTheme.font.source == FontSourceType::CustomFile) &&
        m_WorkingTheme.font.fontPath.empty()) {
        SetError(outError, "Please select a font file before saving.");
        return false;
    }
    if (!FileOperations::ValidateFileName(presetName, outError)) {
        return false;
    }
    if (IsBuiltinOrReservedPresetName(presetName)) {
        SetError(outError,
                 "Preset name conflicts with a builtin or reserved name: " +
                     presetName);
        return false;
    }

    const std::filesystem::path themesDir = GetCustomThemesDirPath();
    const std::filesystem::path targetPath =
        themesDir / FileOperations::PathFromUtf8(presetName + ".yaml");
    if (!FileOperations::IsPathUnderDirectory(targetPath, themesDir)) {
        SetError(outError, "Invalid preset path");
        return false;
    }

    UiThemeData toSave = m_WorkingTheme;
    toSave.activePresetName = presetName;
    SanitizeTheme(toSave);

    if (!FileOperations::WriteTextFileUtf8(
            targetPath, SerializeThemeToYaml(toSave), outError)) {
        return false;
    }

    m_WorkingTheme.activePresetName = presetName;
    RefreshCustomPresets();
    return true;
}

bool UiThemeManager::DeleteCustomPreset(const std::string &presetName,
                                        std::string *outError) {
    if (IsBuiltinOrReservedPresetName(presetName)) {
        SetError(outError,
                 "Cannot delete builtin or reserved preset: " + presetName);
        return false;
    }
    if (!FileOperations::ValidateFileName(presetName, outError)) {
        return false;
    }

    const std::filesystem::path themesDir = GetCustomThemesDirPath();
    const std::filesystem::path targetPath =
        themesDir / FileOperations::PathFromUtf8(presetName + ".yaml");
    if (!FileOperations::IsPathUnderDirectory(targetPath, themesDir)) {
        SetError(outError, "Invalid preset path");
        return false;
    }

    std::error_code ec;
    if (!std::filesystem::remove(targetPath, ec) && ec) {
        SetError(outError, "Failed to delete preset file: " + ec.message());
        return false;
    }

    if (EqualsIgnoreCase(m_WorkingTheme.activePresetName, presetName)) {
        m_WorkingTheme.activePresetName = kPresetCustom;
    }
    RefreshCustomPresets();
    return true;
}

void UiThemeManager::RefreshSystemFonts() {
    m_SystemFonts.clear();
    m_SystemFontFamilies.clear();

    if (!EnumerateFontsWithDirectWrite(m_SystemFontFamilies)) {
        std::vector<SystemFontEntry> scanned;
        PWSTR fontsFolder = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Fonts, 0, nullptr,
                                           &fontsFolder)) &&
            fontsFolder) {
            ScanFontsDirectory(std::filesystem::path(fontsFolder), scanned);
            CoTaskMemFree(fontsFolder);
        }

        PWSTR localAppData = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr,
                                           &localAppData)) &&
            localAppData) {
            const std::filesystem::path userFontsDir =
                std::filesystem::path(localAppData) / L"Microsoft" /
                L"Windows" / L"Fonts";
            ScanFontsDirectory(userFontsDir, scanned);
            CoTaskMemFree(localAppData);
        }

        std::sort(scanned.begin(), scanned.end(),
                  [](const SystemFontEntry &a, const SystemFontEntry &b) {
                      const std::string la = ToLowerAscii(a.displayName);
                      const std::string lb = ToLowerAscii(b.displayName);
                      if (la != lb) {
                          return la < lb;
                      }
                      return a.fullPathUtf8 < b.fullPathUtf8;
                  });

        for (const auto &entry : scanned) {
            SystemFontFamily fam;
            fam.familyName = entry.displayName;
            SystemFontVariant var;
            var.weight = 400;
            var.weightLabel = FormatFontWeightLabel(400);
            var.fullPathUtf8 = entry.fullPathUtf8;
            var.faceIndex = 0;
            fam.variants.push_back(std::move(var));
            m_SystemFontFamilies.push_back(std::move(fam));
        }
    }

    for (const auto &fam : m_SystemFontFamilies) {
        for (const auto &var : fam.variants) {
            SystemFontEntry entry;
            entry.displayName = fam.familyName + " - " + var.weightLabel;
            entry.fullPathUtf8 = var.fullPathUtf8;
            m_SystemFonts.push_back(std::move(entry));
        }
    }
}

std::filesystem::path UiThemeManager::GetThemeFilePath() {
    PWSTR appData = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr,
                                       &appData)) &&
        appData) {
        const std::filesystem::path path = std::filesystem::path(appData) /
                                           L"AsteroidEngine" / L"ui_theme.yaml";
        CoTaskMemFree(appData);
        return path;
    }
    return std::filesystem::current_path() / "AsteroidEngine" / "ui_theme.yaml";
}

std::filesystem::path UiThemeManager::GetCustomThemesDirPath() {
    return GetThemeFilePath().parent_path() / L"themes";
}

std::filesystem::path UiThemeManager::GetBundledFontPath(int weight) {
    const std::string engineRoot = EngineCore::ResourcePath::GetEngineRoot();
    if (engineRoot.empty()) {
        return {};
    }
    const char *fileName =
        (weight >= 600) ? "BIZUDGothic-Bold.ttf" : "BIZUDGothic-Regular.ttf";
    return FileOperations::PathFromUtf8(engineRoot) / "Editor" / "Resource" /
           "Fonts" / fileName;
}

UiThemeData UiThemeManager::MakeEngineDefaultTheme() {
    UiThemeData theme;
    theme.schemaVersion = 1;
    theme.activePresetName = kPresetEngineDefault;
    theme.font = FontSettings{};
    theme.style = MakeBuiltinStyle(kPresetEngineDefault);
    return theme;
}

UiStyleParams UiThemeManager::MakeBuiltinStyle(const std::string &presetName) {
    ImGuiStyle tmp;
    if (presetName == kPresetImGuiLight) {
        ImGui::StyleColorsLight(&tmp);
    } else if (presetName == kPresetImGuiClassic) {
        ImGui::StyleColorsClassic(&tmp);
    } else {
        ImGui::StyleColorsDark(&tmp);
    }

    UiStyleParams params = ExtractStyleParamsFromImGuiStyle(tmp);
    if (presetName == kPresetEngineDefault) {
        params.windowPadding = ImVec2(1.0f, 1.0f);
        params.itemSpacing = ImVec2(8.0f, 8.0f);
        params.windowRounding = 0.0f;
        params.colors[ImGuiCol_WindowBg].w = 1.0f;
    }

    SanitizeStyleParams(params, params);
    return params;
}

void UiThemeManager::SanitizeTheme(UiThemeData &theme) {
    theme.schemaVersion = 1;
    if (theme.activePresetName.empty()) {
        theme.activePresetName = kPresetEngineDefault;
    }

    theme.font.fontWeight = std::clamp(theme.font.fontWeight, 100, 950);
    theme.font.fontFaceIndex = std::clamp(theme.font.fontFaceIndex, 0, 255);
    theme.font.fontSizePx =
        SanitizeFloat(theme.font.fontSizePx, 16.0f, 10.0f, 36.0f);
    theme.font.uiScale = SanitizeFloat(theme.font.uiScale, 1.0f, 0.75f, 2.0f);
    if (theme.font.source == FontSourceType::BundledDefault) {
        theme.font.fontPath.clear();
        theme.font.fontFaceIndex = 0;
        theme.font.fontWeight = (theme.font.fontWeight >= 600) ? 700 : 400;
    } else if (theme.font.source == FontSourceType::ImGuiBuiltin) {
        theme.font.fontPath.clear();
        theme.font.fontFaceIndex = 0;
        theme.font.fontWeight = 400;
    }

    static const UiStyleParams defaults =
        MakeBuiltinStyle(kPresetEngineDefault);
    SanitizeStyleParams(theme.style, defaults);
}

bool UiThemeManager::ThemesEqual(const UiThemeData &a, const UiThemeData &b) {
    if (a.schemaVersion != b.schemaVersion ||
        a.activePresetName != b.activePresetName) {
        return false;
    }

    if (a.font.source != b.font.source || a.font.fontPath != b.font.fontPath ||
        a.font.fontWeight != b.font.fontWeight ||
        a.font.fontFaceIndex != b.font.fontFaceIndex ||
        !FloatEqual(a.font.fontSizePx, b.font.fontSizePx) ||
        !FloatEqual(a.font.uiScale, b.font.uiScale)) {
        return false;
    }

    const UiStyleParams &sa = a.style;
    const UiStyleParams &sb = b.style;
    if (!FloatEqual(sa.alpha, sb.alpha) ||
        !FloatEqual(sa.disabledAlpha, sb.disabledAlpha) ||
        !Vec2Equal(sa.windowPadding, sb.windowPadding) ||
        !FloatEqual(sa.windowRounding, sb.windowRounding) ||
        !FloatEqual(sa.windowBorderSize, sb.windowBorderSize) ||
        !FloatEqual(sa.windowBorderHoverPadding, sb.windowBorderHoverPadding) ||
        !Vec2Equal(sa.windowMinSize, sb.windowMinSize) ||
        !Vec2Equal(sa.windowTitleAlign, sb.windowTitleAlign) ||
        sa.windowMenuButtonPosition != sb.windowMenuButtonPosition ||
        !FloatEqual(sa.childRounding, sb.childRounding) ||
        !FloatEqual(sa.childBorderSize, sb.childBorderSize) ||
        !FloatEqual(sa.popupRounding, sb.popupRounding) ||
        !FloatEqual(sa.popupBorderSize, sb.popupBorderSize) ||
        !Vec2Equal(sa.framePadding, sb.framePadding) ||
        !FloatEqual(sa.frameRounding, sb.frameRounding) ||
        !FloatEqual(sa.frameBorderSize, sb.frameBorderSize) ||
        !Vec2Equal(sa.itemSpacing, sb.itemSpacing) ||
        !Vec2Equal(sa.itemInnerSpacing, sb.itemInnerSpacing) ||
        !Vec2Equal(sa.cellPadding, sb.cellPadding) ||
        !Vec2Equal(sa.touchExtraPadding, sb.touchExtraPadding) ||
        !FloatEqual(sa.indentSpacing, sb.indentSpacing) ||
        !FloatEqual(sa.columnsMinSpacing, sb.columnsMinSpacing) ||
        !FloatEqual(sa.scrollbarSize, sb.scrollbarSize) ||
        !FloatEqual(sa.scrollbarRounding, sb.scrollbarRounding) ||
        !FloatEqual(sa.scrollbarPadding, sb.scrollbarPadding) ||
        !FloatEqual(sa.grabMinSize, sb.grabMinSize) ||
        !FloatEqual(sa.grabRounding, sb.grabRounding) ||
        !FloatEqual(sa.logSliderDeadzone, sb.logSliderDeadzone) ||
        !FloatEqual(sa.imageRounding, sb.imageRounding) ||
        !FloatEqual(sa.imageBorderSize, sb.imageBorderSize) ||
        !FloatEqual(sa.tabRounding, sb.tabRounding) ||
        !FloatEqual(sa.tabBorderSize, sb.tabBorderSize) ||
        !FloatEqual(sa.tabBarBorderSize, sb.tabBarBorderSize) ||
        !FloatEqual(sa.tabBarOverlineSize, sb.tabBarOverlineSize) ||
        !FloatEqual(sa.tableAngledHeadersAngleDeg,
                    sb.tableAngledHeadersAngleDeg) ||
        !Vec2Equal(sa.tableAngledHeadersTextAlign,
                   sb.tableAngledHeadersTextAlign) ||
        sa.colorButtonPosition != sb.colorButtonPosition ||
        !Vec2Equal(sa.buttonTextAlign, sb.buttonTextAlign) ||
        !Vec2Equal(sa.selectableTextAlign, sb.selectableTextAlign) ||
        !FloatEqual(sa.separatorSize, sb.separatorSize) ||
        !FloatEqual(sa.separatorTextBorderSize, sb.separatorTextBorderSize) ||
        !Vec2Equal(sa.separatorTextAlign, sb.separatorTextAlign) ||
        !Vec2Equal(sa.separatorTextPadding, sb.separatorTextPadding) ||
        !Vec2Equal(sa.displayWindowPadding, sb.displayWindowPadding) ||
        !Vec2Equal(sa.displaySafeAreaPadding, sb.displaySafeAreaPadding) ||
        sa.dockingNodeHasCloseButton != sb.dockingNodeHasCloseButton ||
        !FloatEqual(sa.dockingSeparatorSize, sb.dockingSeparatorSize) ||
        !FloatEqual(sa.mouseCursorScale, sb.mouseCursorScale) ||
        sa.antiAliasedLines != sb.antiAliasedLines ||
        sa.antiAliasedLinesUseTex != sb.antiAliasedLinesUseTex ||
        sa.antiAliasedFill != sb.antiAliasedFill ||
        !FloatEqual(sa.curveTessellationTol, sb.curveTessellationTol) ||
        !FloatEqual(sa.circleTessellationMaxError,
                    sb.circleTessellationMaxError)) {
        return false;
    }

    for (int i = 0; i < ImGuiCol_COUNT; ++i) {
        if (!Vec4Equal(sa.colors[i], sb.colors[i])) {
            return false;
        }
    }
    return true;
}

} // namespace Editor
