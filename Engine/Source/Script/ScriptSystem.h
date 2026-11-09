#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "Engine/Public/EngineAPI.h"

namespace EngineCore::General {
	class GameObject;
}

// Lua スクリプトの実行環境。Lua VM（lua_State）を1つ所有する（仕様書「スクリプト機能」）
// ヘッダには Lua / sol2 の型を出さない（実装は ScriptSystem.cpp の Impl に閉じ込める）
namespace EngineCore::Script {

	class ENGINE_API ScriptSystem {
		struct Impl;
		std::unique_ptr<Impl> m_Impl;

	public:
		// Lua のインスタンスのハンドル。0 は「無し」
		using InstanceHandle = std::int64_t;

		// 1回のスクリプト実行（ファイルの読み込みやコールバック）に許す時間（秒）。見張りが有効なときだけ使う
		static constexpr double WatchdogLimitSeconds = 1.0;

		// 生きている ScriptSystem（Engine が持つ1つ）。終了後は nullptr
		static ScriptSystem* GetInstance();

		// Lua VM を作り、標準ライブラリ・バインディング・クラスの仕組みを登録する
		ScriptSystem();
		// 全インスタンスを捨てて Lua VM を閉じる（OnDestroy は呼ばない）
		~ScriptSystem();

		ScriptSystem(const ScriptSystem&) = delete;
		ScriptSystem& operator=(const ScriptSystem&) = delete;

		// 無限ループ・長すぎる処理の見張り（エディタだけ有効にする）。LoadScripts より前に設定する
		void SetWatchdogEnabled(bool enabled);
		bool IsWatchdogEnabled() const;

		// スクリプト（Lua の Start / Update）を動かすか。エディタは既定で OFF、製品は ON にする
		// OFF でも Awake / OnDestroy は呼ぶ
		void SetRunning(bool running);
		bool IsRunning() const;

		// ResourcePath::Script のフォルダ以下の .lua を読み込み、クラスとして ComponentFactory に登録する
		// エラーはログに出し、残りのファイルは続けて読む
		void LoadScripts();

		bool HasClass(const std::string& className) const;
		// 読み込めたクラス名（名前順）
		std::vector<std::string> GetClassNames() const;

		// インスタンスを作って Awake を呼ぶ。失敗したら 0
		InstanceHandle CreateInstance(const std::string& className, General::GameObject* owner);
		// インスタンスを捨てる（コールバックは呼ばない）
		void DestroyInstance(InstanceHandle handle);

		// Lua のメソッドを呼ぶ。定義されていなければ何もしない。停止中のインスタンスには呼ばない
		// 実行時エラーになったら、そのインスタンスを停止してログに出す
		void CallStart(InstanceHandle handle);
		void CallUpdate(InstanceHandle handle, float deltaTime);
		void CallOnDestroy(InstanceHandle handle);

		// 実行時エラーで停止しているか、そのエラー文、停止の解除（Inspector の「再開」用）
		bool IsFaulted(InstanceHandle handle) const;
		std::string GetFaultMessage(InstanceHandle handle) const;
		void Resume(InstanceHandle handle);
	};
}
