#pragma once

// ファイル名を Time.h にしないのは、大文字小文字を区別しない Windows で CRT の <time.h> と紛れないようにするため

#include <cstdint>

#include "Engine/Public/EngineAPI.h"

// フレームの時間。Engine::Update の先頭で1回進める
// ヘッダから <Windows.h> に到達させない（スクリプトのバインディングからも使うため）
namespace EngineCore::Time {

	// 1フレームの経過時間の上限（秒）。ブレークポイントで止めた後などに、移動量が飛ばないようにする
	inline constexpr float MaxDeltaTime = 0.25f;

	// フレームを1つ進める。Engine が呼ぶ
	ENGINE_API void Tick();

	// 前フレームからの経過秒数（MaxDeltaTime で頭打ち）。最初のフレームは 0
	ENGINE_API float GetDeltaTime();
	// 最初の Tick からの経過秒数（頭打ちしない実時間）
	ENGINE_API double GetTime();
	// Tick した回数
	ENGINE_API uint64_t GetFrameCount();
}
