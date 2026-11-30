#pragma once

#include <cstdint>
#include <string>

#include "Engine/Public/EngineAPI.h"
#include "Engine/Source/Component/Component.h"

namespace EngineCore::Script {

	// Lua のクラス（Assets/Scripts/<クラス名>.lua）を GameObject に付けるためのコンポーネント
	// クラス名と、ScriptSystem が管理する Lua のインスタンスのハンドルだけを持つ（Lua の型はヘッダに出さない）
	// ComponentFactory にはクラス名で登録される（REGISTER_COMPONENT は使わない。"ScriptComponent" という名前では作らないため）
	class ENGINE_API ScriptComponent : public General::Component {
		std::string m_ScriptClassName;
		std::int64_t m_Handle = 0;	// 0 ならインスタンスがない（作るのに失敗した）
		bool m_LuaStarted = false;	// Lua の Start を呼んだか。スクリプト実行が OFF の間は保留する

	public:
		explicit ScriptComponent(const std::string& className);
		~ScriptComponent() override;

		// 見出しと Add Component に使う名前。Lua のクラス名を返す
		const char* GetTypeName() const override { return m_ScriptClassName.c_str(); }
		// Inspector は全クラス共通の Drawer（Editor/Inspector/ScriptComponentDrawer.cpp）で描く
		const char* GetInspectorTypeName() const override { return "ScriptComponent"; }
		const std::string& GetScriptClassName() const { return m_ScriptClassName; }
		std::int64_t GetInstanceHandle() const { return m_Handle; }

		// Lua のインスタンスを作り、Awake を呼ぶ
		void OnAttach() override;
		// C++ の Start の時点では何もしない。Lua の Start は、スクリプト実行が ON のときの最初の Update の直前に呼ぶ
		void Start() override {}
		void Update() override;
		// Lua の LateUpdate を呼ぶ。Lua の Start がまだなら（スクリプト実行が OFF の間など）呼ばない
		void LateUpdate() override;
		// Lua の OnDestroy を呼ぶ
		void OnBeforeDestroy() override;
	};
}
