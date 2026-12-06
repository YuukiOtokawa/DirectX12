#include "InspectorRegistry.h"

#include "ThirdParty/ImGui/Code/imgui.h"
#include "Engine/Source/Component/Polygon/FractalTreeRenderer.h"
#include "Engine/Source/Scene/SceneManager.h"

static void DrawFractalTreeRenderer(EngineCore::General::Component& component) {
	using EngineCore::General::FractalTreeRenderer;
	auto& tree = static_cast<FractalTreeRenderer&>(component);
	bool changed = false;

	// 基底の MeshRenderer の項目（シェーダー・マテリアル等）を先に描く
	EditorUI::InspectorRegistry::Get().DrawAs("MeshRenderer", component);
	ImGui::Separator();
	ImGui::Text("Fractal Tree");

	int depth = tree.GetBranchDepth();
	if (ImGui::SliderInt("Branch Depth", &depth, 0, FractalTreeRenderer::MaxBranchDepth)) {
		tree.SetBranchDepth(depth);
		changed = true;
	}
	float angle = tree.GetBranchAngle();
	if (ImGui::SliderFloat("Branch Angle", &angle, 0.0f, 90.0f)) {
		tree.SetBranchAngle(angle);
		changed = true;
	}
	float length = tree.GetBranchLength();
	if (ImGui::DragFloat("Branch Length", &length, 0.01f, 0.001f, 1000.0f)) {
		tree.SetBranchLength(length);
		changed = true;
	}
	float childScale = tree.GetChildScale();
	if (ImGui::SliderFloat("Child Scale", &childScale, 0.1f, 0.95f)) {
		tree.SetChildScale(childScale);
		changed = true;
	}

	if (changed) {
		if (auto* sceneMgr = EngineCore::Scene::SceneManager::GetInstance()) {
			sceneMgr->MarkDirty();
		}
	}

	ImGui::Text("Branches: %d", (1 << (tree.GetBranchDepth() + 1)) - 1);
}
REGISTER_INSPECTOR(FractalTreeRenderer, DrawFractalTreeRenderer)
