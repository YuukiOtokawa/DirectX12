#include "ImGuiWindowController.h"
#include <Windows.h>

uint32_t GUIController::Gui::ImGuiWindowController::m_WindowIDCounter = 0;

void GUIController::Gui::ImGuiWindowController::DrawSystem() {
	const std::string windowLabel = GetWindowLabel();
	if (ImGui::Begin(windowLabel.c_str(), &m_IsActive)) {
		Draw();
	}
	AfterDraw();

}

void GUIController::Gui::ImGuiWindowController::AfterDraw() {
	ImGui::End();
}


