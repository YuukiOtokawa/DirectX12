#include "EditorCameraController.h"
#include "ThirdParty/ImGui/Code/imgui.h"
#include "Engine/Source/GameObject/GameObject.h"
#include "Engine/Source/Component/Transform/Transform.h"
#include "Engine/Source/Utility/FrameTime.h"

using namespace EngineCore::General;

EditorCameraController::EditorCameraController() : m_MoveSpeed(5.0f), m_LookSensitivity(0.003f) {}

// Engine::Update から毎フレーム1回呼ばれる。ImGui の入力は直前の ImGui フレーム（前フレームの描画時）のもの
void EditorCameraController::Update() {
	// 右ボタンを離したら操作を終える（Scene View の外で離しても終わる）
	if (!ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
		s_IsControlling = false;
	}
	if (!s_IsControlling) {
		return;
	}

	auto transform = GetOwner()->GetComponent<Transform>();
	if (!transform) return;

	ImGuiIO& io = ImGui::GetIO();

	// 1. 向き（右ドラッグ）。MouseDelta は1フレーム分の移動量なので、deltaTime は掛けない
	Vector3 rot = transform->GetRotation();
	rot.y += io.MouseDelta.x * m_LookSensitivity; // Yaw (left/right)
	rot.x += io.MouseDelta.y * m_LookSensitivity; // Pitch (up/down)

	// Clamp pitch to prevent camera flipping
	if (rot.x > 1.5f) rot.x = 1.5f;
	if (rot.x < -1.5f) rot.x = -1.5f;

	transform->SetRotation(rot);

	// 2. 移動（WASD + QE）。フレームレートに依らないよう deltaTime を掛ける
	float step = m_MoveSpeed * EngineCore::Time::GetDeltaTime();
	if (io.KeyShift) {
		step *= 3.0f; // Fast move speed (Shift + WASD)
	}

	Vector3 pos = transform->GetPosition();
	Vector3 forward = transform->GetForward();
	Vector3 right = transform->GetRight();

	if (ImGui::IsKeyDown(ImGuiKey_W)) {
		pos = pos + forward * step;
	}
	if (ImGui::IsKeyDown(ImGuiKey_S)) {
		pos = pos - forward * step;
	}
	if (ImGui::IsKeyDown(ImGuiKey_A)) {
		pos = pos - right * step;
	}
	if (ImGui::IsKeyDown(ImGuiKey_D)) {
		pos = pos + right * step;
	}
	if (ImGui::IsKeyDown(ImGuiKey_Q)) {
		pos.y = pos.y - step; // Downward
	}
	if (ImGui::IsKeyDown(ImGuiKey_E)) {
		pos.y = pos.y + step; // Upward
	}

	transform->SetPosition(pos);
}
