#include "EditorApp.h"

#include "Editor/Resource/resource.h"

#include "Engine/Source/Render/RenderManager.h"
#include "Engine/Source/Manager/ObjectManager.h"
#include "Engine/Source/GameObject/GameObject.h"
#include "Editor/GUIController/DefaultWindowController.h"
#include "Engine/Source/Component/Camera/Camera.h"
#include "Engine/Source/Component/Transform/Transform.h"
#include "Editor/Component/EditorCameraController.h"
#include "Engine/Source/Asset/MeshAsset.h"
#include "Engine/Source/Input/Input.h"
#include "Engine/Source/Script/ScriptSystem.h"
#include "Engine/Source/Scene/SceneManager.h"
#include "Engine/Source/Utility/Log.h"
#include "Engine/Source/Utility/Profiler.h"
#include "Engine/Source/Utility/FrameTime.h"
#include "Engine/Source/Utility/ResourcePath.h"
#include "Editor/Utility/FilePicker.h"
#include "ThirdParty/ImGui/Code/imgui.h"
#include "Tools/AssetPipeline/ModelImporter.h"

#include <filesystem>

namespace Editor {

	EditorApp* EditorApp::m_Instance = nullptr;

	EditorApp::EditorApp(HWND hWnd) {
		m_Instance = this;
		// エディタは .obj / .fbx を AssetPipeline（assimp）で直接読む。製品は事前変換した .meshbin だけを読む
		EngineCore::Asset::SetMeshImporter(&AssetPipeline::ImportModel);
		// エディタはリポジトリ内のアセット・シェーダーを直接読む（シェーダーのホットリロードのため）
		m_Engine.Initialize(hWnd, EngineCore::ResourcePath::Layout::Repository);
		if (auto* rm = EngineCore::Render::RenderManager::GetInstance()) {
			rm->SetRenderStatsEnabled(true);
			rm->SetGpuProfilerEnabled(true);
		}
		EngineCore::Profiler::SetEnabled(true);
		// エディタだけ、スクリプトの無限ループ・長すぎる処理を打ち切る（読み込みより前に有効にする）
		m_Engine.GetScriptSystem().SetWatchdogEnabled(true);
		// エディタだけ、Assets/Scripts の .lua を保存したら読み直す
		m_Engine.GetScriptSystem().SetHotReloadEnabled(true);
	}

	EditorApp::~EditorApp() {
		m_Instance = nullptr;
	}

	void EditorApp::Initialize(HWND hWnd) {
		m_WindowHandle = hWnd;
		m_ImGuiController.Initialize(hWnd);
		m_WindowManager.Initialize();

		// Create EditorCamera automatically at startup
		auto editorCameraObj = m_Engine.GetObjectManager().CreateObject();
		m_EditorCameraID = editorCameraObj->GetID();
		editorCameraObj->SetName("EditorCamera");
		// EditorCamera はシーン保存の対象外かつシーン切替時に破棄しない
		editorCameraObj->SetPersistent(true);
		editorCameraObj->AddComponent<EngineCore::General::Transform>();
		editorCameraObj->AddComponent<EngineCore::General::Camera>();
		editorCameraObj->AddComponent<EngineCore::General::EditorCameraController>();

		// Position editor camera at a nice viewing spot
		auto transform = editorCameraObj->GetComponent<EngineCore::General::Transform>();
		if (transform) {
			transform->SetPosition(Vector3(0.0f, 3.0f, -8.0f));
			transform->SetRotation(Vector3(0.2f, 1.57f, 0.0f)); // Look down slightly
		}

		m_Engine.LoadScripts();
		m_Engine.LoadInitialScene();
		UpdateWindowTitle();
	}

