#pragma once

// Lua と sol2 を include するときは、必ずこのヘッダを通す（設定マクロを1か所にまとめるため）
// include してよいのは Engine/Source/Script/ の .cpp だけ。ヘッダや Engine/Public/ からは include しない
// （sol2 はコンパイルが重く、Lua の型をエンジンの公開 API に出さないため。仕様書「スクリプト機能」）
//
// <Windows.h> より先に include すること。Windows.h の min / max マクロが sol2 のテンプレートを壊すことがある

// 型の確認などの安全機能をすべて有効にする（スクリプトの間違いで落とさないため。少し遅くなる）
#define SOL_ALL_SAFETIES_ON 1
// sol2 自身に stderr へエラーを出させない。エラーは ScriptSystem がログに書く
#define SOL_PRINT_ERRORS 0
// Lua は C としてビルドしている（ThirdParty/lua/Lua.vcxproj）
#define SOL_USING_CXX_LUA 0

#include <sol/sol.hpp>
