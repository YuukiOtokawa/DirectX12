#pragma once
#include "DefaultWindowController.h"
#include "SceneGizmoController.h"

namespace GUIController::Window {
	class SceneViewWindowController : public DefaultWindowController {
		SceneGizmoController m_GizmoController;

	public:
		SceneViewWindowController() {
			m_WindowName = "Scene View";
		}
		void Draw() override;
	};
}
