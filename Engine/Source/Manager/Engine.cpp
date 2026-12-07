#include "Engine.h"

#include "Engine/Source/Render/RenderManager.h"
#include "Engine/Source/Manager/ObjectManager.h"
#include "Engine/Source/GameObject/GameObject.h"
#include "Engine/Source/Component/Camera/Camera.h"
#include "Engine/Source/Component/Polygon/Light.h"
#include "Engine/Source/Component/Transform/Transform.h"
#include "Engine/Source/Component/PostProcessComponent.h"
#include "Engine/Source/Utility/WorldInitializer.h"
#include "Engine/Source/Utility/FrameTime.h"
#include "Engine/Source/Utility/Profiler.h"
#include "Engine/Source/Input/Input.h"
#include "Engine/Source/Script/ScriptSystem.h"
#include "Engine/Source/Scene/SceneManager.h"
#include "Engine/Source/Asset/MaterialAsset.h"

#include <filesystem>

namespace EngineCore {

	Engine::Engine() {
		m_ObjectManager = Manager::ObjectManager::GetInstance();
		// Lua VM は描画デバイスに依存しないので、最初に作っておく（exe が Initialize の前に設定できるように）
		m_ScriptSystem = std::make_unique<Script::ScriptSystem>();
		m_SceneManager = std::make_unique<Scene::SceneManager>(m_ObjectManager);
	}

	Engine::~Engine() {
		// Material::m_TextureBlock のデリータが RenderManager へアクセスするため、
		// m_RenderManager が破棄される前に GPU 完了待ち・全オブジェクト解放・マテリアルキャッシュ解放を行う
		if (m_RenderManager) {
			m_RenderManager->WaitGPU();
		}
		if (m_ObjectManager) {
			m_ObjectManager->ClearAllObjects();
		}
		Asset::ClearMaterialCache();
	}

	void Engine::Initialize(HWND hWnd, ResourcePath::Layout layout) {
		ResourcePath::SetLayout(layout);
		Input::Initialize(hWnd);
		m_RenderManager = std::make_unique<Render::RenderManager>(hWnd);
	}

	void Engine::LoadScripts() {
		m_ScriptSystem->LoadScripts();
	}

	void Engine::LoadScriptsFromPack(const void* data, std::size_t size) {
		m_ScriptSystem->LoadScriptsFromPack(data, size);
	}

	void Engine::CreateDefaultScene() {
		// Initialize default world objects (plane, light, camera)
		Utility::InitializeWorld(m_ObjectManager);

		// Create PostProcessManager GameObject automatically
		auto postProcessObj = m_ObjectManager->CreateObject();
		postProcessObj->SetName("PostProcessManager");
		postProcessObj->AddComponent<General::Transform>();
		postProcessObj->AddComponent<General::PostProcessComponent>();
	}

	void Engine::LoadInitialScene() {
		const std::string defaultScenePath = ResourcePath::Scene("Main.scene.yaml");
		std::error_code ec;
		const std::filesystem::path fsPath(reinterpret_cast<const char8_t*>(defaultScenePath.c_str()));
		if (std::filesystem::is_regular_file(fsPath, ec)) {
			if (m_SceneManager->LoadSceneImmediate(defaultScenePath)) {
				return;
			}
		}
		CreateDefaultScene();
	}

