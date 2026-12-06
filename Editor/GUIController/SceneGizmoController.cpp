#include "SceneGizmoController.h"

#include "ThirdParty/ImGui/Code/imgui.h"
#include "ThirdParty/ImGuizmo/ImGuizmo.h"

#include "Engine/Source/Component/Camera/Camera.h"
#include "Engine/Source/Component/Transform/Transform.h"
#include "Engine/Source/GameObject/GameObject.h"
#include "Engine/Source/Input/Input.h"
#include "Engine/Source/Scene/SceneManager.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <DirectXMath.h>

#include <algorithm>
#include <cmath>

namespace GUIController::Window {
    namespace {
        constexpr float kMinScaleMagnitude = 1e-4f;
        constexpr float kGimbalLockCosThreshold = 1e-5f;

        bool IsFiniteFloat3(const DirectX::XMFLOAT3& v) {
            return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
        }

        bool IsFiniteMatrix(const DirectX::XMFLOAT4X4& m) {
            for (int r = 0; r < 4; ++r) {
                for (int c = 0; c < 4; ++c) {
                    if (!std::isfinite(m.m[r][c])) {
                        return false;
                    }
                }
            }
            return true;
        }

        float SanitizeScaleComponent(float value) {
            if (!std::isfinite(value)) {
                return 1.0f;
            }
            if (std::fabs(value) < kMinScaleMagnitude) {
                return (value < 0.0f) ? -kMinScaleMagnitude : kMinScaleMagnitude;
            }
            return value;
        }

        // MeshRenderer 等と同じ XMMatrixRotationRollPitchYaw(pitch, yaw, roll)（Rz * Rx * Ry）に対応するオイラー角（ラジアン）を逆算する
        Vector3 ExtractRollPitchYawFromRotationMatrix(const DirectX::XMFLOAT4X4& r) {
            const float sinPitch = std::clamp(-r.m[2][1], -1.0f, 1.0f);
            const float pitch = std::asin(sinPitch);
            const float cosPitch = std::cos(pitch);

            float yaw = 0.0f;
            float roll = 0.0f;
            if (std::fabs(cosPitch) > kGimbalLockCosThreshold) {
                yaw = std::atan2(r.m[2][0], r.m[2][2]);
                roll = std::atan2(r.m[0][1], r.m[1][1]);
            } else {
                roll = 0.0f;
                yaw = std::atan2(-r.m[0][2], r.m[0][0]);
            }
            return Vector3(pitch, yaw, roll);
        }

        ImGuizmo::OPERATION ToImGuizmoOperation(SceneGizmoController::GizmoOperation op) {
            switch (op) {
            case SceneGizmoController::GizmoOperation::Translate:
                return ImGuizmo::TRANSLATE;
            case SceneGizmoController::GizmoOperation::Rotate:
                return ImGuizmo::ROTATE;
            case SceneGizmoController::GizmoOperation::Scale:
                return ImGuizmo::SCALE;
            }
            return ImGuizmo::TRANSLATE;
        }

