#pragma once

// ファイル名を Time.h にしないのは、大文字小文字を区別しない Windows で CRT の <time.h> と紛れないようにするため

#include <cstdint>

#include "Engine/Public/EngineAPI.h"

// フレームの時間。Engine::Update の先頭で1回進める
// ヘッダから <Windows.h> に到達させない（スクリプトのバインディングからも使うため）
namespace EngineCore::Time {

	// 1フレームの経過時間の上限（秒）。ブレークポイントで止めた後などに、移動量が飛ばないようにする
	inline constexpr float MaxDeltaTime = 0.25f;

	enum class TickMode {
		Normal,
		PausedNoAdvance,
		Step
	};

	// フレームを1つ進める。Engine が呼ぶ
	ENGINE_API void Tick(TickMode mode = TickMode::Normal);

	// 前フレームからの経過秒数（MaxDeltaTime で頭打ち・TimeScale 適用済み）。最初のフレームは 0
	ENGINE_API float GetDeltaTime();
	// 前フレームからの経過秒数（MaxDeltaTime で頭打ち・TimeScale 未適用）
	ENGINE_API float GetUnscaledDeltaTime();
	// スケール済み累積時間（毎フレーム DeltaTime を加算。Pause 中や TimeScale==0 では進まない）
	ENGINE_API double GetTime();
	// 最初の Tick からの実経過秒数（頭打ち・スケールなし）
	ENGINE_API double GetUnscaledTime();
	// Tick した回数
	ENGINE_API uint64_t GetFrameCount();

	// タイムスケールを設定する（[0.0f, 10.0f] にクランプ、既定 1.0f）
	ENGINE_API void SetTimeScale(float scale);
	ENGINE_API float GetTimeScale();
}
