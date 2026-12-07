#pragma once

#include <memory>
#include <string>

#include "DefaultWindowController.h"

namespace EngineCore::Render {
	class Material;
}

namespace GUIController::Window {
	class InspectorWindowController :
		public DefaultWindowController {
		std::string m_LoadedAssetPath;
		std::shared_ptr<EngineCore::Render::Material> m_LoadedMaterial;
		bool m_AssetLoadFailed = false;

	public:
		InspectorWindowController() {
			m_WindowName = "Inspector Window";
		}
		void Draw() override;
		void ClearCachedMaterial();
	};

}

