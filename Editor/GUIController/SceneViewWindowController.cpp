#include "SceneViewWindowController.h"
#include "Render/RenderManager.h"
#include "ThirdParty/ImGui/Code/imgui.h"
#include "Editor/Component/EditorCameraController.h"
#include "Editor/EditorApp.h"
#include "Editor/Utility/EditorAssetActions.h"
#include "Editor/Utility/EditorDragDrop.h"
#include "Engine/Source/Component/Camera/Camera.h"
#include "Engine/Source/Component/Transform/Transform.h"
#include "Engine/Source/GameObject/GameObject.h"
#include "Engine/Source/Manager/ObjectManager.h"
#include "Engine/Source/Utility/Log.h"

#include <DirectXMath.h>
#include <cmath>
#include <string>

using namespace GUIController::Window;

namespace {
	bool IsFiniteVector3(const Vector3& v) {
		return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
	}

	Vector3 ComputeModelDropPosition(
		const ImVec2& imageMin,
		const ImVec2& imageSize,
		const ImVec2& mousePos,
		EngineCore::General::Camera* editorCamera) {
		const Vector3 kOrigin{ 0.0f, 0.0f, 0.0f };
		if (!editorCamera || imageSize.x <= 0.0f || imageSize.y <= 0.0f) {
			return kOrigin;
		}

		const float ndcX = ((mousePos.x - imageMin.x) / imageSize.x) * 2.0f - 1.0f;
		const float ndcY = 1.0f - ((mousePos.y - imageMin.y) / imageSize.y) * 2.0f;
		if (!std::isfinite(ndcX) || !std::isfinite(ndcY)) {
			return kOrigin;
		}

		const DirectX::XMMATRIX vp = DirectX::XMMatrixMultiply(
			editorCamera->GetViewMatrix(),
			editorCamera->GetProjectionMatrix());
		DirectX::XMVECTOR det = DirectX::XMVectorZero();
		const DirectX::XMMATRIX invVP = DirectX::XMMatrixInverse(&det, vp);
		const float detScalar = DirectX::XMVectorGetX(det);
		if (!std::isfinite(detScalar) || std::fabs(detScalar) < 1e-6f) {
			return kOrigin;
		}

		const DirectX::XMVECTOR nearH = DirectX::XMVector4Transform(
			DirectX::XMVectorSet(ndcX, ndcY, 0.0f, 1.0f),
			invVP);
		const DirectX::XMVECTOR farH = DirectX::XMVector4Transform(
			DirectX::XMVectorSet(ndcX, ndcY, 1.0f, 1.0f),
			invVP);

		const float nearWComp = DirectX::XMVectorGetW(nearH);
		const float farWComp = DirectX::XMVectorGetW(farH);
		if (!std::isfinite(nearWComp) || std::fabs(nearWComp) < 1e-6f ||
			!std::isfinite(farWComp) || std::fabs(farWComp) < 1e-6f) {
			return kOrigin;
		}

		const DirectX::XMVECTOR nearW = DirectX::XMVectorScale(nearH, 1.0f / nearWComp);
		const DirectX::XMVECTOR farW = DirectX::XMVectorScale(farH, 1.0f / farWComp);

		DirectX::XMFLOAT3 nearPosF{};
		DirectX::XMFLOAT3 farPosF{};
		DirectX::XMStoreFloat3(&nearPosF, nearW);
		DirectX::XMStoreFloat3(&farPosF, farW);
		const Vector3 nearPos{ nearPosF.x, nearPosF.y, nearPosF.z };
		const Vector3 farPos{ farPosF.x, farPosF.y, farPosF.z };
		if (!IsFiniteVector3(nearPos) || !IsFiniteVector3(farPos)) {
			return kOrigin;
		}

		Vector3 rayOrigin = nearPos;
		if (auto* owner = editorCamera->GetOwner()) {
			if (auto* cameraTransform = owner->GetComponent<EngineCore::General::Transform>()) {
				const Vector3 camPos = cameraTransform->GetPosition();
				if (IsFiniteVector3(camPos)) {
					rayOrigin = camPos;
				}
			}
		}

		const DirectX::XMVECTOR rayDelta = DirectX::XMVectorSubtract(farW, nearW);
		const float rayDeltaLenSq = DirectX::XMVectorGetX(DirectX::XMVector3LengthSq(rayDelta));
		if (!std::isfinite(rayDeltaLenSq) || rayDeltaLenSq < 1e-12f) {
			return kOrigin;
		}

		const DirectX::XMVECTOR rayDirVec = DirectX::XMVector3Normalize(rayDelta);
		DirectX::XMFLOAT3 rayDirF{};
		DirectX::XMStoreFloat3(&rayDirF, rayDirVec);
		const Vector3 rayDir{ rayDirF.x, rayDirF.y, rayDirF.z };
		if (!IsFiniteVector3(rayDir)) {
			return kOrigin;
		}

		constexpr float kDefaultDistance = 10.0f;
		constexpr float kMaxGroundDistance = 100.0f;
		float distance = kDefaultDistance;
		if (std::fabs(rayDir.y) > 1e-4f) {
			const float t = -rayOrigin.y / rayDir.y;
			if (std::isfinite(t) && t > 0.0f && t <= kMaxGroundDistance) {
				distance = t;
			}
		}

		const Vector3 spawnPos = rayOrigin + rayDir * distance;
		return IsFiniteVector3(spawnPos) ? spawnPos : kOrigin;
	}
}

