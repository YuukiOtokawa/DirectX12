#pragma once

#include <cstdint>
#include <optional>

struct ImVec2;

namespace EngineCore::General {
    class Camera;
    class GameObject;
}

namespace GUIController::Window {

    class SceneGizmoController {
    public:
        enum class GizmoOperation {
            Translate,
            Rotate,
            Scale,
        };

        enum class GizmoMode {
            Local,
            World,
        };

        void DrawToolbar();
        void HandleShortcuts(bool canAcceptShortcut);
        void DrawGizmo(
            const ImVec2& imageMin,
            const ImVec2& imageSize,
            EngineCore::General::Camera* editorCamera,
            EngineCore::General::GameObject* selectedObject,
            const std::optional<std::uint64_t>& editorCameraID,
            bool isCameraControlling);

        bool IsUsing() const { return m_IsUsing; }
        bool IsOver() const { return m_IsOver; }

    private:
        GizmoOperation m_Operation = GizmoOperation::Translate;
        GizmoMode m_Mode = GizmoMode::Local;
        bool m_SnapEnabled = false;
        float m_TranslateSnap = 0.5f;
        float m_RotateSnapDegrees = 15.0f;
        float m_ScaleSnap = 0.1f;

        bool m_IsUsing = false;
        bool m_IsOver = false;
    };

}
