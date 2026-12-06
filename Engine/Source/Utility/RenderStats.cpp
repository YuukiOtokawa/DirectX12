#include "RenderStats.h"

namespace EngineCore::Render {

	void RenderStats::BeginFrame()
	{
		if (!m_Enabled) {
			return;
		}
		m_CurrentFrame = RenderStatsSnapshot{};
	}

	void RenderStats::EndFrame()
	{
		if (!m_Enabled) {
			return;
		}
		m_LastFrame = m_CurrentFrame;
	}

	void RenderStats::RecordDrawCall(
		uint32_t vertexOrIndexCount,
		D3D_PRIMITIVE_TOPOLOGY topology,
		RenderTargetType currentTarget,
		bool isShadowPass,
		bool isFullscreenPass)
	{
		if (!m_Enabled) {
			return;
		}

		++m_CurrentFrame.drawCallCount;
		m_CurrentFrame.vertexCount += vertexOrIndexCount;

		uint32_t triangles = 0;
		if (topology == D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST) {
			triangles = vertexOrIndexCount / 3;
		} else if (topology == D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP) {
			triangles = (vertexOrIndexCount >= 3) ? (vertexOrIndexCount - 2) : 0;
		}
		m_CurrentFrame.triangleCount += triangles;

		if (isFullscreenPass) {
			++m_CurrentFrame.postProcessDrawCalls;
		} else if (isShadowPass) {
			++m_CurrentFrame.shadowDrawCalls;
		} else if (currentTarget == RenderTargetType::GAME_VIEW) {
			++m_CurrentFrame.gameViewDrawCalls;
		} else if (currentTarget == RenderTargetType::SCENE_VIEW) {
			++m_CurrentFrame.sceneViewDrawCalls;
		}
	}

	void RenderStats::RecordPsoBind()
	{
		if (!m_Enabled) {
			return;
		}
		++m_CurrentFrame.psoBindCount;
	}

}
