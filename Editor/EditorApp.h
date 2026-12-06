#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "Engine/Source/Manager/Engine.h"
#include "Engine/Source/Render/RenderManager.h"
#include "Editor/GUIController/ImGuiController.h"
#include "Editor/GUIController/WindowManager.h"
#include "Editor/Utility/SystemMonitor.h"

namespace EngineCore::General {
	class Camera;
}

namespace Editor {

	enum class DebugViewSource {
		SceneView,
		GameView
	};

	// エディタ exe のアプリケーション。Engine に加えて ImGui・エディタのウィンドウ・エディタカメラを所有する
	class EditorApp {
		static EditorApp* m_Instance;

		EngineCore::Engine m_Engine;

		GUIController::Gui::ImGuiController m_ImGuiController;
		GUIController::Window::WindowManager m_WindowManager;
		SystemMonitor m_SystemMonitor;

		std::optional<std::uint64_t> m_EditorCameraID;
		HWND m_WindowHandle = nullptr;

		// Play / Stop モード（Play 開始時のシーンを YAML で退避し、Stop 時に復元する）
		bool m_IsPlaying = false;
		bool m_PendingStartPlay = false;
		bool m_PendingStopPlay = false;
		bool m_IsPaused = false;
		bool m_StepRequested = false;
		std::string m_PlaySnapshotYaml;
		std::string m_PlaySnapshotScenePath;

		DebugViewSource m_DebugViewSource = DebugViewSource::SceneView;
		bool m_HasActiveGameCamera = false;
		EngineCore::Render::SceneDebugMode m_SceneDebugMode = EngineCore::Render::SceneDebugMode::Shaded;

		// 画面の一番上の帯（Play / Stop、現在シーン名など、どのウィンドウからでも使う操作）
		void DrawToolbar();
		void UpdateWindowTitle();

		void HandleNewScene();
		void HandleOpenScene();
		void HandleSaveScene();
		void HandleSaveSceneAs();

		void StartPlayMode();
		void StopPlayMode();

	public:
		static EditorApp* GetInstance() { return m_Instance; }

		// 描画デバイスを作る。ウィンドウ作成後、表示前に生成する
		explicit EditorApp(HWND hWnd);
		~EditorApp();

		// ImGui・エディタのウィンドウ・エディタカメラ・初期シーンを準備する
		void Initialize(HWND hWnd);

		void Update();
		void Draw();

		EngineCore::General::Camera* FindEditorCamera();
		const std::optional<std::uint64_t>& GetEditorCameraID() const { return m_EditorCameraID; }

		DebugViewSource GetDebugViewSource() const { return m_DebugViewSource; }
		void SetDebugViewSource(DebugViewSource source) { m_DebugViewSource = source; }
		bool HasActiveGameCamera() const { return m_HasActiveGameCamera; }

		EngineCore::Render::SceneDebugMode GetSceneDebugMode() const { return m_SceneDebugMode; }
		void SetSceneDebugMode(EngineCore::Render::SceneDebugMode mode) { m_SceneDebugMode = mode; }

		const SystemMonitor& GetSystemMonitor() const { return m_SystemMonitor; }

		bool WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
			return m_ImGuiController.WindowProcHandler(hWnd, message, wParam, lParam);
		}

		void MenuBarCommand(WPARAM wParam);
	};

}
