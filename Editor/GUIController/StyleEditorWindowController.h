#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <string>

#include "DefaultWindowController.h"

namespace Editor {
class UiThemeManager;
}

namespace GUIController::Window {

class StyleEditorWindowController : public DefaultWindowController {
  public:
    StyleEditorWindowController();

    void Setup(Editor::UiThemeManager *themeManager, HWND ownerWindow);
    void RequestFocus();

    void Initialize() override;
    void Update() override;
    void Draw() override;
    void AfterDraw() override;
    void Finalize() override;

  private:
    void DrawTopActionBar();
    void DrawBasicTab();
    void DrawAdvancedTab();
    void DrawFontSection();
    void DrawColorEditRow(const char *label, int colorIndex,
                          bool showRevertButton, const char *tooltip = nullptr);

    Editor::UiThemeManager *m_ThemeManager = nullptr;
    HWND m_OwnerWindow = nullptr;
    bool m_PendingFocus = false;

    char m_PresetNameBuffer[128] = {};
    std::string m_PresetErrorMessage;
    std::string m_PendingDeletePresetName;
    std::string m_PendingOverwritePresetName;
    bool m_OpenDeletePresetModal = false;
    bool m_OpenOverwritePresetModal = false;
    bool m_OpenLowTextAlphaModal = false;
    bool m_PendingSaveAsPreset = false;

    ImGuiTextFilter m_SystemFontFilter;
    ImGuiTextFilter m_AllColorsFilter;
};

} // namespace GUIController::Window
