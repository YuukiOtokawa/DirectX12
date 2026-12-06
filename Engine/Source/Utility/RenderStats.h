#pragma once

#include <d3dcommon.h>
#include <cstdint>
#include <string>
#include "Engine/Public/EngineAPI.h"
#include "Engine/Source/Render/RenderTargetType.h"

namespace EngineCore::Render {

	struct RenderStatsSnapshot {
		uint32_t drawCallCount = 0;
		uint32_t vertexCount = 0;
		uint32_t triangleCount = 0;
		uint32_t psoBindCount = 0;
		uint32_t shadowDrawCalls = 0;
		uint32_t gameViewDrawCalls = 0;
		uint32_t sceneViewDrawCalls = 0;
		uint32_t postProcessDrawCalls = 0;
	};

	struct GpuMemoryInfo {
		std::string adapterName;
		uint64_t vramUsageBytes = 0;
		uint64_t vramBudgetBytes = 0;
		uint64_t dedicatedVideoMemoryBytes = 0;
	};

	struct DescriptorStats {
		uint32_t srvUsed = 0;
		uint32_t srvCapacity = 0;
		uint32_t rtvUsed = 0;
		uint32_t rtvCapacity = 0;
		uint32_t materialBlockUsed = 0;
		uint32_t materialBlockCapacity = 0;
	};

	class ENGINE_API RenderStats
	{
	public:
		void SetEnabled(bool enabled) { m_Enabled = enabled; }
		bool IsEnabled() const { return m_Enabled; }

		void BeginFrame();
		void EndFrame();
		const RenderStatsSnapshot& GetLastFrameStats() const { return m_LastFrame; }

		void RecordDrawCall(
			uint32_t vertexOrIndexCount,
			D3D_PRIMITIVE_TOPOLOGY topology,
			RenderTargetType currentTarget,
			bool isShadowPass,
			bool isFullscreenPass = false);

		void RecordPsoBind();

	private:
		bool m_Enabled = false;
		RenderStatsSnapshot m_CurrentFrame{};
		RenderStatsSnapshot m_LastFrame{};
	};

}
