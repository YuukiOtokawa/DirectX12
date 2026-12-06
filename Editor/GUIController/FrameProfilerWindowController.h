#pragma once
#include "DefaultWindowController.h"

#include <cstdint>
#include <optional>

namespace EngineCore::Profiler {
	struct FrameProfileData;
}

namespace GUIController::Window {

	class FrameProfilerWindowController : public DefaultWindowController {
	public:
		FrameProfilerWindowController() {
			m_WindowName = "Frame Profiler";
		}

		void Draw() override;

	private:
		void DrawControls(const EngineCore::Profiler::FrameProfileData* selectedFrame);
		void DrawHistoryGraph(const EngineCore::Profiler::FrameProfileData* selectedFrame);
		void DrawTimelineSection(const EngineCore::Profiler::FrameProfileData& frame);
		void DrawHierarchySection(const EngineCore::Profiler::FrameProfileData& frame);

		std::optional<uint64_t> m_SelectedFrameIndex;
		int m_GraphMode = 2; // 0: CPU Work, 1: GPU, 2: Overlay
	};

}
