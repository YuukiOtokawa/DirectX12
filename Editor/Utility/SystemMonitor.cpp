#include "SystemMonitor.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <Psapi.h>

#include <algorithm>
#include <limits>

#include "Engine/Source/GameObject/GameObject.h"
#include "Engine/Source/Manager/ObjectManager.h"
#include "Engine/Source/Render/RenderManager.h"
#include "Engine/Source/Utility/FrameTime.h"

#pragma comment(lib, "Psapi.lib")

namespace {
	uint64_t FileTimeToUint64(const FILETIME& ft) {
		ULARGE_INTEGER uli;
		uli.LowPart = ft.dwLowDateTime;
		uli.HighPart = ft.dwHighDateTime;
		return uli.QuadPart;
	}
}

namespace Editor {

	SystemMonitor::SystemMonitor() {
		SYSTEM_INFO sysInfo{};
		GetSystemInfo(&sysInfo);
		m_ProcessorCount = (std::max)(static_cast<uint32_t>(1), static_cast<uint32_t>(sysInfo.dwNumberOfProcessors));
	}

	void SystemMonitor::Update() {
		UpdateFrameTimings();

		const auto now = std::chrono::steady_clock::now();
		if (!m_HasPolledOnce || std::chrono::duration<double>(now - m_LastPollTime).count() >= 0.5) {
			PollSystemAndEngineMetrics();
			m_LastPollTime = now;
			m_HasPolledOnce = true;
		}
	}

	void SystemMonitor::UpdateFrameTimings() {
		const float dt = EngineCore::Time::GetUnscaledDeltaTime();
		if (dt <= 0.0f) {
			return;
		}

		m_FrameTimesSec[m_FrameTimeHead] = dt;
		m_FrameTimeHead = (m_FrameTimeHead + 1) % kFrameHistoryCapacity;
		if (m_FrameTimeCount < kFrameHistoryCapacity) {
			++m_FrameTimeCount;
		}

		double sumSec = 0.0;
		float minSec = (std::numeric_limits<float>::max)();
		float maxSec = 0.0f;
		for (size_t i = 0; i < m_FrameTimeCount; ++i) {
			const float sample = m_FrameTimesSec[i];
			sumSec += static_cast<double>(sample);
			minSec = (std::min)(minSec, sample);
			maxSec = (std::max)(maxSec, sample);
		}

		const float avgSec = static_cast<float>(sumSec / static_cast<double>(m_FrameTimeCount));
		m_Metrics.frameTimeAvgMs = avgSec * 1000.0f;
		m_Metrics.frameTimeMinMs = minSec * 1000.0f;
		m_Metrics.frameTimeMaxMs = maxSec * 1000.0f;

		m_Metrics.fpsAvg = (avgSec > 0.0f) ? (1.0f / avgSec) : 0.0f;
		m_Metrics.fpsMin = (maxSec > 0.0f) ? (1.0f / maxSec) : 0.0f;
		m_Metrics.fpsMax = (minSec > 0.0f) ? (1.0f / minSec) : 0.0f;
	}

	void SystemMonitor::PollSystemAndEngineMetrics() {
		// Process CPU %
		FILETIME createTime{}, exitTime{}, procKernelTime{}, procUserTime{}, wallFileTime{};
		if (GetProcessTimes(GetCurrentProcess(), &createTime, &exitTime, &procKernelTime, &procUserTime)) {
			GetSystemTimeAsFileTime(&wallFileTime);
			const uint64_t kernel = FileTimeToUint64(procKernelTime);
			const uint64_t user = FileTimeToUint64(procUserTime);
			const uint64_t wall = FileTimeToUint64(wallFileTime);

			if (!m_HasProcessCpuSample) {
				m_Metrics.processCpuPercent = 0.0;
				m_HasProcessCpuSample = true;
			} else {
				const uint64_t dProc = (kernel - m_PrevProcessKernel) + (user - m_PrevProcessUser);
				const uint64_t dWall = wall - m_PrevProcessWall;
				if (dWall > 0 && m_ProcessorCount > 0) {
					const double pct = (static_cast<double>(dProc) / (static_cast<double>(dWall) * static_cast<double>(m_ProcessorCount))) * 100.0;
					m_Metrics.processCpuPercent = std::clamp(pct, 0.0, 100.0);
				}
			}
			m_PrevProcessKernel = kernel;
			m_PrevProcessUser = user;
			m_PrevProcessWall = wall;
		}

		// System CPU %
		FILETIME sysIdleTime{}, sysKernelTime{}, sysUserTime{};
		if (GetSystemTimes(&sysIdleTime, &sysKernelTime, &sysUserTime)) {
			const uint64_t idle = FileTimeToUint64(sysIdleTime);
			const uint64_t kernel = FileTimeToUint64(sysKernelTime);
			const uint64_t user = FileTimeToUint64(sysUserTime);

			if (!m_HasSystemCpuSample) {
				m_Metrics.systemCpuPercent = 0.0;
				m_HasSystemCpuSample = true;
			} else {
				const uint64_t dIdle = idle - m_PrevSystemIdle;
				const uint64_t dKernel = kernel - m_PrevSystemKernel;
				const uint64_t dUser = user - m_PrevSystemUser;
				const uint64_t dTotal = dKernel + dUser;
				if (dTotal > 0 && dTotal >= dIdle) {
					const double pct = (static_cast<double>(dTotal - dIdle) / static_cast<double>(dTotal)) * 100.0;
					m_Metrics.systemCpuPercent = std::clamp(pct, 0.0, 100.0);
				}
			}
			m_PrevSystemIdle = idle;
			m_PrevSystemKernel = kernel;
			m_PrevSystemUser = user;
		}

		// Process RAM
		PROCESS_MEMORY_COUNTERS_EX pmc{};
		pmc.cb = sizeof(pmc);
		if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
			m_Metrics.processWorkingSetBytes = static_cast<uint64_t>(pmc.WorkingSetSize);
			m_Metrics.processPrivateBytes = static_cast<uint64_t>(pmc.PrivateUsage);
		}

		// System RAM
		MEMORYSTATUSEX memStatus{};
		memStatus.dwLength = sizeof(memStatus);
		if (GlobalMemoryStatusEx(&memStatus)) {
			m_Metrics.systemTotalRamBytes = static_cast<uint64_t>(memStatus.ullTotalPhys);
			m_Metrics.systemAvailRamBytes = static_cast<uint64_t>(memStatus.ullAvailPhys);
		}

		// Engine Object & Component counts
		uint32_t activeObjects = 0;
		uint32_t inactiveObjects = 0;
		uint32_t totalComponents = 0;
		if (auto* objMgr = EngineCore::Manager::ObjectManager::GetInstance()) {
			for (const auto& entry : objMgr->GetObjects()) {
				if (!entry.object) {
					continue;
				}
				if (entry.object->IsActive()) {
					++activeObjects;
				} else {
					++inactiveObjects;
				}
				totalComponents += static_cast<uint32_t>(entry.object->GetComponents().size());
			}
		}
		m_Metrics.activeGameObjects = activeObjects;
		m_Metrics.inactiveGameObjects = inactiveObjects;
		m_Metrics.totalComponents = totalComponents;

		// GPU / Descriptor / Render Stats
		if (auto* rm = EngineCore::Render::RenderManager::GetInstance()) {
			m_Metrics.gpuMemory = rm->GetGpuMemoryInfo();
			m_Metrics.descriptors = rm->GetDescriptorStats();
			m_Metrics.renderStats = rm->GetLastFrameStats();
		}
	}

}
