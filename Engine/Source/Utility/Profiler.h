#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "Engine/Public/EngineAPI.h"

// CPU フレームプロファイラ。ヘッダから <Windows.h> に到達させない
// PROFILE_CPU_SCOPE はメインスレッド専用（他スレッドからの呼び出し禁止）
namespace EngineCore::Profiler {

	struct CpuScopeSample {
		const char* name = ""; // 静的文字列リテラルのみ許可（所有権を持たない）
		double startMs = 0.0;
		double durationMs = 0.0;
		uint16_t depth = 0;
		int16_t parentIndex = -1;
	};

	struct GpuScopeSample {
		const char* name = ""; // 静的文字列リテラルのみ許可（所有権を持たない）
		double startMs = 0.0;
		double durationMs = 0.0;
		uint16_t depth = 0;
		int16_t parentIndex = -1;
	};

	struct FrameProfileData {
		uint64_t frameIndex = 0;
		double totalFrameMs = 0.0;
		double cpuWorkMs = 0.0;
		double totalGpuMs = 0.0;
		std::vector<CpuScopeSample> cpuScopes;
		std::vector<GpuScopeSample> gpuScopes;
	};

	inline constexpr size_t kHistoryCapacity = 120;

	ENGINE_API void SetEnabled(bool enabled);
	ENGINE_API bool IsEnabled();

	ENGINE_API void SetFrozen(bool frozen);
	ENGINE_API bool IsFrozen();

	ENGINE_API void BeginFrame(uint64_t frameIndex);
	ENGINE_API void EndFrame();

	ENGINE_API void BeginCpuScope(const char* name);
	ENGINE_API void EndCpuScope();

	// 1〜2フレーム遅延で到着する GPU 計測結果を履歴の該当 frameIndex へ反映する（Freeze 中も反映）
	ENGINE_API void AttachGpuResult(uint64_t frameIndex, double totalGpuMs, const std::vector<GpuScopeSample>& scopes);

	ENGINE_API size_t GetHistoryCount();
	ENGINE_API const FrameProfileData* GetHistoryFrame(size_t indexFromOldest);
	ENGINE_API const FrameProfileData* FindHistoryFrameByIndex(uint64_t frameIndex);

	class ScopedCpuSample {
	public:
		explicit ScopedCpuSample(const char* name)
			: m_Active(IsEnabled())
		{
			if (m_Active) {
				BeginCpuScope(name);
			}
		}

		~ScopedCpuSample() {
			if (m_Active) {
				EndCpuScope();
			}
		}

		ScopedCpuSample(const ScopedCpuSample&) = delete;
		ScopedCpuSample& operator=(const ScopedCpuSample&) = delete;

	private:
		bool m_Active = false;
	};

}

#define PROFILE_CPU_CONCAT_IMPL(a, b) a##b
#define PROFILE_CPU_CONCAT(a, b) PROFILE_CPU_CONCAT_IMPL(a, b)
#define PROFILE_CPU_SCOPE(name) ::EngineCore::Profiler::ScopedCpuSample PROFILE_CPU_CONCAT(profileCpuScope_, __LINE__)(name)
