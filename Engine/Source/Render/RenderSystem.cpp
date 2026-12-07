#include "RenderSystem.h"
#include "Engine/Source/Component/Component.h"
#include "Engine/Source/Component/Polygon/MeshRenderer.h"
#include "RenderManager.h"
#include <algorithm>

namespace EngineCore::RenderSystem {

	RenderSystem* RenderSystem::m_Instance = nullptr;

	RenderSystem* RenderSystem::GetInstance() {
		if (!m_Instance) {
			m_Instance = new RenderSystem();
		}
		return m_Instance;
	}

	void RenderSystem::Render(const std::vector<EngineCore::Manager::ObjectManager::GameObjectEntry>& objects) {
		if (objects.empty()) {
			return;
		}

		// 1. Gather and sort components into Deferred Opaque and Forward passes
		std::vector<EngineCore::General::Component*> deferredOpaqueComponents;
		std::vector<EngineCore::General::Component*> forwardComponents;
		std::vector<EngineCore::General::Component*> forwardOpaqueComponents;
		std::vector<EngineCore::General::Component*> forwardTransparentComponents;

		for (const auto& entry : objects) {
			if (entry.object && entry.object->IsActive()) {
				for (const auto& component : entry.object->GetComponents()) {
					if (component) {
						auto* meshRenderer = dynamic_cast<EngineCore::General::MeshRenderer*>(component.get());
						if (!meshRenderer) {
                            deferredOpaqueComponents.push_back(component.get());
							continue; // Skip non-mesh components
						}

						if (auto mat = meshRenderer->GetMaterial(); mat.GetRenderPassType() == EngineCore::Render::RenderPassType::ForwardOpaque) {
							forwardOpaqueComponents.push_back(component.get());
						} else if (mat.GetRenderPassType() == EngineCore::Render::RenderPassType::ForwardTransparent) {
							forwardTransparentComponents.push_back(component.get());
						} else {
							deferredOpaqueComponents.push_back(component.get());
						}
					}
				}
			}
		}

		// 2. Sort components globally by DrawOrder within each pass
		auto sortByDrawOrder = [](EngineCore::General::Component* a, EngineCore::General::Component* b) {
			return static_cast<int>(a->GetDrawOrder()) < static_cast<int>(b->GetDrawOrder());
		};
		std::sort(deferredOpaqueComponents.begin(), deferredOpaqueComponents.end(), sortByDrawOrder);
		std::sort(forwardOpaqueComponents.begin(), forwardOpaqueComponents.end(), sortByDrawOrder);
		std::sort(forwardTransparentComponents.begin(), forwardTransparentComponents.end(), sortByDrawOrder);

		auto* renderManager = EngineCore::Render::RenderManager::GetInstance();

		// 3. Draw Deferred Opaque pass (G-Buffer targets are already bound by DrawBegin)
		for (auto* component : deferredOpaqueComponents) {
			component->Draw();
		}

		if (renderManager && !renderManager->IsShadowPass()) {
			// 4. Resolve Deferred Lighting (composite G-Buffer to final color target)
			renderManager->ResolveDeferredLighting();

			// 5. Begin Forward Pass (bind final target RTV and original depth DSV)
			renderManager->BeginForwardOpaquePass();
		}

		// 6. Draw Forward pass (Unlit, transparents, etc.)
		for (auto* component : forwardOpaqueComponents) {
			component->Draw();
		}

		if (renderManager && !renderManager->IsShadowPass()) {
			renderManager->BeginForwardTransparentPass();
			renderManager->RenderSkyClouds();
		}

		for (auto* component : forwardTransparentComponents) {
			component->Draw();
		}

		if (renderManager && !renderManager->IsShadowPass()) {
			// Return depth to DEPTH_WRITE (must pair with BeginForwardTransparentPass)
			renderManager->EndForwardTransparentPass();
		}

		// 7. Apply Post-Process to the fully composited image (deferred + forward)
		if (renderManager && !renderManager->IsShadowPass()) {
			renderManager->ApplyBloom();
			renderManager->ApplyPostProcess();
		}
	}

}
