#include "RenderSystem.h"
#include "Engine/Source/Component/Component.h"
#include "Engine/Source/Component/Polygon/MeshRenderer.h"
#include "RenderManager.h"
#include "Engine/Source/Utility/Profiler.h"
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
		const bool isShadowPass = (renderManager && renderManager->IsShadowPass());

		if (isShadowPass) {
			PROFILE_CPU_SCOPE("ShadowPass");
			for (auto* component : deferredOpaqueComponents) {
				component->Draw();
			}
			for (auto* component : forwardOpaqueComponents) {
				component->Draw();
			}
			for (auto* component : forwardTransparentComponents) {
				component->Draw();
			}
			return;
		}

		// 3. Draw Deferred Opaque pass (G-Buffer targets are already bound by DrawBegin)
		{
			PROFILE_CPU_SCOPE("GBufferPass");
			if (renderManager) renderManager->BeginGpuScope("GBufferPass");
			for (auto* component : deferredOpaqueComponents) {
				component->Draw();
			}
			if (renderManager) renderManager->EndGpuScope();
		}

		if (renderManager) {
			// 4. Resolve Deferred Lighting (composite G-Buffer to final color target)
			{
				PROFILE_CPU_SCOPE("DeferredLighting");
				renderManager->BeginGpuScope("DeferredLighting");
				renderManager->ResolveDeferredLighting();
				renderManager->EndGpuScope();
			}
		}

		// 5-6. Draw Forward Opaque pass
		{
			PROFILE_CPU_SCOPE("ForwardOpaque");
			if (renderManager) {
				renderManager->BeginGpuScope("ForwardOpaque");
				renderManager->BeginForwardOpaquePass();
			}
			for (auto* component : forwardOpaqueComponents) {
				component->Draw();
			}
			if (renderManager) renderManager->EndGpuScope();
		}

		// 6b. Draw Forward Transparent pass
		{
			PROFILE_CPU_SCOPE("ForwardTransparent");
			if (renderManager) {
				renderManager->BeginGpuScope("ForwardTransparent");
				renderManager->BeginForwardTransparentPass();
				renderManager->RenderSkyClouds();
		}
			for (auto* component : forwardTransparentComponents) {
				component->Draw();
			}
			if (renderManager) {
				// Return depth to DEPTH_WRITE (must pair with BeginForwardTransparentPass)
				renderManager->EndForwardTransparentPass();
				renderManager->EndGpuScope();
			}
		}

		// 7. Apply Post-Process to the fully composited image (deferred + forward)
		if (renderManager) {
			{
				PROFILE_CPU_SCOPE("Bloom");
				renderManager->BeginGpuScope("Bloom");
				renderManager->ApplyBloom();
				renderManager->EndGpuScope();
			}
			{
				PROFILE_CPU_SCOPE("PostProcess");
				renderManager->BeginGpuScope("PostProcess");
				renderManager->ApplyPostProcess();
				renderManager->EndGpuScope();
			}
		}
	}

}