	void Engine::Update(Time::TickMode mode) {
		{
			PROFILE_CPU_SCOPE("Time & Input");
			// このフレームの経過時間と入力を、オブジェクトの Update より先に確定する
			Time::Tick(mode);
			Input::Update();
		}

		{
			PROFILE_CPU_SCOPE("ScriptSystem::Update");
			// スクリプトのホットリロード（エディタだけ）。コールバックの途中でクラスが入れ替わらないよう、オブジェクトの Update より前に行う
			m_ScriptSystem->Update();
		}

		{
			PROFILE_CPU_SCOPE("FlushRemovedObjects");
			// 前フレームのGUIで要求された削除を、コマンド記録前に処理する
			m_ObjectManager->FlushRemovedObjects();
		}

		{
			PROFILE_CPU_SCOPE("SceneManager::ConsumePending");
			// スクリプト等から予約されたシーン切替をフレーム境界で実行する
			m_SceneManager->ConsumePendingSceneLoad();
		}

		{
			PROFILE_CPU_SCOPE("ObjectManager::UpdateObjects");
			// Update scene objects
			m_ObjectManager->UpdateObjects();
		}

		{
			PROFILE_CPU_SCOPE("ObjectManager::LateUpdateObjects");
			// 全オブジェクトの Update の後（カメラの追従など、動いた後の位置を使う処理のため）
			m_ObjectManager->LateUpdateObjects();
		}
	}

	void Engine::UpdatePaused(std::optional<std::uint64_t> editorCameraObjectID) {
		{
			PROFILE_CPU_SCOPE("Time & Input");
			Time::Tick(Time::TickMode::PausedNoAdvance);
			Input::Update();
		}

		{
			PROFILE_CPU_SCOPE("FlushRemovedObjects");
			m_ObjectManager->FlushRemovedObjects();
		}

		if (editorCameraObjectID.has_value()) {
			PROFILE_CPU_SCOPE("ObjectManager::UpdateObjects");
			m_ObjectManager->UpdateObjectByID(*editorCameraObjectID);
		}
	}

	void Engine::BeginFrame() {
		PROFILE_CPU_SCOPE("BeginFrame (PendingResizes)");
		// Handle any safely deferred render target resizes
		m_RenderManager->ApplyPendingResizes();
	}

	void Engine::RenderView(General::Camera* camera, Render::RenderTargetType target) {
		if (!camera) {
			// Clear the target to black if no active camera exists without touching G-Buffer state
			m_RenderManager->ClearViewTarget(target);
			return;
		}

		// シャドウの箱がこのビューのカメラを追従できるよう、シャドウパスの前に設定する
		General::Camera::SetActiveCamera(camera);
		m_RenderManager->SetCurrentTarget(Render::RenderTargetType::SHADOW_BUFFER);
		for (auto light : FindLights()) {
			if (light) {
				m_RenderManager->DrawGeometryBegin();
				for (int cascade = 0; cascade < General::Light::CASCADE_COUNT; cascade++) {
					m_RenderManager->BeginShadowCascade(cascade);  // アトラス上の枠(ビューポート)を移す
					light->SetCurrentCascade(cascade);           // LightProjectionをこの段の射影に
					light->Draw();
					m_ObjectManager->DrawObjects();
				}
				m_RenderManager->DrawEnd();
			}
		}
		m_RenderManager->SetCurrentTarget(target);
		m_RenderManager->DrawGeometryBegin();
		m_ObjectManager->DrawObjects();
		m_RenderManager->DrawEnd();
	}

	void Engine::EndFrame() {
		m_RenderManager->FrameEnd();
	}

	General::Camera* Engine::FindGameCamera(const std::optional<std::uint64_t>& excludeObjectID) {
		auto& objects = m_ObjectManager->GetObjects();
		for (const auto& entry : objects) {
			if (entry.object && entry.object->IsActive() &&
				(!excludeObjectID || entry.object->GetID() != *excludeObjectID)) {
				auto camera = entry.object->GetComponent<General::Camera>();
				if (camera) {
					return camera;
				}
			}
		}
		return nullptr;
	}

	std::vector<General::Light*> Engine::FindLights() {
		auto& objects = m_ObjectManager->GetObjects();
		std::vector<General::Light*> lights;
		for (const auto& entry : objects) {
			if (entry.object && entry.object->IsActive() &&
				entry.object->GetComponent<General::Light>()) {
				lights.push_back(entry.object->GetComponent<General::Light>());
			}
		}
		return lights;
	}
}
