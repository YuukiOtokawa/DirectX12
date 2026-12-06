#pragma once

#include <array>
#include <chrono>
#include <cstdint>

#include "Engine/Source/Utility/RenderStats.h"

namespace Editor {

	struct SystemMetrics {
		float fpsAvg = 0.0f;
		float fpsMin = 0.0f;
		float fpsMax = 0.0f;
		float frameTimeAvgMs = 0.0f;
		float frameTimeMinMs = 0.0f;
		float frameTimeMaxMs = 0.0f;

		double processCpuPercent = 0.0;
		double systemCpuPercent = 0.0;

		uint64_t processWorkingSetBytes = 0;
		uint64_t processPrivateBytes = 0;
		uint64_t systemTotalRamBytes = 0;
		uint64_t systemAvailRamBytes = 0;

		uint32_t activeGameObjects = 0;
		uint32_t inactiveGameObjects = 0;
		uint32_t totalComponents = 0;

		EngineCore::Render::GpuMemoryInfo gpuMemory;
		EngineCore::Render::DescriptorStats descriptors;
		EngineCore::Render::RenderStatsSnapshot renderStats;
	};

	class SystemMonitor {
	public:
		static constexpr size_t kFrameHistoryCapacity = 120;

		SystemMonitor();

		void Update();
		const SystemMetrics& GetMetrics() const { return m_Metrics; }

	private:
		void UpdateFrameTimings();
		void PollSystemAndEngineMetrics();

		SystemMetrics m_Metrics;

		std::array<float, kFrameHistoryCapacity> m_FrameTimesSec{};
		size_t m_FrameTimeHead = 0;
		size_t m_FrameTimeCount = 0;

		std::chrono::steady_clock::time_point m_LastPollTime{};
		bool m_HasPolledOnce = false;

		uint32_t m_ProcessorCount = 1;
		uint64_t m_PrevProcessKernel = 0;
		uint64_t m_PrevProcessUser = 0;
		uint64_t m_PrevProcessWall = 0;
		bool m_HasProcessCpuSample = false;

		uint64_t m_PrevSystemIdle = 0;
		uint64_t m_PrevSystemKernel = 0;
		uint64_t m_PrevSystemUser = 0;
		bool m_HasSystemCpuSample = false;
	};

}
