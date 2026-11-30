#include "GameApp.h"

#include "Engine/Source/Input/Input.h"
#include "Engine/Source/Render/RenderManager.h"
#include "Engine/Source/Script/ScriptSystem.h"
#include "Engine/Source/Utility/Log.h"

namespace Player {

	GameApp::GameApp(HWND hWnd) {
		// 製品は実行フォルダ直下の Resource フォルダを読む
		m_Engine.Initialize(hWnd, EngineCore::ResourcePath::Layout::Distribution);
		// 製品ウィンドウはテキスト入力欄を持たないため、起動時から IME を無効化する
		EngineCore::Input::SetImeEnabled(hWnd, false);
		// 製品では、スクリプトは常に動かす（エディタは「スクリプト実行」のトグルで切り替える）
		m_Engine.GetScriptSystem().SetRunning(true);
	}

	void GameApp::Initialize() {
		// 製品では無限ループの見張りをしない（仕様書「スクリプト機能」#4）
		// スクリプトは .lua を読まず、ビルド時に exe へ埋め込んだバイトコードのパックから読む（同 Phase 5、#11）
		LoadEmbeddedScripts();
		m_Engine.CreateDefaultScene();
	}

	void GameApp::LoadEmbeddedScripts() {
		// Resource/Player.rc の ASTEROID_SCRIPTS（Player.vcxproj の AsteroidCompileScripts が作った Scripts.pak）
		// リソースは exe と同じ寿命なので、解放しなくてよい
		HRSRC resource = FindResourceW(nullptr, L"ASTEROID_SCRIPTS", MAKEINTRESOURCEW(10) /* RT_RCDATA */);
		HGLOBAL loaded = resource ? LoadResource(nullptr, resource) : nullptr;
		const void* data = loaded ? LockResource(loaded) : nullptr;
		const DWORD size = resource ? SizeofResource(nullptr, resource) : 0;
		if (!data || size == 0) {
			EngineCore::Log::Write(EngineCore::Log::Level::Error, "[Lua] The embedded script pack was not found; no scripts are loaded");
			return;
		}
		m_Engine.LoadScriptsFromPack(data, size);
	}

	void GameApp::Update() {
		m_Engine.Update();
	}

	void GameApp::Draw() {
		using EngineCore::Render::RenderTargetType;

		m_Engine.BeginFrame();

		// ゲームカメラの絵を GameView に描く（ライティングとポストプロセスはこの経路でしか行われない）
		m_Engine.RenderView(m_Engine.FindGameCamera(), RenderTargetType::GAME_VIEW);

		// GameView をバックバッファ全面に表示する
		auto& renderManager = m_Engine.GetRenderManager();
		renderManager.SetCurrentTarget(RenderTargetType::BACK_BUFFER);
		renderManager.DrawGeometryBegin();
		renderManager.DrawTargetToBackBuffer(RenderTargetType::GAME_VIEW);
		renderManager.DrawEnd();

		m_Engine.EndFrame();
	}

	void GameApp::Resize(unsigned int width, unsigned int height) {
		auto& renderManager = m_Engine.GetRenderManager();
		renderManager.Resize(width, height);
		// GameView をウィンドウと同じ大きさにして、拡縮せずに表示する
		renderManager.ResizeTarget(EngineCore::Render::RenderTargetType::GAME_VIEW, width, height);
	}

}
