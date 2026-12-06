#include "Profiler.h"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>

namespace EngineCore::Profiler {

	namespace {
		std::atomic<bool> s_Enabled{ false };
		std::atomic<bool> s_Frozen{ false };

		LARGE_INTEGER s_Frequency{};
		bool s_FreqInitialized = false;

		bool s_FrameActive = false;
		uint64_t s_CurrentFrameIndex = 0;
		LARGE_INTEGER s_FrameStartTick{};
		std::vector<CpuScopeSample> s_CurrentScopes;

		struct OpenScope {
			size_t sampleIndex = 0;
			LARGE_INTEGER startTick{};
		};
		std::vector<OpenScope> s_ScopeStack;

		std::array<FrameProfileData, kHistoryCapacity> s_History{};
		size_t s_HistoryHead = 0;
		size_t s_HistoryCount = 0;

		double TicksToMs(LONGLONG ticks) {
			if (!s_FreqInitialized || s_Frequency.QuadPart <= 0) {
				return 0.0;
			}
			return static_cast<double>(ticks) * 1000.0 / static_cast<double>(s_Frequency.QuadPart);
		}
	}

	void SetEnabled(bool enabled) {
		s_Enabled.store(enabled, std::memory_order_relaxed);
	}

	bool IsEnabled() {
		return s_Enabled.load(std::memory_order_relaxed);
	}

	void SetFrozen(bool frozen) {
		s_Frozen.store(frozen, std::memory_order_relaxed);
	}

	bool IsFrozen() {
		return s_Frozen.load(std::memory_order_relaxed);
	}

	void BeginFrame(uint64_t frameIndex) {
		if (!IsEnabled()) {
			s_FrameActive = false;
			return;
		}

		if (!s_FreqInitialized) {
			QueryPerformanceFrequency(&s_Frequency);
			s_FreqInitialized = true;
		}

		s_FrameActive = true;
		s_CurrentFrameIndex = frameIndex;
		s_CurrentScopes.clear();
		s_ScopeStack.clear();
		QueryPerformanceCounter(&s_FrameStartTick);
	}

	void EndFrame() {
		if (!s_FrameActive) {
			return;
		}
		s_FrameActive = false;

		if (!IsEnabled()) {
			s_CurrentScopes.clear();
			s_ScopeStack.clear();
			return;
		}

		LARGE_INTEGER now{};
		QueryPerformanceCounter(&now);

		// 万一閉じられていないスコープが残っていれば末尾で閉じる
		while (!s_ScopeStack.empty()) {
			const OpenScope top = s_ScopeStack.back();
			s_ScopeStack.pop_back();
			const double durationMs = TicksToMs(now.QuadPart - top.startTick.QuadPart);
			s_CurrentScopes[top.sampleIndex].durationMs = (std::max)(0.0, durationMs);
		}

		const double totalFrameMs = (std::max)(0.0, TicksToMs(now.QuadPart - s_FrameStartTick.QuadPart));

		double waitMs = 0.0;
		for (const auto& scope : s_CurrentScopes) {
			if (scope.name && (std::strcmp(scope.name, "Present") == 0 || std::strcmp(scope.name, "WaitFence") == 0)) {
				waitMs += scope.durationMs;
			}
		}
		const double cpuWorkMs = (std::max)(0.0, totalFrameMs - waitMs);

		if (!IsFrozen()) {
			FrameProfileData data;
			data.frameIndex = s_CurrentFrameIndex;
			data.totalFrameMs = totalFrameMs;
			data.cpuWorkMs = cpuWorkMs;
			data.totalGpuMs = 0.0;
			data.cpuScopes = std::move(s_CurrentScopes);

			s_History[s_HistoryHead] = std::move(data);
			s_HistoryHead = (s_HistoryHead + 1) % kHistoryCapacity;
			if (s_HistoryCount < kHistoryCapacity) {
				s_HistoryCount++;
			}
		}
		else {
			s_CurrentScopes.clear();
		}
	}

	void BeginCpuScope(const char* name) {
		if (!s_FrameActive || !IsEnabled()) {
			return;
		}

		LARGE_INTEGER now{};
		QueryPerformanceCounter(&now);

		const uint16_t depth = static_cast<uint16_t>(s_ScopeStack.size());
		const int16_t parentIndex = s_ScopeStack.empty()
			? static_cast<int16_t>(-1)
			: static_cast<int16_t>(s_ScopeStack.back().sampleIndex);
		const double startMs = (std::max)(0.0, TicksToMs(now.QuadPart - s_FrameStartTick.QuadPart));

		const size_t sampleIndex = s_CurrentScopes.size();
		s_CurrentScopes.push_back(CpuScopeSample{ name ? name : "", startMs, 0.0, depth, parentIndex });
		s_ScopeStack.push_back(OpenScope{ sampleIndex, now });
	}

	void EndCpuScope() {
		if (!s_FrameActive || s_ScopeStack.empty()) {
			return;
		}

		LARGE_INTEGER now{};
		QueryPerformanceCounter(&now);

		const OpenScope top = s_ScopeStack.back();
		s_ScopeStack.pop_back();

		const double durationMs = TicksToMs(now.QuadPart - top.startTick.QuadPart);
		s_CurrentScopes[top.sampleIndex].durationMs = (std::max)(0.0, durationMs);
	}

	void AttachGpuResult(uint64_t frameIndex, double totalGpuMs, const std::vector<GpuScopeSample>& scopes) {
		for (size_t i = 0; i < s_HistoryCount; ++i) {
			const size_t oldestIndex = (s_HistoryCount < kHistoryCapacity) ? 0 : s_HistoryHead;
			const size_t actualIndex = (oldestIndex + i) % kHistoryCapacity;
			if (s_History[actualIndex].frameIndex == frameIndex) {
				s_History[actualIndex].totalGpuMs = totalGpuMs;
				s_History[actualIndex].gpuScopes = scopes;
				return;
			}
		}
	}

	size_t GetHistoryCount() {
		return s_HistoryCount;
	}

	const FrameProfileData* GetHistoryFrame(size_t indexFromOldest) {
		if (indexFromOldest >= s_HistoryCount) {
			return nullptr;
		}
		const size_t oldestIndex = (s_HistoryCount < kHistoryCapacity) ? 0 : s_HistoryHead;
		const size_t actualIndex = (oldestIndex + indexFromOldest) % kHistoryCapacity;
		return &s_History[actualIndex];
	}

	const FrameProfileData* FindHistoryFrameByIndex(uint64_t frameIndex) {
		for (size_t i = 0; i < s_HistoryCount; ++i) {
			const size_t oldestIndex = (s_HistoryCount < kHistoryCapacity) ? 0 : s_HistoryHead;
			const size_t actualIndex = (oldestIndex + i) % kHistoryCapacity;
			if (s_History[actualIndex].frameIndex == frameIndex) {
				return &s_History[actualIndex];
			}
		}
		return nullptr;
	}

}
