#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "Engine/Public/EngineAPI.h"
#include "Engine/Source/Utility/VectorClass.h"

namespace EngineCore::General {
	class GameObject;
}

// Lua スクリプトの実行環境。Lua VM（lua_State）を1つ所有する（仕様書「スクリプト機能」）
// ヘッダには Lua / sol2 の型を出さない（実装は ScriptSystem.cpp の Impl に閉じ込める）
namespace EngineCore::Script {

	// Class:Property(name, Type.xxx, options) で宣言されたプロパティの型
	enum class PropertyType {
		Number,
		Integer,
		Boolean,
		String,
		Vector3,
		GameObject,
	};

	// Class:Property の宣言の内容（Inspector の表示用）
	struct PropertyInfo {
		std::string name;
		PropertyType type = PropertyType::Number;
		std::optional<double> min;
		std::optional<double> max;
		std::string tooltip;
	};

	// GameObject 型のプロパティの値。id が 0 なら未設定（Lua の nil）
	struct GameObjectValue {
		std::uint64_t id = 0;
	};

	// プロパティの値。PropertyType と同じ順（Number=double, Integer=int64, Boolean=bool, String, Vector3, GameObject）
	using PropertyValue = std::variant<double, std::int64_t, bool, std::string, Vector3, GameObjectValue>;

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

		// ScriptCompiler が作ったパック（Lua のバイトコードをまとめたもの）からクラスを読み込む。製品（Player）が exe に埋め込んだものを渡す
		// バイトコードを受け付けるのはここだけ（ファイルからはテキストだけを読む）。data は呼び出しの間だけ有効であればよい
		// パックから読んだクラスはホットリロードの対象にならない
		void LoadScriptsFromPack(const void* data, std::size_t size);

		// プロジェクト切替時用: 登録済み全 Lua クラスを ComponentFactory から解除し、監視状態・インスタンスをクリアして Lua VM を再初期化する
		// （watchdogEnabled / hotReloadEnabled / running の設定フラグは保持する。呼び出し前に全スクリプトインスタンスが破棄済みであること）
		void Reset();

		// ホットリロード（エディタだけ有効にする）。有効なら Update が HotReloadIntervalSeconds ごとにフォルダを調べ、
		// 変わったファイルを読み直す・増えたファイルを登録する・消えたファイルのクラスを Missing Script にする
		static constexpr double HotReloadIntervalSeconds = 0.5;
		void SetHotReloadEnabled(bool enabled);
		bool IsHotReloadEnabled() const;
		// 毎フレーム、オブジェクトの Update より前に呼ぶ（Engine::Update）。読み直しはここでだけ行う
		void Update();

		bool HasClass(const std::string& className) const;
		// 読み込めたクラス名（名前順）
		std::vector<std::string> GetClassNames() const;

		// インスタンスを作って Awake を呼ぶ。失敗したら 0
		InstanceHandle CreateInstance(const std::string& className, General::GameObject* owner);
		// シーン読み込み中など、プロパティ復元後にまとめて Awake を呼びたいときに true にする
		void SetDeferAwake(bool defer);
		bool IsDeferAwake() const;
		void CallAwake(InstanceHandle handle);
		// インスタンスを捨てる（コールバックは呼ばない）
		void DestroyInstance(InstanceHandle handle);

		// Lua のメソッドを呼ぶ。定義されていなければ何もしない。停止中のインスタンスには呼ばない
		// 実行時エラーになったら、そのインスタンスを停止してログに出す
		void CallStart(InstanceHandle handle);
		void CallUpdate(InstanceHandle handle, float deltaTime);
		void CallLateUpdate(InstanceHandle handle, float deltaTime);
		void CallOnDestroy(InstanceHandle handle);

		// 実行時エラーで停止しているか、そのエラー文、停止の解除（Inspector の「再開」用）
		bool IsFaulted(InstanceHandle handle) const;
		std::string GetFaultMessage(InstanceHandle handle) const;
		void Resume(InstanceHandle handle);
		// クラスのファイルが消えて Missing Script になっているか。フィールドは残っていて、同じ名前のファイルが戻ると再接続する
		bool IsMissing(InstanceHandle handle) const;

		// クラスのプロパティの宣言（宣言順）。クラスが無ければ空
		std::vector<PropertyInfo> GetProperties(const std::string& className) const;
		// インスタンスのプロパティの今の値。宣言と違う型の値が入っていたら（スクリプトが代入したなど） false
		bool GetProperty(InstanceHandle handle, const PropertyInfo& property, PropertyValue& out) const;
		// プロパティに値を入れる（Inspector での編集）。value の型は property.type に合わせること
		void SetProperty(InstanceHandle handle, const PropertyInfo& property, const PropertyValue& value);
		// プロパティを宣言の既定値に戻す
		void ResetProperty(InstanceHandle handle, const PropertyInfo& property);
	};
}
