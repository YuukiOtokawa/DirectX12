#pragma once

// ScriptSystem の内部用。Engine/Source/Script/ の .cpp だけが include する（sol2 を引き込むため）
#include "Engine/Source/Script/LuaInclude.h"

#include <cstdint>

namespace EngineCore::Script {

	// Lua に渡す GameObject。ポインタではなく ID（index + generation）を持ち、使うたびに生存を確かめる
	struct GameObjectRef {
		std::uint64_t id = 0;
	};

	// Lua に渡す Transform。持ち主の GameObject の ID を持ち、使うたびに GetComponent で引き直す
	struct TransformRef {
		std::uint64_t objectId = 0;
	};

	// レジストリ（LUA_REGISTRYINDEX）に置く、Lua 側のインスタンス表（Asteroid.instances）のキー
	inline constexpr const char* InstanceTableRegistryKey = "Asteroid.instances";
	// レジストリに置く、Lua 側のクラス表（Asteroid.classes）のキー
	inline constexpr const char* ClassTableRegistryKey = "Asteroid.classes";

	// GameObject / Transform / Vector3 を Lua のグローバルに登録し、prelude に渡す native 関数の表を作る
	sol::table RegisterBindings(sol::state& lua);
}
