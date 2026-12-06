#pragma once

#include <optional>
#include <string>

#include "Engine/Public/EngineAPI.h"

namespace EngineCore::Manager {
	class ObjectManager;
}

namespace EngineCore::Scene {

	// シーンの読み込み・保存・安全な切替を管理する（Engine が1つ所有する）
	class ENGINE_API SceneManager {
		static SceneManager* s_Instance;

		Manager::ObjectManager* m_ObjectManager = nullptr;
		std::string m_CurrentScenePath;
		std::string m_CurrentSceneName;
		std::optional<std::string> m_PendingSceneLoad;
		bool m_IsDirty = false;

	public:
		static SceneManager* GetInstance() { return s_Instance; }

		explicit SceneManager(Manager::ObjectManager* objectManager);
		~SceneManager();

		SceneManager(const SceneManager&) = delete;
		SceneManager& operator=(const SceneManager&) = delete;

		// 現在のシーンを指定パスへ YAML 保存する。成功すると現在シーンパス・名前も更新される
		bool SaveScene(const std::string& filePath, std::string* outError = nullptr);
		// 現在開いているシーンパスへ上書き保存する。未設定なら false
		bool SaveCurrentScene(std::string* outError = nullptr);

		// 指定したシーン名（Assets/Scenes 基準、拡張子省略可）またはファイルパスを即座に読み込む
		// 失敗時はエラーログを出し、既存シーンを壊さずに false を返す
		bool LoadSceneImmediate(const std::string& sceneNameOrPath, std::string* outError = nullptr);

		// スクリプト等からの安全な切替予約。実際の切替は Engine::Update() 冒頭の ConsumePendingSceneLoad() で行う
		void RequestLoadScene(const std::string& sceneNameOrPath);
		bool HasPendingSceneLoad() const { return m_PendingSceneLoad.has_value(); }
		bool ConsumePendingSceneLoad();

		// 永続オブジェクト（EditorCamera 等）を残して新規シーンにする
		void NewScene(bool createDefaultObjects = false);

		// メモリ上でのシリアライズ / 復元（エディタの Play / Stop スナップショット用）
		std::string SerializeToString() const;
		bool DeserializeFromString(const std::string& yamlText, std::string* outError = nullptr);

		const std::string& GetCurrentScenePath() const { return m_CurrentScenePath; }
		const std::string& GetCurrentSceneName() const { return m_CurrentSceneName; }
		void SetCurrentScenePath(const std::string& filePath);

		bool IsDirty() const { return m_IsDirty; }
		void MarkDirty() { m_IsDirty = true; }
		void ClearDirty() { m_IsDirty = false; }
	};

}
