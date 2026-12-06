#include "SceneViewWindowController.h"
#include "Render/RenderManager.h"
#include "ThirdParty/ImGui/Code/imgui.h"
#include "Editor/Component/EditorCameraController.h"
#include "Editor/EditorApp.h"
#include "Engine/Source/Manager/ObjectManager.h"

using namespace GUIController::Window;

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

		auto* editorApp = Editor::EditorApp::GetInstance();
		auto* objectManager = EngineCore::Manager::ObjectManager::GetInstance();
		EngineCore::General::Camera* editorCamera = editorApp ? editorApp->FindEditorCamera() : nullptr;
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