        bool DrawOperationButton(const char* label, bool selected) {
            if (selected) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
            }
            const bool clicked = ImGui::Button(label);
            if (selected) {
                ImGui::PopStyleColor();
            }
            return clicked;
        }
    }

    void SceneGizmoController::DrawToolbar() {
        ImGui::PushID("SceneGizmoToolbar");

        if (DrawOperationButton("Move (W)", m_Operation == GizmoOperation::Translate)) {
            m_Operation = GizmoOperation::Translate;
        }
        ImGui::SameLine();
        if (DrawOperationButton("Rotate (E)", m_Operation == GizmoOperation::Rotate)) {
            m_Operation = GizmoOperation::Rotate;
        }
        ImGui::SameLine();
        if (DrawOperationButton("Scale (R)", m_Operation == GizmoOperation::Scale)) {
            m_Operation = GizmoOperation::Scale;
        }

        ImGui::SameLine();
        ImGui::TextDisabled("|");
        ImGui::SameLine();

        const bool isScale = (m_Operation == GizmoOperation::Scale);
        if (isScale) {
            ImGui::BeginDisabled();
        }
        const char* modeLabel = (isScale || m_Mode == GizmoMode::Local) ? "Local (X)" : "World (X)";
        if (ImGui::Button(modeLabel)) {
            m_Mode = (m_Mode == GizmoMode::Local) ? GizmoMode::World : GizmoMode::Local;
        }
        if (isScale) {
            ImGui::EndDisabled();
        }

        ImGui::SameLine();
        ImGui::TextDisabled("|");
        ImGui::SameLine();

        ImGui::Checkbox("Snap (Ctrl)", &m_SnapEnabled);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(55.0f);
        switch (m_Operation) {
        case GizmoOperation::Translate:
            ImGui::DragFloat("##SnapStep", &m_TranslateSnap, 0.05f, 0.01f, 100.0f, "%.2f");
            break;
        case GizmoOperation::Rotate:
            ImGui::DragFloat("##SnapStep", &m_RotateSnapDegrees, 1.0f, 1.0f, 180.0f, "%.0f deg");
            break;
        case GizmoOperation::Scale:
            ImGui::DragFloat("##SnapStep", &m_ScaleSnap, 0.01f, 0.01f, 10.0f, "%.2f");
            break;
        }

        ImGui::PopID();
    }

    void SceneGizmoController::HandleShortcuts(bool canAcceptShortcut) {
        if (!canAcceptShortcut || m_IsUsing) {
            return;
        }
        if (EngineCore::Input::Device::GetKey(VK_CONTROL) ||
            EngineCore::Input::Device::GetKey(VK_MENU)) {
            return;
        }

        if (EngineCore::Input::Device::GetKeyDown('W')) {
            m_Operation = GizmoOperation::Translate;
        } else if (EngineCore::Input::Device::GetKeyDown('E')) {
            m_Operation = GizmoOperation::Rotate;
        } else if (EngineCore::Input::Device::GetKeyDown('R')) {
            m_Operation = GizmoOperation::Scale;
        } else if (EngineCore::Input::Device::GetKeyDown('X')) {
            m_Mode = (m_Mode == GizmoMode::Local) ? GizmoMode::World : GizmoMode::Local;
        }
    }

    void SceneGizmoController::DrawGizmo(
        const ImVec2& imageMin,
        const ImVec2& imageSize,
        EngineCore::General::Camera* editorCamera,
        EngineCore::General::GameObject* selectedObject,
        const std::optional<std::uint64_t>& editorCameraID,
        bool isCameraControlling) {
        m_IsUsing = false;
        m_IsOver = false;

        if (!editorCamera || !selectedObject || !selectedObject->IsActive()) {
            return;
        }
        if (editorCameraID && selectedObject->GetID() == *editorCameraID) {
            return;
        }
        if (imageSize.x < 1.0f || imageSize.y < 1.0f) {
            return;
        }

        auto* transform = selectedObject->GetComponent<EngineCore::General::Transform>();
        if (!transform) {
            return;
        }

        // DirectXMath の XMFLOAT4X4 格納は ImGuizmo の matrix_t（第4行/index 12..14 が平行移動）と一致するため転置しない
        DirectX::XMFLOAT4X4 viewF{};
        DirectX::XMFLOAT4X4 projF{};
        DirectX::XMStoreFloat4x4(&viewF, editorCamera->GetViewMatrix());
        DirectX::XMStoreFloat4x4(&projF, editorCamera->GetProjectionMatrix());
        if (!IsFiniteMatrix(viewF) || !IsFiniteMatrix(projF)) {
            return;
        }

        const Vector3 pos = transform->GetPosition();
        const Vector3 rot = transform->GetRotation();
        const Vector3 scale = transform->GetScale();
        const DirectX::XMMATRIX worldMatrix =
            DirectX::XMMatrixScaling(
                SanitizeScaleComponent(scale.x),
                SanitizeScaleComponent(scale.y),
                SanitizeScaleComponent(scale.z)) *
            DirectX::XMMatrixRotationRollPitchYaw(rot.x, rot.y, rot.z) *
            DirectX::XMMatrixTranslation(pos.x, pos.y, pos.z);

        DirectX::XMFLOAT4X4 worldF{};
        DirectX::XMStoreFloat4x4(&worldF, worldMatrix);
        if (!IsFiniteMatrix(worldF)) {
            return;
        }

        ImGuizmo::SetOrthographic(false);
        ImGuizmo::SetDrawlist(ImGui::GetWindowDrawList());
        ImGuizmo::SetRect(imageMin.x, imageMin.y, imageSize.x, imageSize.y);
        ImGuizmo::Enable(!isCameraControlling);

        const ImGuizmo::OPERATION operation = ToImGuizmoOperation(m_Operation);
        const ImGuizmo::MODE mode =
            (m_Operation == GizmoOperation::Scale || m_Mode == GizmoMode::Local)
                ? ImGuizmo::LOCAL
                : ImGuizmo::WORLD;

        float snapValues[3] = { 0.0f, 0.0f, 0.0f };
        const float* snapPtr = nullptr;
        const bool useSnap = m_SnapEnabled || EngineCore::Input::Device::GetKey(VK_CONTROL);
        if (useSnap) {
            float step = 0.0f;
            switch (m_Operation) {
            case GizmoOperation::Translate:
                step = m_TranslateSnap;
                break;
            case GizmoOperation::Rotate:
                step = m_RotateSnapDegrees;
                break;
            case GizmoOperation::Scale:
                step = m_ScaleSnap;
                break;
            }
            if (step > 0.0f && std::isfinite(step)) {
                snapValues[0] = step;
                snapValues[1] = step;
                snapValues[2] = step;
                snapPtr = snapValues;
            }
        }

        const bool manipulated = ImGuizmo::Manipulate(
            &viewF.m[0][0],
            &projF.m[0][0],
            operation,
            mode,
            &worldF.m[0][0],
            nullptr,
            snapPtr);

        m_IsUsing = ImGuizmo::IsUsing();
        m_IsOver = ImGuizmo::IsOver();

        if (!manipulated || isCameraControlling || !IsFiniteMatrix(worldF)) {
            return;
        }

        const DirectX::XMMATRIX newWorld = DirectX::XMLoadFloat4x4(&worldF);
        DirectX::XMVECTOR outScaleVec{};
        DirectX::XMVECTOR outRotQuat{};
        DirectX::XMVECTOR outTransVec{};
        if (!DirectX::XMMatrixDecompose(&outScaleVec, &outRotQuat, &outTransVec, newWorld)) {
            return;
        }

        if (m_Operation == GizmoOperation::Translate) {
            DirectX::XMFLOAT3 newPos{};
            DirectX::XMStoreFloat3(&newPos, outTransVec);
            if (IsFiniteFloat3(newPos)) {
                transform->SetPosition(Vector3(newPos.x, newPos.y, newPos.z));
                if (auto* sm = EngineCore::Scene::SceneManager::GetInstance()) {
                    sm->MarkDirty();
                }
            }
        } else if (m_Operation == GizmoOperation::Rotate) {
            DirectX::XMFLOAT4X4 rotMatF{};
            DirectX::XMStoreFloat4x4(&rotMatF, DirectX::XMMatrixRotationQuaternion(outRotQuat));
            if (IsFiniteMatrix(rotMatF)) {
                const Vector3 newRot = ExtractRollPitchYawFromRotationMatrix(rotMatF);
                if (std::isfinite(newRot.x) && std::isfinite(newRot.y) && std::isfinite(newRot.z)) {
                    transform->SetRotation(newRot);
                    if (auto* sm = EngineCore::Scene::SceneManager::GetInstance()) {
                        sm->MarkDirty();
                    }
                }
            }
        } else if (m_Operation == GizmoOperation::Scale) {
            DirectX::XMFLOAT3 newScale{};
            DirectX::XMStoreFloat3(&newScale, outScaleVec);
            if (IsFiniteFloat3(newScale)) {
                transform->SetScale(Vector3(
                    SanitizeScaleComponent(newScale.x),
                    SanitizeScaleComponent(newScale.y),
                    SanitizeScaleComponent(newScale.z)));
                if (auto* sm = EngineCore::Scene::SceneManager::GetInstance()) {
                    sm->MarkDirty();
                }
            }
        }
    }
}
