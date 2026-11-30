#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "Engine/Source/Manager/Engine.h"
#include "Editor/GUIController/ImGuiController.h"
#include "Editor/GUIController/WindowManager.h"

namespace EngineCore::General {
	class Camera;
}

namespace Editor {

	// エディタ exe のアプリケーション。Engine に加えて ImGui・エディタのウィンドウ・エディタカメラを所有する
	class EditorApp {
		static EditorApp* m_Instance;

		EngineCore::Engine m_Engine;

		GUIController::Gui::ImGuiController m_ImGuiController;
		GUIController::Window::WindowManager m_WindowManager;

		std::optional<std::uint64_t> m_EditorCameraID;
		HWND m_WindowHandle = nullptr;

		// Play / Stop モード（Play 開始時のシーンを YAML で退避し、Stop 時に復元する）
		bool m_IsPlaying = false;
		bool m_PendingStartPlay = false;
		bool m_PendingStopPlay = false;
		std::string m_PlaySnapshotYaml;
		std::string m_PlaySnapshotScenePath;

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

		bool WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
			return m_ImGuiController.WindowProcHandler(hWnd, message, wParam, lParam);
		}

		void MenuBarCommand(WPARAM wParam);
	};

}
