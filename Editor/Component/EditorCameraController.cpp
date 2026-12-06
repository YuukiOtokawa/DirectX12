#include "EditorCameraController.h"
#include "Engine/Source/Input/Input.h"
#include "Engine/Source/GameObject/GameObject.h"
#include "Engine/Source/Component/Transform/Transform.h"
#include "Engine/Source/Utility/FrameTime.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

using namespace EngineCore::General;

// Raw Input のカウント値はポインター加速なしの生値のため、Phase 0 の実測比（約 1 : 1.58）を踏まえて 0.003f から調整
EditorCameraController::EditorCameraController() : m_MoveSpeed(5.0f), m_LookSensitivity(0.0045f) {}

// Engine::Update から毎フレーム1回呼ばれる。入力はデバイス層（SetEnabled 非依存）から取得し、IME 状態に左右されない
void EditorCameraController::Update() {
	// アプリ非アクティブまたは右ボタンを離したら操作を終える（Scene View の外で離しても終わる）
	if (!EngineCore::Input::Device::IsAppActive() ||
		!EngineCore::Input::Device::GetMouseButton(EngineCore::Input::MouseButton::Right)) {
		s_IsControlling = false;
	}
	if (!s_IsControlling) {
		return;
	}

	auto transform = GetOwner()->GetComponent<Transform>();
	if (!transform) return;

	// 1. 向き（右ドラッグ）。Raw Input の1フレーム分カウント移動量なので deltaTime は掛けない
	const auto mouseDelta = EngineCore::Input::Device::GetRawMouseDelta();
	Vector3 rot = transform->GetRotation();
	rot.y += mouseDelta.x * m_LookSensitivity; // Yaw (left/right)
	rot.x += mouseDelta.y * m_LookSensitivity; // Pitch (up/down)

	// Clamp pitch to prevent camera flipping
	if (rot.x > 1.5f) rot.x = 1.5f;
	if (rot.x < -1.5f) rot.x = -1.5f;

	transform->SetRotation(rot);

	// 2. 移動（WASD + QE）。フレームレートに依らないよう UnscaledDeltaTime を掛ける
	float step = m_MoveSpeed * EngineCore::Time::GetUnscaledDeltaTime();
	if (EngineCore::Input::Device::GetKey(VK_SHIFT)) {
		step *= 3.0f; // Fast move speed (Shift + WASD)
	}

	Vector3 pos = transform->GetPosition();
	Vector3 forward = transform->GetForward();
	Vector3 right = transform->GetRight();

	if (EngineCore::Input::Device::GetKey('W')) {
		pos = pos + forward * step;
	}
	if (EngineCore::Input::Device::GetKey('S')) {
		pos = pos - forward * step;
	}
	if (EngineCore::Input::Device::GetKey('A')) {
		pos = pos - right * step;
	}
	if (EngineCore::Input::Device::GetKey('D')) {
		pos = pos + right * step;
	}
	if (EngineCore::Input::Device::GetKey('Q')) {
		pos.y = pos.y - step; // Downward
	}
	if (EngineCore::Input::Device::GetKey('E')) {
		pos.y = pos.y + step; // Upward
	}

	transform->SetPosition(pos);
}
