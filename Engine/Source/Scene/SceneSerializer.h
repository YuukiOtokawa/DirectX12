#pragma once

#include <string>

#include "Engine/Public/EngineAPI.h"

namespace EngineCore::Manager {
	class ObjectManager;
}

namespace EngineCore::Scene {

	// ObjectManager 上のシーンオブジェクト（永続オブジェクトを除く）を YAML 文字列へ変換・復元する
	// yaml-cpp の型は .cpp に閉じ込め、公開ヘッダには出さない
	class ENGINE_API SceneSerializer {
	public:
		// 現在のシーンを YAML 文字列にシリアライズする
		static std::string SerializeToYaml(const Manager::ObjectManager& objectManager, const std::string& sceneName);

		// YAML 文字列がシーン形式として最低限妥当か事前検証する（既存シーン破棄前のチェック用）
		static bool ValidateYaml(const std::string& yamlText, std::string* outError = nullptr);

		// YAML 文字列からオブジェクトとコンポーネントを生成して objectManager へ追加する
		// 既存オブジェクトの破棄は呼び出し側（SceneManager）が事前に行う
		static bool DeserializeFromYaml(
			const std::string& yamlText,
			Manager::ObjectManager& objectManager,
			std::string* outSceneName = nullptr,
			std::string* outError = nullptr);
	};

}