	void EditorApp::Update() {
		EngineCore::Profiler::BeginFrame(EngineCore::Time::GetFrameCount() + 1);
		PROFILE_CPU_SCOPE("Update");

		// DrawToolbar（コマンドリスト記録中）で押された Play / Stop を、フレーム境界（コマンド記録前）で安全に処理する
		if (m_PendingStopPlay) {
			m_PendingStopPlay = false;
			StopPlayMode();
		} else if (m_PendingStartPlay) {
			m_PendingStartPlay = false;
			StartPlayMode();
		}

		const std::string prevSceneName = m_Engine.GetSceneManager().GetCurrentSceneName();
		if (m_IsPlaying && m_IsPaused && !m_StepRequested) {
			m_Engine.UpdatePaused(m_EditorCameraID);
		} else if (m_IsPlaying && m_IsPaused && m_StepRequested) {
			m_StepRequested = false;
			m_Engine.Update(EngineCore::Time::TickMode::Step);
		} else {
			m_Engine.Update(EngineCore::Time::TickMode::Normal);
		}
		if (m_Engine.GetSceneManager().GetCurrentSceneName() != prevSceneName) {
			UpdateWindowTitle();
		}

		m_SystemMonitor.Update();
	}

	EngineCore::General::Camera* EditorApp::FindEditorCamera() {
		if (!m_EditorCameraID) {
			return nullptr;
		}

		auto& objects = m_Engine.GetObjectManager().GetObjects();
		for (const auto& entry : objects) {
			if (entry.object && entry.object->IsActive() && entry.object->GetID() == *m_EditorCameraID) {
				auto camera = entry.object->GetComponent<EngineCore::General::Camera>();
				if (camera) {
					return camera;
				}
			}
		}
		return nullptr;
	}

	void EditorApp::Draw() {
		using EngineCore::Render::RenderTargetType;
		using EngineCore::Render::SceneDebugMode;

		auto& renderManager = m_Engine.GetRenderManager();
		{
			PROFILE_CPU_SCOPE("Draw");

			renderManager.BeginFrameStats();

			m_Engine.BeginFrame();
			renderManager.BeginGpuFrame(EngineCore::Time::GetFrameCount());

			auto* gameCamera = m_Engine.FindGameCamera(m_EditorCameraID);
			m_HasActiveGameCamera = (gameCamera != nullptr);
			auto* editorCamera = FindEditorCamera();

			auto renderGameView = [&]() {
				PROFILE_CPU_SCOPE("RenderView (GameView)");
				renderManager.BeginGpuScope("GameView");
				renderManager.SetSceneDebugMode(SceneDebugMode::Shaded);
				m_Engine.RenderView(gameCamera, RenderTargetType::GAME_VIEW);
				renderManager.EndGpuScope();
			};

			auto renderSceneView = [&]() {
				PROFILE_CPU_SCOPE("RenderView (SceneView)");
				renderManager.BeginGpuScope("SceneView");
				renderManager.SetSceneDebugMode(m_SceneDebugMode);
				m_Engine.RenderView(editorCamera, RenderTargetType::SCENE_VIEW);
				renderManager.SetSceneDebugMode(SceneDebugMode::Shaded);
				renderManager.EndGpuScope();
			};

			if (m_DebugViewSource == DebugViewSource::GameView) {
				renderSceneView();
				renderGameView();
			} else {
				renderGameView();
				renderSceneView();
			}

			// --- 3. ImGui Pass (To Back Buffer) ---
			{
				PROFILE_CPU_SCOPE("ImGui Pass");
				renderManager.BeginGpuScope("ImGui");

				renderManager.SetCurrentTarget(RenderTargetType::BACK_BUFFER);
				renderManager.DrawGeometryBegin();

				m_ImGuiController.BeginFrame();

				// ゲームへの入力は、Game View にフォーカスがあるときだけ（GameViewWindowController が true に戻す）
				// ここで決めた値が次フレームの Engine::Update で使われる
				EngineCore::Input::SetEnabled(false);

				DrawToolbar();

				m_WindowManager.Draw();
				m_WindowManager.DrawWindows();

				renderManager.DrawEnd();
				renderManager.TransitionLightedColorToSRV();
				m_ImGuiController.EndFrame();
				renderManager.TransitionLightedColorToRT();

				renderManager.EndGpuScope();
			}

			m_Engine.EndFrame();
			renderManager.EndFrameStats();
		}
		EngineCore::Profiler::EndFrame();
	}

