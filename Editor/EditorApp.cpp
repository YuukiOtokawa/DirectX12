#include "EditorApp.h"

#include "Editor/Resource/resource.h"

#include "Engine/Source/Render/RenderManager.h"
#include "Engine/Source/Manager/ObjectManager.h"
#include "Engine/Source/GameObject/GameObject.h"
#include "Editor/GUIController/DefaultWindowController.h"
#include "Editor/GUIController/ProjectWindowController.h"
#include "Editor/GUIController/SceneViewWindowController.h"
#include "Editor/GUIController/GameViewWindowController.h"
#include "Editor/GUIController/GraphicsDebugWindowController.h"
#include "Editor/GUIController/HierarchyWindowController.h"
#include "Editor/GUIController/LogWindowController.h"
#include "Editor/GUIController/InspectorWindowController.h"
#include "Editor/GUIController/StyleEditorWindowController.h"
#include "Engine/Source/Component/Camera/Camera.h"
#include "Engine/Source/Component/Transform/Transform.h"
#include "Editor/Component/EditorCameraController.h"
#include "Engine/Source/Asset/MaterialAsset.h"
#include "Engine/Source/Asset/MeshAsset.h"
#include "Engine/Source/Input/Input.h"
#include "Engine/Source/Render/Material.h"
#include "Engine/Source/Script/ScriptSystem.h"
#include "Engine/Source/Scene/SceneManager.h"
#include "Engine/Source/Utility/Log.h"
#include "Engine/Source/Utility/Profiler.h"
#include "Engine/Source/Utility/FrameTime.h"
#include "Engine/Source/Utility/ResourcePath.h"
#include "Editor/Utility/EditorDragDrop.h"
#include "Editor/Utility/FileOperations.h"
#include "Editor/Utility/FilePicker.h"
#include "ThirdParty/ImGui/Code/imgui.h"
#include "Tools/AssetPipeline/ModelImporter.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <shellapi.h>

namespace Editor {

	namespace {
		std::string ToLowerAscii(std::string value) {
			for (char& c : value) {
				if (c >= 'A' && c <= 'Z') {
					c = static_cast<char>(c - 'A' + 'a');
				}
			}
			return value;
		}

		std::string NormalizeAbsoluteForMatch(const std::filesystem::path& p) {
			if (p.empty()) {
				return {};
			}
			std::error_code ec;
			std::filesystem::path absPath = std::filesystem::absolute(p, ec);
			if (ec || absPath.empty()) {
				absPath = p;
			}
			std::string s = FileOperations::PathToUtf8(absPath.lexically_normal());
			while (s.size() > 1 && s.back() == '/') {
				if (s.size() == 3 && s[1] == ':') {
					break;
				}
				s.pop_back();
			}
			return s;
		}

		bool RebaseMovedAssetPath(
			const std::string& currentUtf8,
			const std::string& oldUtf8,
			const std::string& newUtf8,
			std::string& outUpdatedUtf8) {
			if (currentUtf8.empty() || oldUtf8.empty() || newUtf8.empty()) {
				return false;
			}
			const std::string curNorm = NormalizeAbsoluteForMatch(FileOperations::PathFromUtf8(currentUtf8));
			const std::string oldNorm = NormalizeAbsoluteForMatch(FileOperations::PathFromUtf8(oldUtf8));
			const std::string curLower = ToLowerAscii(curNorm);
			const std::string oldLower = ToLowerAscii(oldNorm);

			if (curLower == oldLower) {
				outUpdatedUtf8 = newUtf8;
				return true;
			}
			if (curLower.size() > oldLower.size() &&
				curLower.compare(0, oldLower.size(), oldLower) == 0) {
				const std::filesystem::path newBase = FileOperations::PathFromUtf8(newUtf8);
				if (oldLower.back() == '/') {
					outUpdatedUtf8 = FileOperations::PathToUtf8(
						newBase / FileOperations::PathFromUtf8(curNorm.substr(oldLower.size())));
					return true;
				}
				if (curLower[oldLower.size()] == '/') {
					outUpdatedUtf8 = FileOperations::PathToUtf8(
						newBase / FileOperations::PathFromUtf8(curNorm.substr(oldLower.size() + 1)));
					return true;
				}
			}
			return false;
		}

		bool IsSameOrUnderPath(const std::string& currentUtf8, const std::string& targetUtf8) {
			if (currentUtf8.empty() || targetUtf8.empty()) {
				return false;
			}
			const std::string curLower = ToLowerAscii(NormalizeAbsoluteForMatch(FileOperations::PathFromUtf8(currentUtf8)));
			const std::string targetLower = ToLowerAscii(NormalizeAbsoluteForMatch(FileOperations::PathFromUtf8(targetUtf8)));
			if (curLower == targetLower) {
				return true;
			}
			if (curLower.size() > targetLower.size() &&
				curLower.compare(0, targetLower.size(), targetLower) == 0) {
				return targetLower.back() == '/' || curLower[targetLower.size()] == '/';
			}
			return false;
		}
	} // namespace

	EditorApp* EditorApp::m_Instance = nullptr;

