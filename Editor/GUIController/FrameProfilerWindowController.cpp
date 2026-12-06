#include "FrameProfilerWindowController.h"

#include "Engine/Source/Utility/Profiler.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace GUIController::Window;

namespace {

	ImU32 ColorFromScopeName(const char* name) {
		uint32_t hash = 2166136261u;
		if (name) {
			for (const char* p = name; *p != '\0'; ++p) {
				hash ^= static_cast<uint8_t>(*p);
				hash *= 16777619u;
			}
		}
		const float hue = static_cast<float>(hash % 360u) / 360.0f;
		float r = 0.0f, g = 0.0f, b = 0.0f;
		ImGui::ColorConvertHSVtoRGB(hue, 0.55f, 0.80f, r, g, b);
		return IM_COL32(
			static_cast<int>(r * 255.0f),
			static_cast<int>(g * 255.0f),
			static_cast<int>(b * 255.0f),
			230);
	}

	template <typename SampleT>
	void DrawTimelineLane(
		const char* laneLabel,
		const std::vector<SampleT>& samples,
		double frameTotalMs) {
		ImGui::Text("%s", laneLabel);
		if (samples.empty()) {
			ImGui::TextDisabled("No samples recorded.");
			return;
		}

		uint16_t maxDepth = 0;
		double maxEndMs = frameTotalMs;
		for (const auto& s : samples) {
			maxDepth = (std::max)(maxDepth, s.depth);
			maxEndMs = (std::max)(maxEndMs, s.startMs + s.durationMs);
		}
		const double scaleMs = (maxEndMs > 0.001) ? maxEndMs : 1.0;
		const double percentBaseMs = (frameTotalMs > 0.001) ? frameTotalMs : scaleMs;

		const float rowHeight = 20.0f;
		const float rowSpacing = 2.0f;
		const float lanePadding = 4.0f;
		const float totalHeight = static_cast<float>(maxDepth + 1) * (rowHeight + rowSpacing) + lanePadding * 2.0f;

		const float availWidth = (std::max)(100.0f, ImGui::GetContentRegionAvail().x);
		const ImVec2 canvasPos = ImGui::GetCursorScreenPos();
		const ImVec2 canvasSize(availWidth, totalHeight);

		ImGui::InvisibleButton(laneLabel, canvasSize);
		const bool isHovered = ImGui::IsItemHovered();
		const ImVec2 mousePos = ImGui::GetMousePos();

		ImDrawList* drawList = ImGui::GetWindowDrawList();
		drawList->AddRectFilled(
			canvasPos,
			ImVec2(canvasPos.x + canvasSize.x, canvasPos.y + canvasSize.y),
			IM_COL32(25, 27, 32, 255));
		drawList->AddRect(
			canvasPos,
			ImVec2(canvasPos.x + canvasSize.x, canvasPos.y + canvasSize.y),
			IM_COL32(60, 65, 75, 255));

		const SampleT* hoveredSample = nullptr;

		for (const auto& s : samples) {
			const float x0 = canvasPos.x + static_cast<float>((s.startMs / scaleMs) * canvasSize.x);
			const float w = (std::max)(2.0f, static_cast<float>((s.durationMs / scaleMs) * canvasSize.x));
			const float x1 = (std::min)(canvasPos.x + canvasSize.x, x0 + w);
			const float y0 = canvasPos.y + lanePadding + static_cast<float>(s.depth) * (rowHeight + rowSpacing);
			const float y1 = y0 + rowHeight;

			const ImU32 fillCol = ColorFromScopeName(s.name);
			drawList->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), fillCol, 2.0f);
			drawList->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), IM_COL32(20, 20, 20, 180), 2.0f);

			const char* label = s.name ? s.name : "";
			if (x1 - x0 > 32.0f && label[0] != '\0') {
				const ImVec2 textPos(x0 + 4.0f, y0 + 3.0f);
				drawList->PushClipRect(ImVec2(x0 + 2.0f, y0), ImVec2(x1 - 2.0f, y1), true);
				drawList->AddText(textPos, IM_COL32(255, 255, 255, 255), label);
				drawList->PopClipRect();
			}

			if (isHovered &&
				mousePos.x >= x0 && mousePos.x <= x1 &&
				mousePos.y >= y0 && mousePos.y <= y1) {
				hoveredSample = &s;
			}
		}

		if (hoveredSample) {
			const double pct = (hoveredSample->durationMs / percentBaseMs) * 100.0;
			ImGui::BeginTooltip();
			ImGui::Text("%s", hoveredSample->name ? hoveredSample->name : "(unnamed)");
			ImGui::Text("Start: %.3f ms", hoveredSample->startMs);
			ImGui::Text("Duration: %.3f ms", hoveredSample->durationMs);
			ImGui::Text("%% of Frame: %.1f %%", pct);
			ImGui::EndTooltip();
		}
	}

	template <typename SampleT>
	void DrawScopeTreeNode(
		int index,
		const std::vector<SampleT>& samples,
		const std::vector<std::vector<int>>& children,
		const std::vector<double>& selfMs,
		double percentBaseMs) {
		const SampleT& s = samples[index];
		const bool hasChildren = !children[index].empty();

		ImGui::TableNextRow();
		ImGui::TableSetColumnIndex(0);

		ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_SpanFullWidth;
		if (!hasChildren) {
			flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
		} else if (s.depth == 0) {
			flags |= ImGuiTreeNodeFlags_DefaultOpen;
		}

		ImGui::PushID(index);
		const bool open = ImGui::TreeNodeEx(s.name ? s.name : "(unnamed)", flags);

		ImGui::TableSetColumnIndex(1);
		ImGui::Text("%.3f", s.durationMs);

		ImGui::TableSetColumnIndex(2);
		ImGui::Text("%.3f", selfMs[index]);

		ImGui::TableSetColumnIndex(3);
		const double pct = (percentBaseMs > 0.001) ? ((s.durationMs / percentBaseMs) * 100.0) : 0.0;
		ImGui::Text("%.1f%%", pct);

		if (hasChildren && open) {
			for (int childIdx : children[index]) {
				DrawScopeTreeNode(childIdx, samples, children, selfMs, percentBaseMs);
			}
			ImGui::TreePop();
		}
		ImGui::PopID();
	}

	template <typename SampleT>
	void DrawScopeHierarchyTable(
		const char* tableId,
		const std::vector<SampleT>& samples,
		double frameTotalMs) {
		if (samples.empty()) {
			ImGui::TextDisabled("No samples recorded.");
			return;
		}

		const int n = static_cast<int>(samples.size());
		std::vector<std::vector<int>> children(n);
		std::vector<int> roots;
		std::vector<double> selfMs(n, 0.0);

		for (int i = 0; i < n; ++i) {
			selfMs[i] = samples[i].durationMs;
		}

		for (int i = 0; i < n; ++i) {
			const int parent = static_cast<int>(samples[i].parentIndex);
			if (parent >= 0 && parent < n) {
				children[parent].push_back(i);
				selfMs[parent] = (std::max)(0.0, selfMs[parent] - samples[i].durationMs);
			} else {
				roots.push_back(i);
			}
		}

		double maxEndMs = frameTotalMs;
		if (maxEndMs <= 0.001) {
			for (const auto& s : samples) {
				maxEndMs = (std::max)(maxEndMs, s.startMs + s.durationMs);
			}
		}

		const ImGuiTableFlags tableFlags =
			ImGuiTableFlags_BordersV |
			ImGuiTableFlags_BordersOuterH |
			ImGuiTableFlags_Resizable |
			ImGuiTableFlags_RowBg |
			ImGuiTableFlags_ScrollY;

		if (ImGui::BeginTable(tableId, 4, tableFlags, ImVec2(0.0f, 0.0f))) {
			ImGui::TableSetupScrollFreeze(0, 1);
			ImGui::TableSetupColumn("Scope", ImGuiTableColumnFlags_NoHide);
			ImGui::TableSetupColumn("Time (ms)", ImGuiTableColumnFlags_WidthFixed, 90.0f);
			ImGui::TableSetupColumn("Self (ms)", ImGuiTableColumnFlags_WidthFixed, 90.0f);
			ImGui::TableSetupColumn("% of Frame", ImGuiTableColumnFlags_WidthFixed, 90.0f);
			ImGui::TableHeadersRow();

			for (int rootIdx : roots) {
				DrawScopeTreeNode(rootIdx, samples, children, selfMs, maxEndMs);
			}

			ImGui::EndTable();
		}
	}

} // namespace