	void EditorApp::DrawToolbar() {
		// 画面の一番上の帯（ImGui のメインメニューバー）。どのウィンドウを開いていても押せる
		// メインメニューバーの分だけ ImGui の作業領域が下がるので、ドッキング領域と重ならない（次のフレームから反映）
		if (!ImGui::BeginMainMenuBar()) {
			return;
		}

		// Play / Stop ボタン（Draw 中はコマンドリスト記録中のため予約だけ行い、次フレームの Update 冒頭で切り替える）
		// ImGui は日本語のフォントを読み込んでいないので、表示は英語にする
		if (!m_IsPlaying) {
			if (ImGui::Button("Play")) {
				m_PendingStartPlay = true;
			}
		} else {
			if (ImGui::Button("Stop")) {
				m_PendingStopPlay = true;
			}

			ImGui::SameLine();
			if (ImGui::Button(m_IsPaused ? "Resume" : "Pause")) {
				m_IsPaused = !m_IsPaused;
			}

			ImGui::SameLine();
			ImGui::BeginDisabled(!m_IsPaused);
			if (ImGui::Button("Step")) {
				m_StepRequested = true;
			}
			ImGui::EndDisabled();

			ImGui::SameLine();
			float timeScale = EngineCore::Time::GetTimeScale();
			ImGui::SetNextItemWidth(60.0f);
			if (ImGui::DragFloat("Scale", &timeScale, 0.05f, 0.0f, 10.0f, "%.2fx")) {
				EngineCore::Time::SetTimeScale(timeScale);
			}
			ImGui::SameLine();
			if (ImGui::Button("0.25x")) { EngineCore::Time::SetTimeScale(0.25f); }
			ImGui::SameLine();
			if (ImGui::Button("0.5x")) { EngineCore::Time::SetTimeScale(0.5f); }
			ImGui::SameLine();
			if (ImGui::Button("1.0x")) { EngineCore::Time::SetTimeScale(1.0f); }
			ImGui::SameLine();
			if (ImGui::Button("2.0x")) { EngineCore::Time::SetTimeScale(2.0f); }
		}

		ImGui::SameLine();
		const std::string& sceneName = m_Engine.GetSceneManager().GetCurrentSceneName();
		const char* displayName = sceneName.empty() ? "(Unsaved)" : sceneName.c_str();
		if (m_IsPlaying) {
			ImGui::TextDisabled("Scene: %s [%s]", displayName, m_IsPaused ? "Paused" : "Playing");
		} else {
			ImGui::TextDisabled("Scene: %s", displayName);
		}

		ImGui::EndMainMenuBar();
	}

	void EditorApp::UpdateWindowTitle() {
		if (!m_WindowHandle) return;
		const std::string& sceneName = m_Engine.GetSceneManager().GetCurrentSceneName();
		std::string title = "Asteroid Editor - " + (sceneName.empty() ? std::string("Untitled") : sceneName);
		if (m_IsPlaying) {
			title += " [Playing]";
		}
		// UTF-8 のシーン名を文字化けさせないよう UTF-16 に変換して SetWindowTextW を呼ぶ
		const int wlen = MultiByteToWideChar(CP_UTF8, 0, title.c_str(), -1, nullptr, 0);
		if (wlen > 0) {
			std::wstring wtitle(static_cast<size_t>(wlen - 1), L'\0');
			MultiByteToWideChar(CP_UTF8, 0, title.c_str(), -1, &wtitle[0], wlen);
			SetWindowTextW(m_WindowHandle, wtitle.c_str());
		} else {
			SetWindowTextA(m_WindowHandle, title.c_str());
		}
	}

	void EditorApp::StartPlayMode() {
		if (m_IsPlaying) return;
		auto& sceneManager = m_Engine.GetSceneManager();
		m_PlaySnapshotYaml = sceneManager.SerializeToString();
		m_PlaySnapshotScenePath = sceneManager.GetCurrentScenePath();
		m_IsPlaying = true;
		m_Engine.GetScriptSystem().SetRunning(true);
		UpdateWindowTitle();
		EngineCore::Log::Write(EngineCore::Log::Level::Info, "[Editor] Entered Play mode.");
	}