	EditorApp::EditorApp(HWND hWnd) {
		m_Instance = this;
		EngineCore::ResourcePath::SetEngineRoot(ProjectManager::ResolveEngineRoot());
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
		if (m_InspectorWindow) {
			m_InspectorWindow->ClearCachedMaterial();
		}
		m_Instance = nullptr;
	}

	void EditorApp::Initialize(HWND hWnd) {
		m_WindowHandle = hWnd;
		m_ImGuiController.Initialize(hWnd);
		m_UiThemeManager.Initialize();
		m_ImGuiController.SetThemeManager(&m_UiThemeManager);
		m_WindowManager.Initialize();
		if (auto* w = m_WindowManager.FindWindow<GUIController::Window::StyleEditorWindowController>()) {
			w->Setup(&m_UiThemeManager, m_WindowHandle);
		}

		GUIController::Gui::DefaultDockLabels dockLabels;
		if (auto* w = m_WindowManager.FindWindow<GUIController::Window::SceneViewWindowController>()) dockLabels.sceneView = w->GetWindowLabel();
		if (auto* w = m_WindowManager.FindWindow<GUIController::Window::GameViewWindowController>()) dockLabels.gameView = w->GetWindowLabel();
		if (auto* w = m_WindowManager.FindWindow<GUIController::Window::HierarchyWindowController>()) dockLabels.hierarchy = w->GetWindowLabel();
		if (auto* w = m_WindowManager.FindWindow<GUIController::Window::ProjectWindowController>()) dockLabels.project = w->GetWindowLabel();
		if (auto* w = m_WindowManager.FindWindow<GUIController::Window::LogWindowController>()) dockLabels.log = w->GetWindowLabel();
		if (auto* w = m_WindowManager.FindWindow<GUIController::Window::InspectorWindowController>()) dockLabels.inspector = w->GetWindowLabel();
		m_ImGuiController.SetDefaultDockLabels(dockLabels);

		m_InspectorWindow = m_WindowManager.FindWindow<GUIController::Window::InspectorWindowController>();
		m_ProjectWindow = m_WindowManager.FindWindow<GUIController::Window::ProjectWindowController>();
		if (m_ProjectWindow) {
			GUIController::Window::ProjectWindowCallbacks callbacks;
			callbacks.onOpenScene = [this](const std::string& scenePath) {
				RequestOpenScene(scenePath);
			};
			callbacks.onSetStartupScene = [this](const std::string& relativeToScenesDir) {
				ProjectConfig cfg = m_ProjectManager.GetCurrentProjectConfig();
				cfg.startupScene = relativeToScenesDir;
				std::string err;
				if (!m_ProjectManager.UpdateCurrentProjectConfig(cfg, &err)) {
					EngineCore::Log::Write(EngineCore::Log::Level::Error, "[Editor] Failed to update startup scene: " + err);
				} else {
					EngineCore::Log::Write(EngineCore::Log::Level::Info, "[Editor] Startup scene set to: " + relativeToScenesDir);
				}
			};
			callbacks.onActiveSceneChanged = [this]() {
				UpdateWindowTitle();
			};
			callbacks.onAssetSelected = [this](const std::string& assetPath) {
				SetSelectedAssetPath(assetPath);
			};
			callbacks.onAssetMoved = [this](const std::string& oldPath, const std::string& newPath) {
				UpdateSelectedAssetPathAfterMove(oldPath, newPath);
			};
			callbacks.onAssetDeleted = [this](const std::string& deletedPath) {
				ClearSelectedAssetPathIfDeleted(deletedPath);
			};
			callbacks.isPlaying = [this]() {
				return m_IsPlaying;
			};
			m_ProjectWindow->SetCallbacks(callbacks);
		}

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

		m_AppMode = AppMode::ProjectHub;
		m_ProjectHubView.RefreshRecentProjects();
		UpdateMenuState();
		UpdateWindowTitle();

		// コマンドライン引数でプロジェクトパスが渡された場合は直接開く
		int argc = 0;
		LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
		if (argv) {
			if (argc >= 2 && argv[1] && argv[1][0] != L'\0') {
				const std::filesystem::path cmdPath(argv[1]);
				std::error_code ec;
				if (std::filesystem::is_regular_file(ProjectManager::GetProjectConfigFilePath(cmdPath), ec)) {
					RequestOpenProject(cmdPath);
				}
			}
			LocalFree(argv);
		}
	}

