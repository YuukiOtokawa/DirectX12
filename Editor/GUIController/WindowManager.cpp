#include "WindowManager.h"

#include "ThirdParty/ImGui/Code/imgui.h"

#include "ImGuiWindowController.h"
#include "ObjectNameEditor.h"
#include <Windows.h>

#include "HierarchyWindowController.h"
#include "InspectorWindowController.h"
#include "GraphicsDebugWindowController.h"
#include "GameViewWindowController.h"
#include "SceneViewWindowController.h"
#include "LogWindowController.h"
#include "SystemInfoWindowController.h"
#include "FrameProfilerWindowController.h"
#include "ProjectWindowController.h"
#include "StyleEditorWindowController.h"

using namespace GUIController::Window;
using namespace GUIController::Gui;

void WindowManager::Initialize() {
	NewWindow<HierarchyWindowController>();
	NewWindow<InspectorWindowController>();
	NewWindow<GraphicsDebugWindowController>();
	NewWindow<GameViewWindowController>();
	NewWindow<SceneViewWindowController>();
	NewWindow<LogWindowController>();
	NewWindow<SystemInfoWindowController>();
	NewWindow<FrameProfilerWindowController>();
	NewWindow<ProjectWindowController>();
	NewWindow<StyleEditorWindowController>();
}

void WindowManager::Draw() {
	ImGui::Begin("WindowManager");

	for (const auto& window : m_Windows) {
		if (!window) {
			continue;
		}
		ImGui::PushID(window.get());
		
		ImGui::Checkbox("##isActive", window->GetIsActive());
		ImGui::SameLine();
		ImGui::Text(window->GetName().c_str());
		
		ImGui::PopID();
	}
	ImGui::End();
}

void GUIController::Window::WindowManager::DrawWindows() {
	for (auto& window : m_Windows) {
		if (window && *window->GetIsActive()) {
			window->Update();
			window->DrawSystem();
		}
	}
	ObjectNameEditor::EndFrame();
}

void WindowManager::Finalize() {}