void SceneViewWindowController::Draw() {
	auto renderManager = EngineCore::Render::RenderManager::GetInstance();
	if (!renderManager) return;

	auto sceneViewTarget = renderManager->GetSceneViewTarget();
	if (!sceneViewTarget) return;

	m_GizmoController.DrawToolbar();

	if (auto* editorApp = Editor::EditorApp::GetInstance()) {
		using EngineCore::Render::SceneDebugMode;
		static constexpr SceneDebugMode kModes[] = {
			SceneDebugMode::Shaded,
			SceneDebugMode::Wireframe,
			SceneDebugMode::ColorBuffer,
			SceneDebugMode::NormalBuffer,
			SceneDebugMode::MaterialBuffer,
			SceneDebugMode::EmissionBuffer,
			SceneDebugMode::ShadowMap,
		};
		static const char* kModeLabels[] = {
			"Shaded",
			"Wireframe",
			"Color",
			"Normal",
			"Material",
			"Emission",
			"Shadow",
		};

		const SceneDebugMode currentMode = editorApp->GetSceneDebugMode();
		int currentIndex = 0;
		for (int i = 0; i < IM_ARRAYSIZE(kModes); ++i) {
			if (kModes[i] == currentMode) {
				currentIndex = i;
				break;
			}
		}

		ImGui::SameLine();
		ImGui::TextDisabled("|");
		ImGui::SameLine();
		ImGui::SetNextItemWidth(100.0f);
		if (ImGui::Combo("Mode", &currentIndex, kModeLabels, IM_ARRAYSIZE(kModeLabels))) {
			editorApp->SetSceneDebugMode(kModes[currentIndex]);
		}
	}

	// Get aspect ratio of the original render texture (G-Buffer)
	float aspect = 16.0f / 9.0f;
	auto colorBuffer = renderManager->GetColorBuffer();
	if (colorBuffer && colorBuffer->Resource) {
		D3D12_RESOURCE_DESC desc = colorBuffer->Resource->GetDesc();
		if (desc.Height > 0) {
			aspect = static_cast<float>(desc.Width) / static_cast<float>(desc.Height);
		}
	}

	ImVec2 availSize = ImGui::GetContentRegionAvail();
	if (availSize.x > 0.0f && availSize.y > 0.0f) {
		// Calculate draw size maintaining the aspect ratio
		ImVec2 drawSize;
		float windowAspect = availSize.x / availSize.y;
		if (windowAspect > aspect) {
			drawSize.y = availSize.y;
			drawSize.x = availSize.y * aspect;
		} else {
			drawSize.x = availSize.x;
			drawSize.y = availSize.x / aspect;
		}

		// Ensure width and height are at least 1
		UINT targetWidth = static_cast<UINT>(drawSize.x);
		UINT targetHeight = static_cast<UINT>(drawSize.y);
		if (targetWidth < 1) targetWidth = 1;
		if (targetHeight < 1) targetHeight = 1;

		// Check window size change and resize render target
		D3D12_RESOURCE_DESC desc = sceneViewTarget->Resource->GetDesc();
		if (targetWidth != desc.Width || targetHeight != desc.Height) {
			renderManager->ResizeTarget(EngineCore::Render::RenderManager::RENDER_TARGET_TYPE::SCENE_VIEW, 
				targetWidth, targetHeight);
			
			// Refresh target pointer after resize
			sceneViewTarget = renderManager->GetSceneViewTarget();
		}

		// Centering the image in the available region
		ImVec2 cursorPos = ImGui::GetCursorPos();
		cursorPos.x += (availSize.x - drawSize.x) * 0.5f;
		cursorPos.y += (availSize.y - drawSize.y) * 0.5f;
		ImGui::SetCursorPos(cursorPos);

		// Render the target texture to ImGui window
		ImGui::Image((ImTextureID)sceneViewTarget->SRVHandle.ptr, drawSize);

		const ImVec2 imageMin = ImGui::GetItemRectMin();
		const ImVec2 imageSize = ImGui::GetItemRectSize();
		const bool isImageHovered = ImGui::IsItemHovered();
		const bool isCameraControlling = EngineCore::General::EditorCameraController::IsControlling();

		auto* editorApp = Editor::EditorApp::GetInstance();
		auto* objectManager = EngineCore::Manager::ObjectManager::GetInstance();
		EngineCore::General::Camera* editorCamera = editorApp ? editorApp->FindEditorCamera() : nullptr;

		if (!isCameraControlling) {
			std::string droppedAssetPath;
			Editor::DragDrop::AssetKind matchedKind = Editor::DragDrop::AssetKind::Unknown;
			if (Editor::DragDrop::AcceptAssetDropAny(
					{
						Editor::DragDrop::AssetKind::Model,
						Editor::DragDrop::AssetKind::Material,
					},
					droppedAssetPath,
					matchedKind)) {
				if (matchedKind == Editor::DragDrop::AssetKind::Model) {
					const Vector3 spawnPos = ComputeModelDropPosition(
						imageMin,
						imageSize,
						ImGui::GetMousePos(),
						editorCamera);
					Editor::AssetActions::SpawnModelGameObject(droppedAssetPath, spawnPos);
				} else if (matchedKind == Editor::DragDrop::AssetKind::Material) {
					EngineCore::General::GameObject* targetObject =
						objectManager ? objectManager->GetSelectedObject() : nullptr;
					if (targetObject) {
						Editor::AssetActions::ApplyMaterialToObject(*targetObject, droppedAssetPath);
					} else {
						EngineCore::Log::Write(
							EngineCore::Log::Level::Info,
							"Cannot apply material in Scene View: no GameObject is selected.");
					}
				}
			}
		}

		if (isImageHovered &&
			(ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsMouseClicked(ImGuiMouseButton_Right))) {
			ImGui::SetWindowFocus();
		}

		const bool canAcceptShortcut =
			(ImGui::IsWindowFocused() || isImageHovered) &&
			!isCameraControlling &&
			!ImGui::GetIO().WantTextInput &&
			!ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
		m_GizmoController.HandleShortcuts(canAcceptShortcut);

		const std::optional<std::uint64_t> editorCameraID =
			editorApp ? editorApp->GetEditorCameraID() : std::nullopt;
		EngineCore::General::GameObject* selectedObject =
			objectManager ? objectManager->GetSelectedObject() : nullptr;

		m_GizmoController.DrawGizmo(
			imageMin,
			imageSize,
			editorCamera,
			selectedObject,
			editorCameraID,
			isCameraControlling);

		// 画像の上で右ボタンを押したときだけ、エディタカメラの操作を始める（離すまで続く）
		// ギズモ操作中の右クリックはカメラ操作へ遷移させない
		if (!m_GizmoController.IsUsing() && isImageHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
			EngineCore::General::EditorCameraController::BeginControl();
		}
	}
}
