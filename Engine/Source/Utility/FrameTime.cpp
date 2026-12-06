#include "FrameTime.h"

#include <Windows.h>

#include <atomic>

namespace EngineCore::Time {

	namespace {
		LARGE_INTEGER s_Frequency{};
		LARGE_INTEGER s_Start{};
		LARGE_INTEGER s_Last{};
		bool s_Initialized = false;

		float s_DeltaTime = 0.0f;
		float s_UnscaledDeltaTime = 0.0f;
		double s_ScaledTime = 0.0;
		double s_UnscaledTime = 0.0;
		float s_TimeScale = 1.0f;
		std::atomic<uint64_t> s_FrameCount{ 0 };
	}

	void Tick(TickMode mode) {
		LARGE_INTEGER now;
		QueryPerformanceCounter(&now);

		if (!s_Initialized) {
			QueryPerformanceFrequency(&s_Frequency);
			s_Start = now;
			s_Last = now;
			s_Initialized = true;
		}

		const double frequency = static_cast<double>(s_Frequency.QuadPart);
		const double delta = static_cast<double>(now.QuadPart - s_Last.QuadPart) / frequency;
		s_Last = now;

		s_UnscaledDeltaTime = static_cast<float>(delta);
		if (s_UnscaledDeltaTime > MaxDeltaTime) {
			s_UnscaledDeltaTime = MaxDeltaTime;
		}
		if (s_UnscaledDeltaTime < 0.0f) {
			s_UnscaledDeltaTime = 0.0f;
		}
		s_UnscaledTime = static_cast<double>(now.QuadPart - s_Start.QuadPart) / frequency;
		s_FrameCount.fetch_add(1, std::memory_order_relaxed);

		switch (mode) {
		case TickMode::Normal:
			s_DeltaTime = s_UnscaledDeltaTime * s_TimeScale;
			s_ScaledTime += static_cast<double>(s_DeltaTime);
			break;
		case TickMode::PausedNoAdvance:
			s_DeltaTime = 0.0f;
			break;
		case TickMode::Step:
			s_DeltaTime = (s_TimeScale > 0.0f) ? (s_UnscaledDeltaTime * s_TimeScale) : s_UnscaledDeltaTime;
			s_ScaledTime += static_cast<double>(s_DeltaTime);
			break;
		}
	}

	float GetDeltaTime() {
		return s_DeltaTime;
	}

	float GetUnscaledDeltaTime() {
		return s_UnscaledDeltaTime;
	}

	double GetTime() {
		return s_ScaledTime;
	}

	double GetUnscaledTime() {
		return s_UnscaledTime;
	}

	uint64_t GetFrameCount() {
		return s_FrameCount.load(std::memory_order_relaxed);
	}

	void SetTimeScale(float scale) {
		if (!(scale >= 0.0f)) {
			s_TimeScale = 0.0f;
		}
		else if (scale > 10.0f) {
			s_TimeScale = 10.0f;
		}
		else {
			s_TimeScale = scale;
		}
	}

	float GetTimeScale() {
		return s_TimeScale;
	}
}