void FrameProfilerWindowController::Draw() {
	const size_t historyCount = EngineCore::Profiler::GetHistoryCount();
	if (historyCount == 0) {
		DrawControls(nullptr);
		ImGui::TextDisabled("No profiler history available yet.");
		return;
	}

	const EngineCore::Profiler::FrameProfileData* selectedFrame = nullptr;
	if (m_SelectedFrameIndex.has_value()) {
		selectedFrame = EngineCore::Profiler::FindHistoryFrameByIndex(*m_SelectedFrameIndex);
		if (!selectedFrame) {
			m_SelectedFrameIndex.reset();
		}
	}

	if (!selectedFrame) {
		selectedFrame = EngineCore::Profiler::GetHistoryFrame(historyCount - 1);
	}

	DrawControls(selectedFrame);
	ImGui::Separator();
	DrawHistoryGraph(selectedFrame);

	if (selectedFrame) {
		ImGui::Separator();
		DrawTimelineSection(*selectedFrame);
		ImGui::Separator();
		DrawHierarchySection(*selectedFrame);
	}
}

void FrameProfilerWindowController::DrawControls(const EngineCore::Profiler::FrameProfileData* selectedFrame) {
	const bool frozen = EngineCore::Profiler::IsFrozen();
	if (ImGui::Button(frozen ? "Resume" : "Freeze")) {
		const bool nextFrozen = !frozen;
		EngineCore::Profiler::SetFrozen(nextFrozen);
		if (!nextFrozen) {
			m_SelectedFrameIndex.reset();
		} else if (selectedFrame) {
			m_SelectedFrameIndex = selectedFrame->frameIndex;
		}
	}

	ImGui::SameLine();
	ImGui::SetNextItemWidth(130.0f);
	const char* graphModes[] = { "CPU Work", "GPU", "Overlay" };
	ImGui::Combo("##GraphMode", &m_GraphMode, graphModes, IM_ARRAYSIZE(graphModes));

	if (selectedFrame) {
		ImGui::SameLine();
		ImGui::Text("Frame #%llu | CPU Work: %.2f ms (Frame: %.2f ms) | GPU: %.2f ms",
			static_cast<unsigned long long>(selectedFrame->frameIndex),
			selectedFrame->cpuWorkMs,
			selectedFrame->totalFrameMs,
			selectedFrame->totalGpuMs);
	}
}

