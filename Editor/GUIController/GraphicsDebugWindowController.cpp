#include "GraphicsDebugWindowController.h"

#include "Editor/EditorApp.h"
#include "Engine/Source/Render/RenderManager.h"

namespace {
	void DrawRenderTargetPreview(const char* label, const EngineCore::Render::RENDER_TARGET* rt) {
		ImGui::Text("%s", label);
		if (rt && rt->SRVHandle.ptr != 0) {
			ImGui::Image((void*)rt->SRVHandle.ptr, ImVec2(300.0f, 200.0f));
		} else {
			ImGui::TextDisabled("(unavailable)");
		}
	}
}

void GUIController::Window::GraphicsDebugWindowController::Draw() {
	auto* editorApp = Editor::EditorApp::GetInstance();
	if (editorApp) {
		int sourceIndex = (editorApp->GetDebugViewSource() == Editor::DebugViewSource::GameView) ? 1 : 0;
		const char* sourceItems[] = { "Scene View", "Game View" };
		ImGui::SetNextItemWidth(160.0f);
		if (ImGui::Combo("Source", &sourceIndex, sourceItems, IM_ARRAYSIZE(sourceItems))) {
			editorApp->SetDebugViewSource(
				sourceIndex == 1 ? Editor::DebugViewSource::GameView : Editor::DebugViewSource::SceneView);
		}

		if (editorApp->GetDebugViewSource() == Editor::DebugViewSource::GameView &&
			!editorApp->HasActiveGameCamera()) {
			ImGui::TextColored(
				ImVec4(1.0f, 0.8f, 0.2f, 1.0f),
				"No active Game Camera in scene (buffers show previous pass)");
		}
		ImGui::Separator();
	}

	auto* renderManager = EngineCore::Render::RenderManager::GetInstance();
	if (!renderManager) {
		ImGui::TextDisabled("RenderManager is unavailable.");
		return;
	}

	DrawRenderTargetPreview("Color Buffer", renderManager->GetColorBuffer());
	DrawRenderTargetPreview("Shadow Buffer", renderManager->GetShadowMapBuffer());
	DrawRenderTargetPreview("Normal Buffer", renderManager->GetNormalBuffer());
	// Position Buffer は廃止（Deferredで深度から復元する）。
	// 深度はImGui描画時点で DEPTH_WRITE 状態なので、そのままSRVとして表示はできない
	DrawRenderTargetPreview("Material Buffer", renderManager->GetMaterialBuffer());
	DrawRenderTargetPreview("Emission Buffer", renderManager->GetEmissionBuffer());
	DrawRenderTargetPreview("PostProcess Buffer", renderManager->GetPostProcessBuffer());
	DrawRenderTargetPreview("Lighted Color Buffer", renderManager->GetLightedColorBuffer());

	DrawBloom();
}

//==================================================
// Bloom
//==================================================

void GUIController::Window::GraphicsDebugWindowController::DrawBloom() {

	auto* renderManager = EngineCore::Render::RenderManager::GetInstance();
	if (!renderManager) return;

	ImGui::Separator();
	if (!ImGui::CollapsingHeader("Bloom", ImGuiTreeNodeFlags_DefaultOpen)) {
		return;
	}

	auto& bloom = renderManager->GetBloomSettings();

	ImGui::Checkbox("Enabled", &bloom.Enabled);

	// RTがR16G16B16A16_FLOATなので1.0超えのHDR値が残っている。閾値は1.0を超えて意味を持つ。
	ImGui::DragFloat("Threshold", &bloom.Threshold, 0.01f, 0.0f, 10.0f);
	ImGui::DragFloat("Knee",      &bloom.Knee,      0.01f, 0.01f,  1.0f);
	ImGui::DragFloat("Intensity", &bloom.Intensity, 0.01f, 0.0f,  5.0f);
	ImGui::DragFloat("Scatter",   &bloom.Scatter,   0.01f, 0.0f,  1.0f);

	// 中間バッファを画面全体に出して確認するためのモード
	const char* debugViewItems[] = {
		"Off (normal)",
		"Prefilter (MipDown[0])",
		"Smallest mip",
		"Final bloom (before composite)",
	};
	ImGui::Combo("Debug View", &bloom.DebugView, debugViewItems, IM_ARRAYSIZE(debugViewItems));

	const unsigned int mipCount = renderManager->GetBloomMipCount();
	ImGui::Text("Mip count: %u", mipCount);

	// ミップチェーンの中身。下り(MipDown)と上り(MipUp)を並べて見る。
	for (unsigned int i = 0; i < mipCount; ++i) {
		auto* down = renderManager->GetBloomMipDown(i);
		auto* up   = renderManager->GetBloomMipUp(i);
		if (!down || !up) continue;

		ImGui::Text("Mip %u  (%.0f x %.0f)", i, down->Size.x, down->Size.y);
		ImGui::Image((void*)down->SRVHandle.ptr, ImVec2(200.0f, 112.0f));
		ImGui::SameLine();
		ImGui::Image((void*)up->SRVHandle.ptr,   ImVec2(200.0f, 112.0f));
	}
}

