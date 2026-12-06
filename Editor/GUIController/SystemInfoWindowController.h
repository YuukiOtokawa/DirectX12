#pragma once
#include "DefaultWindowController.h"

namespace GUIController::Window {

	class SystemInfoWindowController : public DefaultWindowController {
	public:
		SystemInfoWindowController() {
			m_WindowName = "System Info";
		}

		void Draw() override;
	};

}
