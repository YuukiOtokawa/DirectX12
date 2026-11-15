#include "FrameTime.h"

#include <Windows.h>

namespace EngineCore::Time {

	namespace {
		LARGE_INTEGER s_Frequency{};
		LARGE_INTEGER s_Start{};
		LARGE_INTEGER s_Last{};
		bool s_Initialized = false;

		float s_DeltaTime = 0.0f;
		double s_Time = 0.0;
		uint64_t s_FrameCount = 0;
	}

	void Tick() {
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

		s_DeltaTime = static_cast<float>(delta);
		if (s_DeltaTime > MaxDeltaTime) {
			s_DeltaTime = MaxDeltaTime;
		}
		if (s_DeltaTime < 0.0f) {
			s_DeltaTime = 0.0f;
		}
		s_Time = static_cast<double>(now.QuadPart - s_Start.QuadPart) / frequency;
		s_FrameCount++;
	}

	float GetDeltaTime() {
		return s_DeltaTime;
	}

	double GetTime() {
		return s_Time;
	}

	uint64_t GetFrameCount() {
		return s_FrameCount;
	}
}
