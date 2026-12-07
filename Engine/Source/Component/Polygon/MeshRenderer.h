#pragma once
#include "Engine/Public/EngineAPI.h"
#include "Renderer.h"
#include "Engine/Source/Render/Material.h"
#include <DirectXMath.h>
#include <memory>
#include <string>
#include <utility>

namespace EngineCore::General {

	class ENGINE_API MeshRenderer : public Renderer {
		std::shared_ptr<EngineCore::Render::Material> m_Material;

		EngineCore::Render::RenderPassType m_RenderPassType = EngineCore::Render::RenderPassType::DeferredOpaque;
		EngineCore::Render::CullMode m_CullMode = EngineCore::Render::CullMode::Back;

		// シャドウマップに深度を書き込むか（スカイドーム等、影を落とさない物はfalse）
		bool m_CastShadows = true;

		REGISTER_COMPONENT(MeshRenderer)
	protected:
		// bindMaterial=false is valid only for consecutive draws of this same material/pass.
		void DrawMesh(const DirectX::XMMATRIX& world, bool bindMaterial = true);

	public:
		MeshRenderer() = default;
		~MeshRenderer() override = default;

		void Draw() override;

		void SetMaterial(std::shared_ptr<EngineCore::Render::Material> material) { m_Material = std::move(material); }
		// 空文字なら未設定（nullptr）にして true、非空なら MaterialAsset を読み込み成功時のみ差し替えて成否を返す（失敗時は既存を維持）
		bool SetMaterialPath(const std::string& filePath);

		// 未設定時は nullptr を返す
		std::shared_ptr<EngineCore::Render::Material> GetMaterial() const { return m_Material; }
		// 未設定時は読み取り専用の組み込みデフォルトマテリアルを返す
		std::shared_ptr<EngineCore::Render::Material> GetEffectiveMaterial() const;

		EngineCore::Render::RenderPassType GetRenderPassType() const { return m_RenderPassType; }
		void SetRenderPassType(EngineCore::Render::RenderPassType type) { m_RenderPassType = type; }

		EngineCore::Render::CullMode GetCullMode() const { return m_CullMode; }
		void SetCullMode(EngineCore::Render::CullMode mode) { m_CullMode = mode; }

		void SetCastShadows(bool castShadows) { m_CastShadows = castShadows; }
		bool GetCastShadows() const { return m_CastShadows; }
	};

}
