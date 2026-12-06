#pragma once

#include <vector>
#include <memory>
#include <type_traits>
#include <utility>

#include "ImGuiWindowController.h"

namespace GUIController::Window {

			class WindowManager {
				std::vector<std::shared_ptr<Gui::ImGuiWindowController>> m_Windows;

			public:
				template<class T, class... Args>
				T* NewWindow(Args&&... args);

				template<class T>
				T* FindWindow() const;

				void Initialize();
				void Draw();
				void DrawWindows();
				void Finalize();
			};


			template<class T, class... Args>
			inline T* WindowManager::NewWindow(Args&&... args) {
				static_assert(std::is_base_of<Gui::ImGuiWindowController, T>::value,
					"T must derive from GUIController::Gui::ImGuiWindowController");

				auto newWindow = std::make_shared<T>(std::forward<Args>(args)...);
				m_Windows.push_back(newWindow);
				return newWindow.get();
			}

			template<class T>
			inline T* WindowManager::FindWindow() const {
				for (const auto& window : m_Windows) {
					if (auto* casted = dynamic_cast<T*>(window.get())) {
						return casted;
					}
				}
				return nullptr;
			}

}

namespace GUIController {
	namespace EngineWindow {
		namespace ImGuiControl = ::GUIController::Gui;
		namespace WindowManager = ::GUIController::Window;
	}
}

