#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "Engine/Source/Manager/Main.h"
#include "Engine/Source/Render/RenderTargetType.h"
#include "Engine/Source/Utility/FrameTime.h"
#include "Engine/Source/Utility/ResourcePath.h"
#include "Engine/Public/EngineAPI.h"

namespace EngineCore::General {
	class Camera;
	class Light;
}

namespace EngineCore::Manager {
	class ObjectManager;
}

namespace EngineCore::Render {
	class RenderManager;
}

namespace EngineCore::Script {
	class ScriptSystem;
}

namespace EngineCore::Scene {
	class SceneManager;
}

namespace EngineCore {

	// エンジン本体。描画とオブジェクト管理を所有し、エディタ・製品の両方の exe から使う
	// エディタの UI やエディタカメラは持たない。それらは exe 側（EditorApp など）が持つ
	class ENGINE_API Engine {
		std::unique_ptr<Render::RenderManager> m_RenderManager;
		Manager::ObjectManager* m_ObjectManager = nullptr;
		std::unique_ptr<Script::ScriptSystem> m_ScriptSystem;
		std::unique_ptr<Scene::SceneManager> m_SceneManager;

	public:
		Engine();
		~Engine();

		// 描画デバイスを作る。ウィンドウ作成後、表示前に呼ぶ
		// layout はアセット・シェーダーの参照先（エディタは Repository、製品は Distribution）。シェーダーのコンパイル前に決める必要がある
		void Initialize(HWND hWnd, ResourcePath::Layout layout);

		// Lua スクリプトを読み込む。Initialize の後、CreateDefaultScene の前に呼ぶ
		// エディタは先に GetScriptSystem().SetWatchdogEnabled(true) で無限ループの見張りを有効にしておく
		void LoadScripts();
		// 製品用。ScriptCompiler が作ったパック（exe に埋め込んだもの）からスクリプトを読み込む。LoadScripts の代わりに呼ぶ
		void LoadScriptsFromPack(const void* data, std::size_t size);

		// 初期ワールド（地面・ライト・カメラ等）と PostProcessManager を作る
		void CreateDefaultScene();
		// 既定の初期シーン（Main.scene.yaml）があれば読み込み、無ければ CreateDefaultScene() にフォールバックする
		void LoadInitialScene();

		void Update(Time::TickMode mode = Time::TickMode::Normal);
		void UpdatePaused(std::optional<std::uint64_t> editorCameraObjectID);

		void BeginFrame();
		// 1つのカメラで1つのターゲットに、シャドウ込みで描く。camera が nullptr ならターゲットを消去するだけ
		void RenderView(General::Camera* camera, Render::RenderTargetType target);
		void EndFrame();

		// アクティブなカメラのうち、excludeObjectID のオブジェクト以外で最初に見つかったもの
		General::Camera* FindGameCamera(const std::optional<std::uint64_t>& excludeObjectID = std::nullopt);
		std::vector<General::Light*> FindLights();

		Render::RenderManager& GetRenderManager() { return *m_RenderManager; }
		Manager::ObjectManager& GetObjectManager() { return *m_ObjectManager; }
		Script::ScriptSystem& GetScriptSystem() { return *m_ScriptSystem; }
		Scene::SceneManager& GetSceneManager() { return *m_SceneManager; }
	};
}
