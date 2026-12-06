#pragma once
#include <Windows.h>
#include <filesystem>
#include <string>

#include "ThirdParty/ImGui/Code/imgui.h"

namespace Editor {
	class UiThemeManager;
}

namespace GUIController::Gui {

		struct DefaultDockLabels {
			std::string sceneView = "Scene View";
			std::string gameView = "Game View";
			std::string hierarchy = "Hierarchy Window";
			std::string project = "Project";
			std::string log = "Log";
			std::string inspector = "Inspector Window";
		};

		class ImGuiController {
		private:
			ImGuiID m_DockspaceID = 0;
			bool m_PendingBuildDefaultLayout = false;
			DefaultDockLabels m_DefaultDockLabels;
			Editor::UiThemeManager* m_ThemeManager = nullptr;

			void DrawDockspace();
			void BuildDefaultDockLayout();

		public:
			ImGuiController() = default;
			~ImGuiController() = default;
			void Initialize(HWND hWnd);
			void BeginFrame(bool drawDockspace = true);
			void EndFrame();
			void Finalize();

			void SetDefaultDockLabels(const DefaultDockLabels& labels) { m_DefaultDockLabels = labels; }
			void SetThemeManager(Editor::UiThemeManager* themeManager) { m_ThemeManager = themeManager; }
			void ApplyProjectLayout(const std::filesystem::path& projectSettingsDir);
			void SaveLayoutToCurrentProject(const std::filesystem::path& projectSettingsDir);
			void SaveLayoutIfWanted(const std::filesystem::path& projectSettingsDir);
			void ResetLayout();

			LRESULT WindowProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
		};

}

namespace GUIController {
	namespace ImGuiControl = Gui;
}

