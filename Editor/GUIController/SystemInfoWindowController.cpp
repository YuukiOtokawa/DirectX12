#include "SystemInfoWindowController.h"

#include "Editor/EditorApp.h"
#include "Editor/Utility/SystemMonitor.h"

using namespace GUIController::Window;

namespace {
	double BytesToMB(uint64_t bytes) {
		return static_cast<double>(bytes) / (1024.0 * 1024.0);
	}

	double BytesToGB(uint64_t bytes) {
		return static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0);
	}
}

void SystemInfoWindowController::Draw() {
	const auto* app = Editor::EditorApp::GetInstance();
	if (!app) {
		ImGui::TextUnformatted("EditorApp is not initialized.");
		return;
	}

	const Editor::SystemMetrics& metrics = app->GetSystemMonitor().GetMetrics();

	if (ImGui::CollapsingHeader("Performance", ImGuiTreeNodeFlags_DefaultOpen)) {
		ImGui::Text("FPS: %.1f (Min: %.1f / Max: %.1f)",
			metrics.fpsAvg, metrics.fpsMin, metrics.fpsMax);
		ImGui::Text("Frame Time: %.2f ms (Min: %.2f ms / Max: %.2f ms)",
			metrics.frameTimeAvgMs, metrics.frameTimeMinMs, metrics.frameTimeMaxMs);
	}

	if (ImGui::CollapsingHeader("CPU & Memory", ImGuiTreeNodeFlags_DefaultOpen)) {
		ImGui::Text("Process CPU: %.1f %%", metrics.processCpuPercent);
		ImGui::Text("System CPU: %.1f %%", metrics.systemCpuPercent);
		ImGui::Separator();
		ImGui::Text("Process RAM (Working Set): %.1f MB", BytesToMB(metrics.processWorkingSetBytes));
		ImGui::Text("Process RAM (Private): %.1f MB", BytesToMB(metrics.processPrivateBytes));

		const uint64_t sysUsedBytes = (metrics.systemTotalRamBytes >= metrics.systemAvailRamBytes)
			? (metrics.systemTotalRamBytes - metrics.systemAvailRamBytes)
			: 0;
		ImGui::Text("System RAM: %.2f GB / %.2f GB",
			BytesToGB(sysUsedBytes), BytesToGB(metrics.systemTotalRamBytes));
		if (metrics.systemTotalRamBytes > 0) {
			const float ramRatio = static_cast<float>(sysUsedBytes) / static_cast<float>(metrics.systemTotalRamBytes);
			ImGui::ProgressBar(ramRatio, ImVec2(-1.0f, 0.0f));
		}
	}

	if (ImGui::CollapsingHeader("GPU & VRAM", ImGuiTreeNodeFlags_DefaultOpen)) {
		const char* gpuName = metrics.gpuMemory.adapterName.empty()
			? "Unknown"
			: metrics.gpuMemory.adapterName.c_str();
		ImGui::Text("GPU: %s", gpuName);
		ImGui::Text("VRAM Usage: %.1f MB / %.1f MB (Budget)",
			BytesToMB(metrics.gpuMemory.vramUsageBytes),
			BytesToMB(metrics.gpuMemory.vramBudgetBytes));
		if (metrics.gpuMemory.vramBudgetBytes > 0) {
			const float vramRatio = static_cast<float>(metrics.gpuMemory.vramUsageBytes)
				/ static_cast<float>(metrics.gpuMemory.vramBudgetBytes);
			ImGui::ProgressBar(vramRatio, ImVec2(-1.0f, 0.0f));
		}
		ImGui::Text("Dedicated VRAM: %.1f MB", BytesToMB(metrics.gpuMemory.dedicatedVideoMemoryBytes));
	}

	if (ImGui::CollapsingHeader("Render Stats", ImGuiTreeNodeFlags_DefaultOpen)) {
		const auto& rs = metrics.renderStats;
		ImGui::Text("Draw Calls: %u", rs.drawCallCount);
		ImGui::Indent();
		ImGui::Text("Shadow: %u | GameView: %u | SceneView: %u | PostProcess: %u",
			rs.shadowDrawCalls, rs.gameViewDrawCalls, rs.sceneViewDrawCalls, rs.postProcessDrawCalls);
		ImGui::Unindent();
		ImGui::Text("Vertices: %u | Triangles: %u", rs.vertexCount, rs.triangleCount);
		ImGui::Text("PSO Binds: %u", rs.psoBindCount);
	}

	if (ImGui::CollapsingHeader("Engine & Descriptors", ImGuiTreeNodeFlags_DefaultOpen)) {
		const uint32_t totalObjects = metrics.activeGameObjects + metrics.inactiveGameObjects;
		ImGui::Text("GameObjects: %u Active / %u Inactive (Total: %u)",
			metrics.activeGameObjects, metrics.inactiveGameObjects, totalObjects);
		ImGui::Text("Components: %u", metrics.totalComponents);
		ImGui::Separator();
		const auto& desc = metrics.descriptors;
		ImGui::Text("SRV (Total Pool): %u / %u", desc.srvUsed, desc.srvCapacity);
		ImGui::Text("RTV: %u / %u", desc.rtvUsed, desc.rtvCapacity);
		ImGui::Text("Material Block: %u / %u", desc.materialBlockUsed, desc.materialBlockCapacity);
	}
}
