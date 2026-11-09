#pragma once

#include <memory>

#include "Engine/Public/EngineAPI.h"

// Lua スクリプトの実行環境。Lua VM（lua_State）を1つ所有する（仕様書「スクリプト機能」）
// ヘッダには Lua / sol2 の型を出さない（実装は ScriptSystem.cpp の Impl に閉じ込める）
namespace EngineCore::Script {

	class ENGINE_API ScriptSystem {
		struct Impl;
		std::unique_ptr<Impl> m_Impl;

	public:
		// 1回のスクリプト実行（ファイルの読み込みやコールバック）に許す時間（秒）。見張りが有効なときだけ使う
		static constexpr double WatchdogLimitSeconds = 1.0;

		// Lua VM を作り、標準ライブラリと Log / print を登録する
		ScriptSystem();
		// Lua VM を閉じる
		~ScriptSystem();

		ScriptSystem(const ScriptSystem&) = delete;
		ScriptSystem& operator=(const ScriptSystem&) = delete;

		// 無限ループ・長すぎる処理の見張り（エディタだけ有効にする）。LoadScripts より前に設定する
		void SetWatchdogEnabled(bool enabled);
		bool IsWatchdogEnabled() const;

		// ResourcePath::Script のフォルダ以下の .lua をすべて実行する。エラーはログに出し、残りのファイルは続けて実行する
		void LoadScripts();
	};
}
