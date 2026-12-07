#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "Engine/Source/Manager/Engine.h"
#include "Engine/Source/Render/RenderManager.h"
#include "Editor/GUIController/ImGuiController.h"
#include "Editor/GUIController/UiThemeManager.h"
#include "Editor/GUIController/WindowManager.h"
#include "Editor/GUIController/ProjectHubView.h"
#include "Editor/Project/ProjectManager.h"
#include "Editor/Utility/SystemMonitor.h"

namespace EngineCore::General {
	class Camera;
}

namespace GUIController::Window {
	class InspectorWindowController;
	class ProjectWindowController;
}

namespace Editor {

	enum class AppMode {
		ProjectHub,
		Editor
	};

	enum class DebugViewSource {
		SceneView,
		GameView
	};

	// エディタ exe のアプリケーション。Engine に加えて ImGui・エディタのウィンドウ・エディタカメラを所有する
	class EditorApp {
		enum class PendingActionType {
			None,
			OpenProject,
			CloseToHub,
			OpenScene,
			NewScene,
			ExitApp
		};

		struct PendingAction {
			PendingActionType type = PendingActionType::None;
			std::filesystem::path projectRoot;
			std::string scenePath;
			bool saveFirst = false;
		};

		static EditorApp* m_Instance;

		EngineCore::Engine m_Engine;

		GUIController::Gui::ImGuiController m_ImGuiController;
		UiThemeManager m_UiThemeManager;
		GUIController::Window::WindowManager m_WindowManager;
		GUIController::Window::ProjectWindowController* m_ProjectWindow = nullptr;
		GUIController::Window::InspectorWindowController* m_InspectorWindow = nullptr;
		SystemMonitor m_SystemMonitor;
		std::string m_SelectedAssetPath;

		ProjectManager m_ProjectManager;
		ProjectHubView m_ProjectHubView;
		AppMode m_AppMode = AppMode::ProjectHub;

		std::optional<std::uint64_t> m_EditorCameraID;
		HWND m_WindowHandle = nullptr;
		bool m_LastTitleDirtyState = false;

		// Play / Stop モード（Play 開始時のシーンを YAML で退避し、Stop 時に復元する）
		bool m_IsPlaying = false;
		bool m_PendingStartPlay = false;
		bool m_PendingStopPlay = false;
		bool m_IsPaused = false;
		bool m_StepRequested = false;
		std::string m_PlaySnapshotYaml;
		std::string m_PlaySnapshotScenePath;
		bool m_PlaySnapshotWasDirty = false;

		// フレーム境界で実行するプロジェクト・シーン遷移予約
		PendingAction m_PendingAction;
		PendingAction m_DirtyConfirmAction;
		bool m_OpenDirtyConfirmModal = false;

		// Project Settings モーダル状態
		bool m_OpenProjectSettingsModal = false;
		char m_SettingsNameBuf[256] = {};
		std::vector<std::string> m_AvailableSceneRelPaths;
		int m_SelectedStartupSceneIndex = -1;
		std::string m_ProjectSettingsError;

		DebugViewSource m_DebugViewSource = DebugViewSource::SceneView;
		bool m_HasActiveGameCamera = false;
		EngineCore::Render::SceneDebugMode m_SceneDebugMode = EngineCore::Render::SceneDebugMode::Shaded;

		// 画面の一番上の帯（Play / Stop、現在シーン名など、どのウィンドウからでも使う操作）
		void DrawToolbar();
		void DrawDirtyConfirmModal();
		void DrawProjectSettingsModal();
		void UpdateWindowTitle();
		void UpdateMenuState();

		void QueueTransitionAction(const PendingAction& action);
		void RequestOpenProject(const std::filesystem::path& projectRoot);
		void RequestCloseToHub();
		void RequestNewScene();

		void ExecutePendingAction();
		bool OpenProject(const std::filesystem::path& projectRoot);
		void CloseProjectToHub();
		void RefreshAvailableScenesForSettings();

		void HandleNewScene();
		void HandleOpenScene();
		void HandleSaveScene();
		bool HandleSaveSceneAs();
		void HandleOpenProjectSettings();
		void HandleResetLayout();

		void StartPlayMode();
		void StopPlayMode();

	public:
		static EditorApp* GetInstance() { return m_Instance; }

		// 描画デバイスを作る。ウィンドウ作成後、表示前に生成する
		explicit EditorApp(HWND hWnd);
		~EditorApp();

		// ImGui・エディタのウィンドウ・エディタカメラを準備する
		void Initialize(HWND hWnd);

		void Update();
		void Draw();

		EngineCore::General::Camera* FindEditorCamera();
		const std::optional<std::uint64_t>& GetEditorCameraID() const { return m_EditorCameraID; }

		AppMode GetAppMode() const { return m_AppMode; }
		DebugViewSource GetDebugViewSource() const { return m_DebugViewSource; }
		void SetDebugViewSource(DebugViewSource source) { m_DebugViewSource = source; }
		bool HasActiveGameCamera() const { return m_HasActiveGameCamera; }

		EngineCore::Render::SceneDebugMode GetSceneDebugMode() const { return m_SceneDebugMode; }
		void SetSceneDebugMode(EngineCore::Render::SceneDebugMode mode) { m_SceneDebugMode = mode; }

		const SystemMonitor& GetSystemMonitor() const { return m_SystemMonitor; }

		bool WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
			return m_ImGuiController.WindowProcHandler(hWnd, message, wParam, lParam);
		}

		// WM_CLOSE 時に呼ばれる。true を返すと即時破棄を中断し保存確認モーダルへ進む
		bool HandleWindowCloseRequest();

		void MenuBarCommand(WPARAM wParam);
		void RequestOpenScene(const std::string& scenePath);

		const std::string& GetSelectedAssetPath() const { return m_SelectedAssetPath; }
		void SetSelectedAssetPath(const std::string& path) { m_SelectedAssetPath = path; }
		void ClearSelectedAssetPath() { m_SelectedAssetPath.clear(); }
		void UpdateSelectedAssetPathAfterMove(const std::string& oldPath, const std::string& newPath);
		void ClearSelectedAssetPathIfDeleted(const std::string& deletedPath);
	};

}
