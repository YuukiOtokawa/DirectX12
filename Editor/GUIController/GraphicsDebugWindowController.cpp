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
	DrawSkyClouds();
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

//==================================================
// Sky Clouds
//==================================================

void GUIController::Window::GraphicsDebugWindowController::DrawSkyClouds() {

	auto* renderManager = EngineCore::Render::RenderManager::GetInstance();
	if (!renderManager) return;

	ImGui::Separator();
	if (!ImGui::CollapsingHeader("Sky Clouds (Ace Combat Style)", ImGuiTreeNodeFlags_DefaultOpen)) {
		return;
	}

	auto& clouds = renderManager->GetSkyCloudSettings();

	ImGui::Checkbox("Enabled##SkyClouds", &clouds.Enabled);
	ImGui::SameLine();
	ImGui::Checkbox("Ignore SkyDome Depth", &clouds.RespectGBufferOnly);
	ImGui::SameLine();
	if (ImGui::Button("Regenerate 3D Noise")) {
		renderManager->RegenerateSkyCloudNoise();
	}

	// --- プリセットボタン ---
	ImGui::Text("Presets:");
	if (ImGui::Button("Scene Scale (Flyable)")) {
		clouds.PlanetRadius = 250000.0f;
		clouds.CloudBottom  = 55.0f;
		clouds.CloudTop     = 380.0f;
		clouds.MaxDistance  = 3000.0f;
		clouds.ShapeScale   = 360.0f;
		clouds.DetailScale  = 38.0f;
		clouds.WeatherScale = 1900.0f;
		clouds.WindSkew     = 28.0f;
		clouds.WindSpeed    = 4.5f;
		clouds.Density      = 0.075f;
		clouds.HazeDistance = 1200.0f;
	}
	ImGui::SameLine();
	if (ImGui::Button("Real Scale (1500m-9500m)")) {
		clouds.PlanetRadius = 6371000.0f;
		clouds.CloudBottom  = 1400.0f;
		clouds.CloudTop     = 9500.0f;
		clouds.MaxDistance  = 75000.0f;
		clouds.ShapeScale   = 9000.0f;
		clouds.DetailScale  = 950.0f;
		clouds.WeatherScale = 48000.0f;
		clouds.WindSkew     = 700.0f;
		clouds.WindSpeed    = 110.0f;
		clouds.Density      = 0.0030f;
		clouds.HazeDistance = 30000.0f;
	}

	if (ImGui::Button("Cumulus Sea")) {
		clouds.CloudBottom     = 55.0f;
		clouds.CloudTop        = 360.0f;
		clouds.MaxDistance     = 2600.0f;
		clouds.ShapeScale      = 360.0f;
		clouds.DetailScale     = 38.0f;
		clouds.WeatherScale    = 1900.0f;
		clouds.Coverage        = 0.50f;
		clouds.CloudTypeBias   = 0.25f;
		clouds.Density         = 0.082f;
		clouds.DetailErosion   = 0.55f;
		clouds.AnvilAmount     = 0.40f;
		clouds.BaseHeightVar   = 0.65f;
		clouds.CirrusIntensity = 0.38f;
		clouds.SunIntensity    = 2.15f;
		clouds.MultiScatter    = 0.65f;
		clouds.PowderStrength  = 0.72f;
		clouds.AmbientTop[0]   = 0.74f; clouds.AmbientTop[1]   = 0.84f; clouds.AmbientTop[2]   = 0.98f;
		clouds.AmbientBottom[0]= 0.38f; clouds.AmbientBottom[1]= 0.48f; clouds.AmbientBottom[2]= 0.65f;
		clouds.HazeColor[0]    = 0.52f; clouds.HazeColor[1]    = 0.68f; clouds.HazeColor[2]    = 0.90f;
		renderManager->RegenerateSkyCloudNoise();
	}
	ImGui::SameLine();
	if (ImGui::Button("Towering Cumulonimbus")) {
		clouds.CloudBottom     = 50.0f;
		clouds.CloudTop        = 460.0f;
		clouds.MaxDistance     = 3500.0f;
		clouds.ShapeScale      = 330.0f;
		clouds.DetailScale     = 35.0f;
		clouds.WeatherScale    = 1800.0f;
		clouds.Coverage        = 0.54f;
		clouds.CloudTypeBias   = 0.58f;
		clouds.Density         = 0.095f;
		clouds.DetailErosion   = 0.58f;
		clouds.AnvilAmount     = 0.55f;
		clouds.BaseHeightVar   = 0.60f;
		clouds.CirrusIntensity = 0.42f;
		clouds.SunIntensity    = 2.35f;
		clouds.MultiScatter    = 0.68f;
		clouds.PowderStrength  = 0.82f;
		clouds.AmbientTop[0]   = 0.76f; clouds.AmbientTop[1]   = 0.86f; clouds.AmbientTop[2]   = 0.99f;
		clouds.AmbientBottom[0]= 0.38f; clouds.AmbientBottom[1]= 0.50f; clouds.AmbientBottom[2]= 0.68f;
		clouds.HazeColor[0]    = 0.48f; clouds.HazeColor[1]    = 0.64f; clouds.HazeColor[2]    = 0.88f;
		renderManager->RegenerateSkyCloudNoise();
	}
	ImGui::SameLine();
	if (ImGui::Button("Overcast Stratus")) {
		clouds.Coverage        = 0.76f;
		clouds.CloudTypeBias   = -0.30f;
		clouds.DetailErosion   = 0.32f;
		clouds.AnvilAmount     = 0.35f;
		clouds.BaseHeightVar   = 0.50f;
		clouds.CirrusIntensity = 0.20f;
		clouds.SunIntensity    = 1.45f;
		clouds.MultiScatter    = 0.60f;
		clouds.PowderStrength  = 0.50f;
		clouds.AmbientTop[0]   = 0.55f; clouds.AmbientTop[1]   = 0.60f; clouds.AmbientTop[2]   = 0.68f;
		clouds.AmbientBottom[0]= 0.26f; clouds.AmbientBottom[1]= 0.30f; clouds.AmbientBottom[2]= 0.38f;
		clouds.HazeColor[0]    = 0.45f; clouds.HazeColor[1]    = 0.52f; clouds.HazeColor[2]    = 0.62f;
	}
	ImGui::SameLine();
	if (ImGui::Button("Golden Sunset")) {
		clouds.SunIntensity     = 2.50f;
		clouds.AmbientTop[0]    = 0.88f; clouds.AmbientTop[1]    = 0.55f; clouds.AmbientTop[2]    = 0.62f;
		clouds.AmbientBottom[0] = 0.32f; clouds.AmbientBottom[1] = 0.22f; clouds.AmbientBottom[2] = 0.38f;
		clouds.HazeColor[0]     = 0.88f; clouds.HazeColor[1]     = 0.52f; clouds.HazeColor[2]     = 0.38f;
	}

	ImGui::Separator();
	ImGui::Text("Cloud Layer Geometry");
	ImGui::DragFloat("Planet Radius", &clouds.PlanetRadius, 1000.0f, 10000.0f, 10000000.0f);
	ImGui::DragFloat("Cloud Bottom",  &clouds.CloudBottom,  1.0f,    5.0f,     10000.0f);
	ImGui::DragFloat("Cloud Top",     &clouds.CloudTop,     1.0f,    10.0f,    20000.0f);
	ImGui::DragFloat("Max Distance",  &clouds.MaxDistance,  10.0f,   100.0f,   100000.0f);

	ImGui::Separator();
	ImGui::Text("Cloud Shape & Weather");
	ImGui::SliderFloat("Coverage",         &clouds.Coverage,        0.0f,  1.0f);
	ImGui::SliderFloat("Cloud Type Bias",  &clouds.CloudTypeBias,  -0.5f,  1.0f);
	ImGui::DragFloat("Density",            &clouds.Density,         0.001f, 0.0005f, 1.0f, "%.4f");
	ImGui::SliderFloat("Detail Erosion",   &clouds.DetailErosion,   0.0f,  1.0f);
	ImGui::SliderFloat("Anvil Spread",     &clouds.AnvilAmount,     0.0f,  1.0f);
	ImGui::SliderFloat("Base Height Var",  &clouds.BaseHeightVar,   0.0f,  1.0f);
	ImGui::SliderFloat("Cirrus Intensity", &clouds.CirrusIntensity, 0.0f,  1.0f);

	ImGui::Separator();
	ImGui::Text("Scales & Wind");
	ImGui::DragFloat("Shape Scale",   &clouds.ShapeScale,       5.0f,  10.0f, 50000.0f);
	ImGui::DragFloat("Detail Scale",  &clouds.DetailScale,      1.0f,  2.0f,  10000.0f);
	ImGui::DragFloat("Weather Scale", &clouds.WeatherScale,     20.0f, 50.0f, 200000.0f);
	ImGui::DragFloat("Wind Skew",     &clouds.WindSkew,         1.0f,  0.0f,  5000.0f);
	ImGui::SliderFloat("Wind Angle",  &clouds.WindDirectionDeg, 0.0f,  360.0f);
	ImGui::DragFloat("Wind Speed",    &clouds.WindSpeed,        0.2f,  0.0f,  500.0f);
	ImGui::SliderFloat("Evolve Speed",&clouds.EvolveSpeed,      0.0f,  5.0f);

	ImGui::Separator();
	ImGui::Text("Lighting & Atmosphere");
	ImGui::SliderFloat("Sun Intensity",    &clouds.SunIntensity,    0.0f,  8.0f);
	ImGui::SliderFloat("Forward G",        &clouds.ForwardG,        0.0f,  0.95f);
	ImGui::SliderFloat("Back G",           &clouds.BackG,          -0.8f,  0.0f);
	ImGui::SliderFloat("Phase Blend",      &clouds.PhaseBlend,      0.0f,  1.0f);
	ImGui::SliderFloat("Multi Scatter",    &clouds.MultiScatter,    0.0f,  1.0f);
	ImGui::SliderFloat("Beer-Powder",      &clouds.PowderStrength,  0.0f,  1.0f);
	ImGui::ColorEdit3("Ambient Top",       clouds.AmbientTop);
	ImGui::ColorEdit3("Ambient Bottom",    clouds.AmbientBottom);
	ImGui::ColorEdit3("Horizon Haze",      clouds.HazeColor);
	ImGui::DragFloat("Haze Distance",      &clouds.HazeDistance,    10.0f, 50.0f, 100000.0f);
	ImGui::SliderFloat("Sky BG Fallback",  &clouds.SkyBgIntensity,  0.0f,  2.0f);

	ImGui::Separator();
	ImGui::Text("Quality & Temporal");
	ImGui::SliderInt("Max Steps",        &clouds.MaxSteps,      16,   128);
	ImGui::SliderInt("Light Steps",      &clouds.LightSteps,    2,    12);
	ImGui::SliderFloat("Temporal Blend", &clouds.TemporalBlend, 0.0f, 0.96f);

	const char* cloudDebugItems[] = {
		"0: Off (Normal Composite)",
		"1: Raw Raymarch (Half-Res)",
		"2: Temporal Accumulated (Half-Res)",
		"3: Cloud Distance Buffer",
		"4: Weather Map (2D)",
	};
	ImGui::Combo("Debug View##SkyClouds", &clouds.DebugView, cloudDebugItems, IM_ARRAYSIZE(cloudDebugItems));

	if (auto* weather = renderManager->GetCloudWeatherMap()) {
		ImGui::Text("Weather Map (512x512) / Temporal Cloud (960x540)");
		ImGui::Image((void*)weather->SRVHandle.ptr, ImVec2(140.0f, 140.0f));
		if (auto* hist = renderManager->GetCloudHistoryBuffer(1)) {
			ImGui::SameLine();
			ImGui::Image((void*)hist->SRVHandle.ptr, ImVec2(248.0f, 140.0f));
		}
	}
}