	void EditorApp::StopPlayMode() {
		if (!m_IsPlaying) return;
		m_Engine.GetScriptSystem().SetRunning(false);
		m_IsPlaying = false;
		m_IsPaused = false;
		m_StepRequested = false;
		EngineCore::Time::SetTimeScale(1.0f);

		auto& sceneManager = m_Engine.GetSceneManager();
		if (!m_PlaySnapshotYaml.empty()) {
			std::string error;
			if (sceneManager.DeserializeFromString(m_PlaySnapshotYaml, &error)) {
				sceneManager.SetCurrentScenePath(m_PlaySnapshotScenePath);
				m_PlaySnapshotYaml.clear();
				m_PlaySnapshotScenePath.clear();
				EngineCore::Log::Write(EngineCore::Log::Level::Info, "[Editor] Exited Play mode (scene restored).");
			} else {
				// 復元に失敗した場合はスナップショットを破棄せず残し、ログへ通知する
				EngineCore::Log::Write(EngineCore::Log::Level::Error, "[Editor] Failed to restore scene snapshot on Stop: " + error);
			}
		}
		UpdateWindowTitle();
	}

	void EditorApp::HandleNewScene() {
		if (m_IsPlaying) {
			StopPlayMode();
		}
		m_Engine.GetSceneManager().NewScene(true);
		UpdateWindowTitle();
	}

	void EditorApp::HandleOpenScene() {
		if (m_IsPlaying) {
			StopPlayMode();
		}
		std::error_code ec;
		std::filesystem::create_directories("Assets\\Scenes", ec);

		COMDLG_FILTERSPEC filters[] = {
			{ L"Scene Files (*.scene.yaml;*.yaml)", L"*.scene.yaml;*.yaml" },
			{ L"All Files (*.*)", L"*.*" }
		};
		const std::string path = OpenFileDialog(filters, _countof(filters), L"Assets\\Scenes", m_WindowHandle);
		if (path.empty()) {
			return;
		}
		m_Engine.GetSceneManager().LoadSceneImmediate(path);
		UpdateWindowTitle();
	}

	void EditorApp::HandleSaveScene() {
		if (m_IsPlaying) {
			EngineCore::Log::Write(EngineCore::Log::Level::Warning, "[Editor] Cannot save scene while playing. Stop Play mode first.");
			return;
		}
		auto& sceneManager = m_Engine.GetSceneManager();
		if (sceneManager.GetCurrentScenePath().empty()) {
			HandleSaveSceneAs();
			return;
		}
		sceneManager.SaveCurrentScene();
		UpdateWindowTitle();
	}

	void EditorApp::HandleSaveSceneAs() {
		if (m_IsPlaying) {
			EngineCore::Log::Write(EngineCore::Log::Level::Warning, "[Editor] Cannot save scene while playing. Stop Play mode first.");
			return;
		}
		std::error_code ec;
		std::filesystem::create_directories("Assets\\Scenes", ec);

		COMDLG_FILTERSPEC filters[] = {
			{ L"Scene Files (*.scene.yaml)", L"*.scene.yaml" },
			{ L"YAML Files (*.yaml)", L"*.yaml" },
			{ L"All Files (*.*)", L"*.*" }
		};
		std::string path = SaveFileDialog(filters, _countof(filters), L"scene.yaml", L"Main.scene.yaml", L"Assets\\Scenes", m_WindowHandle);
		if (path.empty()) {
			return;
		}
		m_Engine.GetSceneManager().SaveScene(path);
		UpdateWindowTitle();
	}

	void EditorApp::MenuBarCommand(WPARAM wParam) {
		switch (LOWORD(wParam)) {
		case ID_WINDOW_NEWWINDOW:
			m_WindowManager.NewWindow<GUIController::Window::DefaultWindowController>()->Initialize();
			break;
		case ID_FILE_NEWSCENE:
			HandleNewScene();
			break;
		case ID_FILE_OPENSCENE:
			HandleOpenScene();
			break;
		case ID_FILE_SAVESCENE:
			HandleSaveScene();
			break;
		case ID_FILE_SAVESCENEAS:
			HandleSaveSceneAs();
			break;
		}
	}

}