void FrameProfilerWindowController::DrawHistoryGraph(const EngineCore::Profiler::FrameProfileData* selectedFrame) {
	const size_t historyCount = EngineCore::Profiler::GetHistoryCount();
	const size_t capacity = EngineCore::Profiler::kHistoryCapacity;

	double maxValMs = 35.0;
	for (size_t i = 0; i < historyCount; ++i) {
		const auto* f = EngineCore::Profiler::GetHistoryFrame(i);
		if (!f) {
			continue;
		}
		if (m_GraphMode == 0 || m_GraphMode == 2) {
			maxValMs = (std::max)(maxValMs, f->cpuWorkMs);
		}
		if (m_GraphMode == 1 || m_GraphMode == 2) {
			maxValMs = (std::max)(maxValMs, f->totalGpuMs);
		}
	}
	maxValMs *= 1.1;

	const float graphHeight = 110.0f;
	const float availWidth = (std::max)(120.0f, ImGui::GetContentRegionAvail().x);
	const ImVec2 canvasPos = ImGui::GetCursorScreenPos();
	const ImVec2 canvasSize(availWidth, graphHeight);

	ImGui::InvisibleButton("##HistoryGraph", canvasSize);
	const bool isHovered = ImGui::IsItemHovered();
	const ImVec2 mousePos = ImGui::GetMousePos();

	ImDrawList* drawList = ImGui::GetWindowDrawList();
	drawList->AddRectFilled(
		canvasPos,
		ImVec2(canvasPos.x + canvasSize.x, canvasPos.y + canvasSize.y),
		IM_COL32(22, 24, 28, 255));
	drawList->AddRect(
		canvasPos,
		ImVec2(canvasPos.x + canvasSize.x, canvasPos.y + canvasSize.y),
		IM_COL32(60, 65, 75, 255));

	const float barSlotWidth = canvasSize.x / static_cast<float>(capacity);
	const float barGap = (barSlotWidth > 3.0f) ? 1.0f : 0.0f;
	const size_t startSlot = (historyCount < capacity) ? (capacity - historyCount) : 0;

	const EngineCore::Profiler::FrameProfileData* hoveredFrame = nullptr;

	for (size_t i = 0; i < historyCount; ++i) {
		const auto* f = EngineCore::Profiler::GetHistoryFrame(i);
		if (!f) {
			continue;
		}
		const size_t slot = startSlot + i;
		const float x0 = canvasPos.x + static_cast<float>(slot) * barSlotWidth;
		const float x1 = (std::max)(x0 + 1.0f, x0 + barSlotWidth - barGap);

		if (m_GraphMode == 0 || m_GraphMode == 2) {
			const float h = static_cast<float>((std::min)(1.0, f->cpuWorkMs / maxValMs)) * graphHeight;
			const float y0 = canvasPos.y + graphHeight - h;
			const ImU32 cpuCol = (m_GraphMode == 2) ? IM_COL32(80, 175, 255, 180) : IM_COL32(80, 175, 255, 230);
			drawList->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, canvasPos.y + graphHeight), cpuCol);
		}
		if (m_GraphMode == 1 || m_GraphMode == 2) {
			const float h = static_cast<float>((std::min)(1.0, f->totalGpuMs / maxValMs)) * graphHeight;
			const float y0 = canvasPos.y + graphHeight - h;
			const ImU32 gpuCol = (m_GraphMode == 2) ? IM_COL32(110, 220, 130, 165) : IM_COL32(110, 220, 130, 230);
			drawList->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, canvasPos.y + graphHeight), gpuCol);
		}

		if (selectedFrame && f->frameIndex == selectedFrame->frameIndex) {
			drawList->AddRect(
				ImVec2(x0, canvasPos.y),
				ImVec2(x1, canvasPos.y + graphHeight),
				IM_COL32(255, 220, 80, 255),
				0.0f, 0, 1.5f);
		}

		if (isHovered && mousePos.x >= x0 && mousePos.x < x0 + barSlotWidth) {
			hoveredFrame = f;
		}
	}

	// Reference lines: 16.67 ms (60 FPS) & 33.33 ms (30 FPS)
	auto drawRefLine = [&](double ms, ImU32 color, const char* label) {
		const float y = canvasPos.y + graphHeight - static_cast<float>(ms / maxValMs) * graphHeight;
		if (y >= canvasPos.y && y <= canvasPos.y + graphHeight) {
			drawList->AddLine(ImVec2(canvasPos.x, y), ImVec2(canvasPos.x + canvasSize.x, y), color, 1.0f);
			drawList->AddText(ImVec2(canvasPos.x + 4.0f, y - 14.0f), color, label);
		}
	};
	drawRefLine(16.67, IM_COL32(100, 220, 120, 200), "16.67 ms (60 FPS)");
	drawRefLine(33.33, IM_COL32(235, 110, 90, 200), "33.33 ms (30 FPS)");

	if (hoveredFrame) {
		ImGui::BeginTooltip();
		ImGui::Text("Frame #%llu", static_cast<unsigned long long>(hoveredFrame->frameIndex));
		ImGui::Text("CPU Work: %.2f ms (Frame: %.2f ms)", hoveredFrame->cpuWorkMs, hoveredFrame->totalFrameMs);
		ImGui::Text("GPU: %.2f ms", hoveredFrame->totalGpuMs);
		ImGui::EndTooltip();

		if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
			m_SelectedFrameIndex = hoveredFrame->frameIndex;
			EngineCore::Profiler::SetFrozen(true);
		}
	}
}

void FrameProfilerWindowController::DrawTimelineSection(const EngineCore::Profiler::FrameProfileData& frame) {
	DrawTimelineLane("CPU Timeline", frame.cpuScopes, frame.totalFrameMs);
	ImGui::Spacing();
	DrawTimelineLane("GPU Timeline", frame.gpuScopes, frame.totalGpuMs);
}

void FrameProfilerWindowController::DrawHierarchySection(const EngineCore::Profiler::FrameProfileData& frame) {
	if (ImGui::BeginTabBar("##ProfilerTreeTabs")) {
		if (ImGui::BeginTabItem("CPU")) {
			DrawScopeHierarchyTable("##CpuScopeTable", frame.cpuScopes, frame.totalFrameMs);
			ImGui::EndTabItem();
		}
		if (ImGui::BeginTabItem("GPU")) {
			DrawScopeHierarchyTable("##GpuScopeTable", frame.gpuScopes, frame.totalGpuMs);
			ImGui::EndTabItem();
		}
		ImGui::EndTabBar();
	}
}