	void EditorApp::Update() {
		EngineCore::Profiler::BeginFrame(EngineCore::Time::GetFrameCount() + 1);
		PROFILE_CPU_SCOPE("Update");

		if (m_AppMode == AppMode::Editor) {
			m_ImGuiController.SaveLayoutIfWanted(
				FileOperations::PathFromUtf8(EngineCore::ResourcePath::ProjectSettingsDir()));
		}

		// プロジェクト切替・シーン切替・終了などの操作をフレーム境界（コマンド記録前）で処理する
		ExecutePendingAction();
		if (m_WindowHandle && !IsWindow(m_WindowHandle)) {
			EngineCore::Profiler::EndFrame();
			return;
		}

		if (m_AppMode == AppMode::ProjectHub) {
			EngineCore::Time::Tick(EngineCore::Time::TickMode::PausedNoAdvance);
			EngineCore::Input::Update();
			m_SystemMonitor.Update();
			return;
		}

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
		auto& sceneManager = m_Engine.GetSceneManager();
		if (sceneManager.GetCurrentSceneName() != prevSceneName ||
			sceneManager.IsDirty() != m_LastTitleDirtyState) {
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
		if (!m_WindowHandle || !IsWindow(m_WindowHandle)) {
			return;
		}
		using EngineCore::Render::RenderTargetType;
		using EngineCore::Render::SceneDebugMode;

		auto& renderManager = m_Engine.GetRenderManager();
		{
			PROFILE_CPU_SCOPE("Draw");

			renderManager.BeginFrameStats();

			m_Engine.BeginFrame();
			renderManager.BeginGpuFrame(EngineCore::Time::GetFrameCount());

			if (m_AppMode == AppMode::ProjectHub) {
				PROFILE_CPU_SCOPE("ProjectHub Pass");
				renderManager.BeginGpuScope("ImGui");

				renderManager.SetCurrentTarget(RenderTargetType::BACK_BUFFER);
				renderManager.DrawGeometryBegin();

				m_ImGuiController.BeginFrame(false);
				EngineCore::Input::SetEnabled(false);

				m_ProjectHubView.Draw(m_WindowHandle, [this](const std::filesystem::path& projectRoot) {
					RequestOpenProject(projectRoot);
				});

				renderManager.DrawEnd();
				renderManager.TransitionLightedColorToSRV();
				m_ImGuiController.EndFrame();
				renderManager.TransitionLightedColorToRT();

				renderManager.EndGpuScope();
			} else {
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

				const auto* gameViewWindow = m_WindowManager.FindWindow<GUIController::Window::GameViewWindowController>();
				const auto* sceneViewWindow = m_WindowManager.FindWindow<GUIController::Window::SceneViewWindowController>();
				const auto* debugWindow = m_WindowManager.FindWindow<GUIController::Window::GraphicsDebugWindowController>();

				const bool isDebugWindowVisible = (debugWindow != nullptr && debugWindow->IsVisible());
				const bool shouldRenderGameView =
					(!gameViewWindow || gameViewWindow->IsVisible()) ||
					(isDebugWindowVisible && m_DebugViewSource == DebugViewSource::GameView);
				const bool shouldRenderSceneView =
					(!sceneViewWindow || sceneViewWindow->IsVisible()) ||
					(isDebugWindowVisible && m_DebugViewSource == DebugViewSource::SceneView);

				if (m_DebugViewSource == DebugViewSource::GameView) {
					if (shouldRenderSceneView) {
						renderSceneView();
					}
					if (shouldRenderGameView) {
						renderGameView();
					}
				} else {
					if (shouldRenderGameView) {
						renderGameView();
					}
					if (shouldRenderSceneView) {
						renderSceneView();
					}
				}

				// --- 3. ImGui Pass (To Back Buffer) ---
				{
					PROFILE_CPU_SCOPE("ImGui Pass");
					renderManager.BeginGpuScope("ImGui");

					renderManager.SetCurrentTarget(RenderTargetType::BACK_BUFFER);
					renderManager.DrawGeometryBegin();

					m_ImGuiController.BeginFrame(true);

					// ゲームへの入力は、Game View にフォーカスがあるときだけ（GameViewWindowController が true に戻す）
					// ここで決めた値が次フレームの Engine::Update で使われる
					EngineCore::Input::SetEnabled(false);

					DrawToolbar();

					m_WindowManager.Draw();
					m_WindowManager.DrawWindows();

					DrawDirtyConfirmModal();
					DrawProjectSettingsModal();

					renderManager.DrawEnd();
					renderManager.TransitionLightedColorToSRV();
					m_ImGuiController.EndFrame();
					renderManager.TransitionLightedColorToRT();

					renderManager.EndGpuScope();
				}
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

	void EditorApp::DrawDirtyConfirmModal() {
		if (m_OpenDirtyConfirmModal) {
			ImGui::OpenPopup("Unsaved Changes");
			m_OpenDirtyConfirmModal = false;
		}

		ImVec2 center = ImGui::GetMainViewport()->GetCenter();
		ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));

		if (!ImGui::BeginPopupModal("Unsaved Changes", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
			return;
		}

		const bool sceneDirty = m_Engine.GetSceneManager().IsDirty();
		const bool checkMaterials =
			m_DirtyConfirmAction.type == PendingActionType::OpenProject ||
			m_DirtyConfirmAction.type == PendingActionType::CloseToHub ||
			m_DirtyConfirmAction.type == PendingActionType::ExitApp;
		const bool materialsDirty = checkMaterials && EngineCore::Asset::HasDirtyMaterials();

		if (sceneDirty && materialsDirty) {
			ImGui::TextUnformatted("The current scene and one or more materials have unsaved changes. Save before continuing?");
		} else if (materialsDirty) {
			ImGui::TextUnformatted("One or more materials have unsaved changes. Save before continuing?");
		} else {
			ImGui::TextUnformatted("The current scene has unsaved changes. Save before continuing?");
		}
		ImGui::Spacing();
		ImGui::Separator();
		ImGui::Spacing();

		if (ImGui::Button("Save & Continue", ImVec2(140.0f, 0.0f))) {
			m_PendingAction = m_DirtyConfirmAction;
			m_PendingAction.saveFirst = true;
			m_DirtyConfirmAction = {};
			ImGui::CloseCurrentPopup();
		}

		ImGui::SameLine();
		if (ImGui::Button("Don't Save", ImVec2(120.0f, 0.0f))) {
			m_PendingAction = m_DirtyConfirmAction;
			m_DirtyConfirmAction = {};
			ImGui::CloseCurrentPopup();
		}

		ImGui::SameLine();
		if (ImGui::Button("Cancel", ImVec2(100.0f, 0.0f))) {
			m_DirtyConfirmAction = {};
			ImGui::CloseCurrentPopup();
		}

		ImGui::EndPopup();
	}

	void EditorApp::DrawProjectSettingsModal() {
		if (m_OpenProjectSettingsModal) {
			ImGui::OpenPopup("Project Settings");
			m_OpenProjectSettingsModal = false;
		}

		ImVec2 center = ImGui::GetMainViewport()->GetCenter();
		ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
		ImGui::SetNextWindowSize(ImVec2(460.0f, 0.0f), ImGuiCond_Appearing);

		if (!ImGui::BeginPopupModal("Project Settings", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
			return;
		}

		ImGui::TextUnformatted("Project Name");
		ImGui::SetNextItemWidth(-1.0f);
		ImGui::InputText("##SettingsProjectName", m_SettingsNameBuf, sizeof(m_SettingsNameBuf));

		ImGui::Spacing();
		ImGui::TextUnformatted("Startup Scene");
		const char* previewValue = "(None)";
		if (m_SelectedStartupSceneIndex >= 0 &&
			m_SelectedStartupSceneIndex < static_cast<int>(m_AvailableSceneRelPaths.size())) {
			previewValue = m_AvailableSceneRelPaths[m_SelectedStartupSceneIndex].c_str();
		}
		ImGui::SetNextItemWidth(-1.0f);
		if (ImGui::BeginCombo("##SettingsStartupScene", previewValue)) {
			for (int i = 0; i < static_cast<int>(m_AvailableSceneRelPaths.size()); ++i) {
				const bool isSelected = (i == m_SelectedStartupSceneIndex);
				if (ImGui::Selectable(m_AvailableSceneRelPaths[i].c_str(), isSelected)) {
					m_SelectedStartupSceneIndex = i;
				}
				if (isSelected) {
					ImGui::SetItemDefaultFocus();
				}
			}
			ImGui::EndCombo();
		}

		std::string validationError;
		const std::string newName(m_SettingsNameBuf);
		if (newName.empty()) {
			validationError = "Project name cannot be empty.";
		}

		if (!validationError.empty()) {
			ImGui::Spacing();
			ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "%s", validationError.c_str());
		} else if (!m_ProjectSettingsError.empty()) {
			ImGui::Spacing();
			ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "%s", m_ProjectSettingsError.c_str());
		}

		ImGui::Spacing();
		ImGui::Separator();
		ImGui::Spacing();

		ImGui::BeginDisabled(!validationError.empty());
		if (ImGui::Button("Save", ImVec2(120.0f, 0.0f))) {
			ProjectConfig updated = m_ProjectManager.GetCurrentProjectConfig();
			updated.name = newName;
			if (m_SelectedStartupSceneIndex >= 0 &&
				m_SelectedStartupSceneIndex < static_cast<int>(m_AvailableSceneRelPaths.size())) {
				updated.startupScene = m_AvailableSceneRelPaths[m_SelectedStartupSceneIndex];
			}

			std::string err;
			if (m_ProjectManager.UpdateCurrentProjectConfig(updated, &err)) {
				ProjectManager::RecordRecentProject(updated.name, m_ProjectManager.GetCurrentProjectRoot());
				m_ProjectSettingsError.clear();
				UpdateWindowTitle();
				ImGui::CloseCurrentPopup();
			} else {
				m_ProjectSettingsError = err.empty() ? "Failed to save project settings." : err;
			}
		}
		ImGui::EndDisabled();

		ImGui::SameLine();
		if (ImGui::Button("Cancel", ImVec2(120.0f, 0.0f))) {
			m_ProjectSettingsError.clear();
			ImGui::CloseCurrentPopup();
		}

		ImGui::EndPopup();
	}

	void EditorApp::UpdateWindowTitle() {
		if (!m_WindowHandle) return;
		m_LastTitleDirtyState = (m_AppMode == AppMode::Editor) && m_Engine.GetSceneManager().IsDirty();

		std::string title;
		if (m_AppMode == AppMode::ProjectHub) {
			title = "Asteroid Editor - Project Hub";
		} else {
			const std::string& projectName = m_ProjectManager.GetCurrentProjectConfig().name;
			const std::string& sceneName = m_Engine.GetSceneManager().GetCurrentSceneName();
			title = "Asteroid Editor - " +
				(projectName.empty() ? std::string("Untitled Project") : projectName) +
				" - " +
				(sceneName.empty() ? std::string("Untitled") : sceneName);
			if (m_Engine.GetSceneManager().IsDirty()) {
				title += "*";
			}
			if (m_IsPlaying) {
				title += " [Playing]";
			}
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

	void EditorApp::UpdateMenuState() {
		if (!m_WindowHandle) return;
		HMENU hMenu = GetMenu(m_WindowHandle);
		if (!hMenu) return;

		const UINT flags = MF_BYCOMMAND | (m_AppMode == AppMode::Editor ? MF_ENABLED : MF_GRAYED);
		EnableMenuItem(hMenu, ID_FILE_NEWSCENE, flags);
		EnableMenuItem(hMenu, ID_FILE_OPENSCENE, flags);
		EnableMenuItem(hMenu, ID_FILE_SAVESCENE, flags);
		EnableMenuItem(hMenu, ID_FILE_SAVESCENEAS, flags);
		EnableMenuItem(hMenu, ID_FILE_PROJECTSETTINGS, flags);
		EnableMenuItem(hMenu, ID_FILE_SWITCHPROJECT, flags);
		EnableMenuItem(hMenu, ID_WINDOW_NEWWINDOW, flags);
		EnableMenuItem(hMenu, ID_WINDOW_RESETLAYOUT, flags);
		EnableMenuItem(hMenu, ID_WINDOW_STYLECUSTOMIZER, flags);
		DrawMenuBar(m_WindowHandle);
	}

	void EditorApp::QueueTransitionAction(const PendingAction& action) {
		if (m_OpenDirtyConfirmModal || m_DirtyConfirmAction.type != PendingActionType::None) {
			return;
		}
		const bool isProjectTransition =
			action.type == PendingActionType::OpenProject ||
			action.type == PendingActionType::CloseToHub;
		const bool hasUnsavedChanges =
			m_Engine.GetSceneManager().IsDirty() ||
			(isProjectTransition && EngineCore::Asset::HasDirtyMaterials());
		if (m_AppMode == AppMode::Editor && hasUnsavedChanges) {
			m_DirtyConfirmAction = action;
			m_OpenDirtyConfirmModal = true;
		} else {
			m_PendingAction = action;
		}
	}

	void EditorApp::RequestOpenProject(const std::filesystem::path& projectRoot) {
		PendingAction action;
		action.type = PendingActionType::OpenProject;
		action.projectRoot = projectRoot;
		QueueTransitionAction(action);
	}

	void EditorApp::RequestCloseToHub() {
		PendingAction action;
		action.type = PendingActionType::CloseToHub;
		QueueTransitionAction(action);
	}

	void EditorApp::RequestOpenScene(const std::string& scenePath) {
		PendingAction action;
		action.type = PendingActionType::OpenScene;
		action.scenePath = scenePath;
		QueueTransitionAction(action);
	}

	void EditorApp::RequestNewScene() {
		PendingAction action;
		action.type = PendingActionType::NewScene;
		QueueTransitionAction(action);
	}

	void EditorApp::ExecutePendingAction() {
		if (m_PendingAction.type == PendingActionType::None) {
			return;
		}

		const PendingAction action = m_PendingAction;
		m_PendingAction = {};

		if (action.saveFirst) {
			if (m_IsPlaying) {
				StopPlayMode();
			}
			auto& sceneManager = m_Engine.GetSceneManager();
			if (sceneManager.IsDirty()) {
				bool saved = false;
				if (sceneManager.GetCurrentScenePath().empty()) {
					saved = HandleSaveSceneAs();
				} else {
					saved = sceneManager.SaveCurrentScene();
					UpdateWindowTitle();
				}
				if (!saved) {
					return;
				}
			}
			const bool isProjectOrExit =
				action.type == PendingActionType::OpenProject ||
				action.type == PendingActionType::CloseToHub ||
				action.type == PendingActionType::ExitApp;
			if (isProjectOrExit) {
				for (const auto& dirtyMat : EngineCore::Asset::GetDirtyMaterials()) {
					if (!EngineCore::Asset::SaveMaterial(dirtyMat)) {
						// m_PendingAction / m_DirtyConfirmAction は既にクリア済みのため、ここで遷移・終了を安全に中断する
						const std::string matPath = dirtyMat ? dirtyMat->GetAssetPath() : std::string("(null)");
						EngineCore::Log::Write(
							EngineCore::Log::Level::Error,
							"[Editor] Failed to save material '" + matPath + "'; aborting transition/exit.");
						return;
					}
				}
			}
		}

		switch (action.type) {
		case PendingActionType::OpenProject:
			OpenProject(action.projectRoot);
			break;
		case PendingActionType::CloseToHub:
			CloseProjectToHub();
			break;
		case PendingActionType::OpenScene:
			if (m_IsPlaying) {
				StopPlayMode();
			}
			m_Engine.GetSceneManager().LoadSceneImmediate(action.scenePath);
			UpdateWindowTitle();
			break;
		case PendingActionType::NewScene:
			if (m_IsPlaying) {
				StopPlayMode();
			}
			m_Engine.GetSceneManager().NewScene(true);
			UpdateWindowTitle();
			break;
		case PendingActionType::ExitApp:
			if (m_IsPlaying) {
				StopPlayMode();
			}
			if (m_AppMode == AppMode::Editor && m_ProjectManager.IsProjectOpen()) {
				m_ImGuiController.SaveLayoutToCurrentProject(
					FileOperations::PathFromUtf8(EngineCore::ResourcePath::ProjectSettingsDir()));
			}
			m_Engine.GetRenderManager().WaitGPU();
			DestroyWindow(m_WindowHandle);
			break;
		case PendingActionType::None:
			break;
		}
	}

	bool EditorApp::OpenProject(const std::filesystem::path& projectRoot) {
		ProjectConfig newConfig;
		std::string loadError;
		if (!ProjectManager::LoadProjectConfig(projectRoot, newConfig, &loadError)) {
			EngineCore::Log::Write(EngineCore::Log::Level::Error, "[Editor] Failed to load project: " + loadError);
			if (m_AppMode == AppMode::ProjectHub) {
				m_ProjectHubView.ShowError("Failed to open project:\n" + loadError);
			}
			return false;
		}

		// 1. Play モード停止
		if (m_IsPlaying) {
			StopPlayMode();
		}

		// 2. 旧プロジェクトのレイアウト保存
		if (m_AppMode == AppMode::Editor && m_ProjectManager.IsProjectOpen()) {
			m_ImGuiController.SaveLayoutToCurrentProject(
				FileOperations::PathFromUtf8(EngineCore::ResourcePath::ProjectSettingsDir()));
		}

		// 3. GPU 完了待ち
		m_Engine.GetRenderManager().WaitGPU();

		// 4. シーン・オブジェクトのクリーンアップ（永続オブジェクト EditorCamera は残る）
		m_Engine.GetSceneManager().NewScene(false);
		m_Engine.GetObjectManager().FlushRemovedObjects();
		m_PlaySnapshotYaml.clear();
		m_PlaySnapshotScenePath.clear();
		ClearSelectedAssetPath();
		if (m_InspectorWindow) {
			m_InspectorWindow->ClearCachedMaterial();
		}
		EngineCore::Asset::ClearMaterialCache();

		// 5. スクリプトシステムの完全リセット
		m_Engine.GetScriptSystem().Reset();

		// 6. カスタムパイプライン・シェーダーキャッシュのクリア
		m_Engine.GetRenderManager().ClearCustomPipelines();

		// 7. ResourcePath と ProjectManager の切り替え
		const std::string rootUtf8 = FileOperations::PathToUtf8(projectRoot);
		EngineCore::ResourcePath::SetProjectRoot(rootUtf8);
		m_ProjectManager.SetCurrentProject(projectRoot, newConfig);
		ProjectManager::RecordRecentProject(newConfig.name, projectRoot);
		m_AppMode = AppMode::Editor;
		UpdateMenuState();

		// 8. プロジェクト固有レイアウト（imgui.ini）のロード
		m_ImGuiController.ApplyProjectLayout(
			FileOperations::PathFromUtf8(EngineCore::ResourcePath::ProjectSettingsDir()));

		// 9. スクリプト＆初期シーンの読み込み
		m_Engine.LoadScripts();
		const std::string startupScene = newConfig.startupScene.empty()
			? std::string("Main.scene.yaml")
			: newConfig.startupScene;
		const std::string startupScenePath = EngineCore::ResourcePath::Scene(startupScene);
		const std::filesystem::path scenesDir = FileOperations::PathFromUtf8(EngineCore::ResourcePath::ProjectScenesDir());
		const std::filesystem::path startupSceneFile = FileOperations::PathFromUtf8(startupScenePath);
		std::error_code ec;
		if (EngineCore::ResourcePath::IsPathUnderDirectory(startupSceneFile, scenesDir) &&
			std::filesystem::is_regular_file(startupSceneFile, ec)) {
			if (!m_Engine.GetSceneManager().LoadSceneImmediate(startupScenePath)) {
				EngineCore::Log::Write(EngineCore::Log::Level::Warning, "[Editor] Failed to load startup scene; falling back to default scene: " + startupScenePath);
				m_Engine.GetSceneManager().NewScene(true);
			}
		} else {
			EngineCore::Log::Write(EngineCore::Log::Level::Warning, "[Editor] Startup scene missing or outside project Scenes directory; falling back to default scene: " + startupScene);
			m_Engine.GetSceneManager().NewScene(true);
		}

		// 10. UI 更新
		if (m_ProjectWindow) {
			m_ProjectWindow->Refresh();
		}
		UpdateWindowTitle();
		return true;
	}

	void EditorApp::CloseProjectToHub() {
		// 1. Play モード停止
		if (m_IsPlaying) {
			StopPlayMode();
		}

		// 2. 旧プロジェクトのレイアウト保存
		if (m_AppMode == AppMode::Editor && m_ProjectManager.IsProjectOpen()) {
			m_ImGuiController.SaveLayoutToCurrentProject(
				FileOperations::PathFromUtf8(EngineCore::ResourcePath::ProjectSettingsDir()));
		}

		// 3. GPU 完了待ち
		m_Engine.GetRenderManager().WaitGPU();

		// 4. シーン・オブジェクトのクリーンアップ
		m_Engine.GetSceneManager().NewScene(false);
		m_Engine.GetObjectManager().FlushRemovedObjects();
		m_PlaySnapshotYaml.clear();
		m_PlaySnapshotScenePath.clear();
		ClearSelectedAssetPath();
		if (m_InspectorWindow) {
			m_InspectorWindow->ClearCachedMaterial();
		}
		EngineCore::Asset::ClearMaterialCache();

		// 5. スクリプトシステムの完全リセット
		m_Engine.GetScriptSystem().Reset();

		// 6. カスタムパイプライン・シェーダーキャッシュのクリア
		m_Engine.GetRenderManager().ClearCustomPipelines();

		// 7. ProjectHub モードへ遷移
		m_ProjectManager.ClearCurrentProject();
		EngineCore::ResourcePath::ClearProjectRoot();
		m_AppMode = AppMode::ProjectHub;
		m_ProjectHubView.RefreshRecentProjects();
		UpdateMenuState();
		UpdateWindowTitle();
	}

	void EditorApp::RefreshAvailableScenesForSettings() {
		m_AvailableSceneRelPaths.clear();
		m_SelectedStartupSceneIndex = -1;

		const std::filesystem::path scenesDir =
			FileOperations::PathFromUtf8(EngineCore::ResourcePath::ProjectScenesDir());
		std::error_code ec;
		if (!std::filesystem::is_directory(scenesDir, ec)) {
			return;
		}

		for (const auto& entry : std::filesystem::recursive_directory_iterator(scenesDir, ec)) {
			if (ec || !entry.is_regular_file(ec)) {
				continue;
			}
			const std::string filename = FileOperations::PathToUtf8(entry.path().filename());
			constexpr const char* kExt = ".scene.yaml";
			const size_t extLen = std::strlen(kExt);
			if (filename.size() >= extLen &&
				filename.compare(filename.size() - extLen, extLen, kExt) == 0) {
				std::filesystem::path rel = std::filesystem::relative(entry.path(), scenesDir, ec);
				if (!ec) {
					m_AvailableSceneRelPaths.push_back(FileOperations::WideToUtf8(rel.generic_wstring()));
				}
			}
		}

		std::sort(m_AvailableSceneRelPaths.begin(), m_AvailableSceneRelPaths.end());

		const std::string& currentStartup = m_ProjectManager.GetCurrentProjectConfig().startupScene;
		for (int i = 0; i < static_cast<int>(m_AvailableSceneRelPaths.size()); ++i) {
			if (m_AvailableSceneRelPaths[i] == currentStartup) {
				m_SelectedStartupSceneIndex = i;
				break;
			}
		}
	}

	void EditorApp::StartPlayMode() {
		if (m_IsPlaying) return;
		auto& sceneManager = m_Engine.GetSceneManager();
		m_PlaySnapshotYaml = sceneManager.SerializeToString();
		m_PlaySnapshotScenePath = sceneManager.GetCurrentScenePath();
		m_PlaySnapshotWasDirty = sceneManager.IsDirty();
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
				if (m_PlaySnapshotWasDirty) {
					sceneManager.MarkDirty();
				} else {
					sceneManager.ClearDirty();
				}
				m_PlaySnapshotWasDirty = false;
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
		if (m_AppMode != AppMode::Editor) return;
		RequestNewScene();
	}

	void EditorApp::HandleOpenScene() {
		if (m_AppMode != AppMode::Editor) return;

		const std::wstring initialDir = EngineCore::ResourcePath::HasProjectRoot()
			? FileOperations::Utf8ToWide(EngineCore::ResourcePath::ProjectScenesDir())
			: L"";

		COMDLG_FILTERSPEC filters[] = {
			{ L"Scene Files (*.scene.yaml;*.yaml)", L"*.scene.yaml;*.yaml" },
			{ L"All Files (*.*)", L"*.*" }
		};
		const std::string path = OpenFileDialog(
			filters,
			_countof(filters),
			initialDir.empty() ? nullptr : initialDir.c_str(),
			m_WindowHandle);
		if (path.empty()) {
			return;
		}
		RequestOpenScene(path);
	}

	void EditorApp::HandleSaveScene() {
		if (m_AppMode != AppMode::Editor) return;

		// GameObject 未選択かつ .mat.yaml 選択中で未保存ならマテリアルを保存する
		// （共有マテリアルアセットへの変更は Unity 方式で Play 停止後も維持されるため、Play 中の Ctrl+S でも保存を許可する。
		//   シーン保存自体は直後の m_IsPlaying ガードで引き続き抑止する）
		if (m_Engine.GetObjectManager().GetSelectedObject() == nullptr &&
			!m_SelectedAssetPath.empty() &&
			Editor::DragDrop::ClassifyAssetPath(FileOperations::PathFromUtf8(m_SelectedAssetPath), false) ==
				Editor::DragDrop::AssetKind::Material) {
			const std::string selectedNormLower =
				ToLowerAscii(NormalizeAbsoluteForMatch(FileOperations::PathFromUtf8(m_SelectedAssetPath)));
			for (const auto& dirtyMat : EngineCore::Asset::GetDirtyMaterials()) {
				if (!dirtyMat) {
					continue;
				}
				const std::string matNormLower =
					ToLowerAscii(NormalizeAbsoluteForMatch(FileOperations::PathFromUtf8(dirtyMat->GetAssetPath())));
				if (!selectedNormLower.empty() && matNormLower == selectedNormLower) {
					EngineCore::Asset::SaveMaterial(dirtyMat);
					return;
				}
			}
		}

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

	bool EditorApp::HandleSaveSceneAs() {
		if (m_AppMode != AppMode::Editor) return false;
		if (m_IsPlaying) {
			EngineCore::Log::Write(EngineCore::Log::Level::Warning, "[Editor] Cannot save scene while playing. Stop Play mode first.");
			return false;
		}

		std::wstring initialDir;
		if (EngineCore::ResourcePath::HasProjectRoot()) {
			const std::string scenesDirUtf8 = EngineCore::ResourcePath::ProjectScenesDir();
			std::error_code ec;
			std::filesystem::create_directories(FileOperations::PathFromUtf8(scenesDirUtf8), ec);
			initialDir = FileOperations::Utf8ToWide(scenesDirUtf8);
		}

		COMDLG_FILTERSPEC filters[] = {
			{ L"Scene Files (*.scene.yaml)", L"*.scene.yaml" },
			{ L"YAML Files (*.yaml)", L"*.yaml" },
			{ L"All Files (*.*)", L"*.*" }
		};
		std::string path = SaveFileDialog(
			filters,
			_countof(filters),
			L"scene.yaml",
			L"Main.scene.yaml",
			initialDir.empty() ? nullptr : initialDir.c_str(),
			m_WindowHandle);
		if (path.empty()) {
			return false;
		}
		const bool saved = m_Engine.GetSceneManager().SaveScene(path);
		UpdateWindowTitle();
		return saved;
	}

	void EditorApp::HandleOpenProjectSettings() {
		if (m_AppMode != AppMode::Editor || !m_ProjectManager.IsProjectOpen()) return;
		const ProjectConfig& cfg = m_ProjectManager.GetCurrentProjectConfig();
		std::snprintf(m_SettingsNameBuf, sizeof(m_SettingsNameBuf), "%s", cfg.name.c_str());
		m_ProjectSettingsError.clear();
		RefreshAvailableScenesForSettings();
		m_OpenProjectSettingsModal = true;
	}

	void EditorApp::HandleResetLayout() {
		if (m_AppMode != AppMode::Editor) return;
		m_ImGuiController.ResetLayout();
	}

	bool EditorApp::HandleWindowCloseRequest() {
		if (m_AppMode != AppMode::Editor) {
			m_Engine.GetRenderManager().WaitGPU();
			return false;
		}

		if (m_OpenDirtyConfirmModal || m_DirtyConfirmAction.type != PendingActionType::None) {
			return true;
		}

		if (m_Engine.GetSceneManager().IsDirty() || EngineCore::Asset::HasDirtyMaterials()) {
			PendingAction action;
			action.type = PendingActionType::ExitApp;
			m_DirtyConfirmAction = action;
			m_OpenDirtyConfirmModal = true;
			return true;
		}

		if (m_IsPlaying) {
			StopPlayMode();
		}
		if (m_ProjectManager.IsProjectOpen()) {
			m_ImGuiController.SaveLayoutToCurrentProject(
				FileOperations::PathFromUtf8(EngineCore::ResourcePath::ProjectSettingsDir()));
		}
		m_Engine.GetRenderManager().WaitGPU();
		return false;
	}

	void EditorApp::UpdateSelectedAssetPathAfterMove(const std::string& oldPath, const std::string& newPath) {
		std::string updatedPath;
		if (RebaseMovedAssetPath(m_SelectedAssetPath, oldPath, newPath, updatedPath)) {
			m_SelectedAssetPath = std::move(updatedPath);
		}
	}

	void EditorApp::ClearSelectedAssetPathIfDeleted(const std::string& deletedPath) {
		if (IsSameOrUnderPath(m_SelectedAssetPath, deletedPath)) {
			m_SelectedAssetPath.clear();
		}
	}

	void EditorApp::MenuBarCommand(WPARAM wParam) {
		switch (LOWORD(wParam)) {
		case ID_WINDOW_NEWWINDOW:
			if (m_AppMode == AppMode::Editor) {
				m_WindowManager.NewWindow<GUIController::Window::DefaultWindowController>()->Initialize();
			}
			break;
		case ID_WINDOW_RESETLAYOUT:
			HandleResetLayout();
			break;
		case ID_WINDOW_STYLECUSTOMIZER:
			if (m_AppMode == AppMode::Editor) {
				if (auto* w = m_WindowManager.FindWindow<GUIController::Window::StyleEditorWindowController>()) {
					bool* isActive = w->GetIsActive();
					*isActive = !(*isActive);
					if (*isActive) {
						w->RequestFocus();
					}
				}
			}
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
		case ID_FILE_PROJECTSETTINGS:
			HandleOpenProjectSettings();
			break;
		case ID_FILE_SWITCHPROJECT:
			if (m_AppMode == AppMode::Editor) {
				RequestCloseToHub();
			}
			break;
		}
	}

}
