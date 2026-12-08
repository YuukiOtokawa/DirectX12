#include "MeshRenderer.h"
#include "MeshField.h"
#include "MeshFilter.h"
#include "Engine/Source/Asset/MaterialAsset.h"
#include "Engine/Source/Component/Transform/Transform.h"
#include "RenderManager.h"
#include "Engine/Source/GameObject/GameObject.h"
#include "Engine/Source/Utility/Frustum.h"
#include "Engine/Source/Utility/ResourcePath.h"

#include <algorithm>
#include <filesystem>
#include <vector>

using namespace EngineCore::General;
using namespace EngineCore::Render::RenderStructure;

namespace {

std::string NormalizeAbsoluteShaderPathLower(const std::string& path) {
	if (path.empty()) {
		return {};
	}
	std::error_code ec;
	std::filesystem::path fsPath(reinterpret_cast<const char8_t*>(path.c_str()));
	if (!fsPath.is_absolute()) {
		fsPath = std::filesystem::absolute(fsPath, ec);
	}
	const auto u8 = fsPath.lexically_normal().generic_u8string();
	std::string out(reinterpret_cast<const char*>(u8.data()), u8.size());
	for (char& c : out) {
		if (c >= 'A' && c <= 'Z') {
			c = static_cast<char>(c - 'A' + 'a');
		}
	}
	return out;
}

// 現在のエンジン付属の Engine/Shader/Field.hlsl と一致する場合のみ true。
// 別ツリーやプロジェクト固有の別 Field.hlsl を参照している場合は、ベイク済み AABB との
// 高さ式不整合によるカリング欠けを防ぐため false（保守マージン）にする。
bool IsFieldShaderPath(const std::string& shaderPath) {
	if (shaderPath.empty()) {
		return false;
	}
	std::string lower = shaderPath;
	for (char& c : lower) {
		if (c >= 'A' && c <= 'Z') {
			c = static_cast<char>(c - 'A' + 'a');
		} else if (c == '\\') {
			c = '/';
		}
	}
	const std::string target = "field.hlsl";
	if (lower.size() < target.size() ||
		lower.compare(lower.size() - target.size(), target.size(), target) != 0 ||
		(lower.size() != target.size() && lower[lower.size() - target.size() - 1] != '/')) {
		return false;
	}

	const std::string engineFieldPath = EngineCore::ResourcePath::Shader("Field.hlsl");
	return NormalizeAbsoluteShaderPathLower(shaderPath) == NormalizeAbsoluteShaderPathLower(engineFieldPath);
}

struct VisibleChunkDraw {
	const EngineCore::Render::Types::INDEX_BUFFER* indexBuffer = nullptr;
	unsigned int indexCount = 0;
	int baseVertexLocation = 0;
};

EngineCore::Render::RenderManager::FieldBakeParams ToFieldBakeParams(const FieldTerrainParams& p) {
	EngineCore::Render::RenderManager::FieldBakeParams out{};
	out.seed = p.seed;
	out.noiseScale = p.noiseScale;
	out.heightScale = p.heightScale;
	out.octaves = p.octaves;
	out.invertHeight = p.invertHeight;
	return out;
}

} // namespace

bool MeshRenderer::SetMaterialPath(const std::string& filePath) {
	if (filePath.empty()) {
		m_Material.reset();
		return true;
	}
	auto loaded = EngineCore::Asset::LoadMaterial(filePath);
	if (!loaded) {
		return false;
	}
	m_Material = std::move(loaded);
	return true;
}

std::shared_ptr<EngineCore::Render::Material> MeshRenderer::GetEffectiveMaterial() const {
	return m_Material ? m_Material : EngineCore::Asset::GetDefaultMaterial();
}

void MeshRenderer::Draw() {
	auto* owner = GetOwner();
	if (!owner) return;

	auto* transform = owner->GetComponent<Transform>();
	if (!transform) return;

	const auto scale = transform->GetScale();
	const auto rotation = transform->GetRotation();
	const auto position = transform->GetPosition();
	const XMMATRIX world =
		XMMatrixScaling(scale.x, scale.y, scale.z) *
		XMMatrixRotationRollPitchYaw(rotation.x, rotation.y, rotation.z) *
		XMMatrixTranslation(position.x, position.y, position.z);

	DrawMesh(world);
}

void MeshRenderer::DrawMesh(const DirectX::XMMATRIX& world, bool bindMaterial) {
	if (!GetOwner()) return;
	auto meshFilter = GetOwner()->GetComponent<MeshFilter>();
	if (!meshFilter) return;

	auto renderManager = EngineCore::Render::RenderManager::GetInstance();
	if (!renderManager) return;

	const bool isShadowPass = renderManager->IsShadowPass();

	// 影を落とさないオブジェクトはシャドウパスでは描かない
	if (isShadowPass && !m_CastShadows) return;

	auto material = GetEffectiveMaterial();
	if (!material) return;

	// MeshField チャンク描画パス（フラスタムカリング・ワールド距離 LOD・エッジステッチング）
	if (auto* meshField = dynamic_cast<MeshField*>(meshFilter)) {
		if (!meshField->HasChunks()) {
			if (!isShadowPass) {
				meshField->SetLastDrawnChunks(0);
			}
			return;
		}

		const std::string& shaderFile = material->GetShaderFilePath();
		const bool usesFieldShader = IsFieldShaderPath(shaderFile);
		const auto bakeParams = ToFieldBakeParams(meshField->GetTerrainParams());
		if (!isShadowPass) {
			meshField->SetLastUsesFieldShader(usesFieldShader);
		}
		if (usesFieldShader) {
			renderManager->EnsureFieldBaked(meshField->GetNumVertexX(), meshField->GetNumVertexY(), bakeParams);
			meshField->TryRefreshChunkHeightBounds();
		}

		const DirectX::XMMATRIX viewProj = isShadowPass
			? renderManager->GetCurrentLightViewProjection()
			: renderManager->GetCurrentViewProjection();
		const auto frustum = EngineCore::Utility::Frustum::ExtractFromViewProjection(viewProj);
		const DirectX::XMFLOAT3 cameraPos = renderManager->GetCurrentCameraPosition();
		const int minShadowLod = isShadowPass
			? (std::min)(static_cast<int>(renderManager->GetCurrentShadowCascade()) + 1, MeshField::kLodCount - 1)
			: 0;

		const auto& chunks = meshField->GetChunks();
		const int chunkCountX = meshField->GetChunkCountX();
		const int chunkCountY = meshField->GetChunkCountY();
		if (chunkCountX <= 0 || chunkCountY <= 0 ||
			chunks.size() != static_cast<size_t>(chunkCountX) * static_cast<size_t>(chunkCountY)) {
			if (!isShadowPass) {
				meshField->SetLastDrawnChunks(0);
			}
			return;
		}

		const bool enableFrustumCulling = meshField->IsFrustumCullingEnabled();
		const float fallbackMargin = meshField->GetEffectiveFallbackHeightMargin();
		std::vector<int> chunkLods(chunks.size(), 0);
		std::vector<unsigned char> chunkVisible(chunks.size(), 0);

		for (size_t idx = 0; idx < chunks.size(); ++idx) {
			const auto& chunk = chunks[idx];
			DirectX::XMFLOAT3 localMin = chunk.boundsMin;
			DirectX::XMFLOAT3 localMax = chunk.boundsMax;
			if (!usesFieldShader) {
				// エンジン付属 Field.hlsl 以外のシェーダー使用時は保守的な高さ範囲へフォールバックする
				localMin.y = -fallbackMargin;
				localMax.y = fallbackMargin;
			}

			DirectX::XMFLOAT3 worldMin{};
			DirectX::XMFLOAT3 worldMax{};
			EngineCore::Utility::TransformAABB(localMin, localMax, world, worldMin, worldMax);
			if (!enableFrustumCulling || frustum.IntersectsAABB(worldMin, worldMax)) {
				chunkVisible[idx] = 1;
			}

			if (!chunk.isStandard) {
				chunkLods[idx] = 0;
			} else {
				const float distance = EngineCore::Utility::DistancePointToAABB(cameraPos, worldMin, worldMax);
				int lod = meshField->SelectLodForDistance(distance);
				if (isShadowPass) {
					lod = (std::max)(lod, minShadowLod);
				}
				chunkLods[idx] = lod;
			}
		}

		// 隣接チャンク間の LOD 差を最大 1 に制限する（粗い側を細かい側 + 1 に引き下げ）。
		// 端数チャンクは常に LOD 0 のため、隣接する標準チャンクも自動的に LOD <= 1 へ収まり、
		// 4 辺のエッジステッチングだけでメイン・シャドウ両パスともクラックを完全に防げる。
		const size_t strideX = static_cast<size_t>(chunkCountX);
		for (int iter = 0; iter < MeshField::kLodCount; ++iter) {
			bool changed = false;
			for (int cy = 0; cy < chunkCountY; ++cy) {
				const size_t rowBase = static_cast<size_t>(cy) * strideX;
				for (int cx = 0; cx < chunkCountX; ++cx) {
					const size_t idx = rowBase + static_cast<size_t>(cx);
					if (!chunks[idx].isStandard) {
						continue;
					}
					int lod = chunkLods[idx];
					if (cy > 0) {
						lod = (std::min)(lod, chunkLods[idx - strideX] + 1);
					}
					if (cy + 1 < chunkCountY) {
						lod = (std::min)(lod, chunkLods[idx + strideX] + 1);
					}
					if (cx > 0) {
						lod = (std::min)(lod, chunkLods[idx - 1] + 1);
					}
					if (cx + 1 < chunkCountX) {
						lod = (std::min)(lod, chunkLods[idx + 1] + 1);
					}
					if (lod < chunkLods[idx]) {
						chunkLods[idx] = lod;
						changed = true;
					}
				}
			}
			if (!changed) {
				break;
			}
		}

		std::vector<VisibleChunkDraw> visibleDraws;
		visibleDraws.reserve(chunks.size());

		for (int cy = 0; cy < chunkCountY; ++cy) {
			const size_t rowBase = static_cast<size_t>(cy) * strideX;
			for (int cx = 0; cx < chunkCountX; ++cx) {
				const size_t idx = rowBase + static_cast<size_t>(cx);
				if (!chunkVisible[idx]) {
					continue;
				}

				const auto& chunk = chunks[idx];
				const int myLod = chunkLods[idx];
				unsigned int stitchMask = 0u;
				if (cy > 0 && chunkLods[idx - strideX] > myLod) {
					stitchMask |= MeshField::kStitchSouth;
				}
				if (cy + 1 < chunkCountY && chunkLods[idx + strideX] > myLod) {
					stitchMask |= MeshField::kStitchNorth;
				}
				if (cx > 0 && chunkLods[idx - 1] > myLod) {
					stitchMask |= MeshField::kStitchWest;
				}
				if (cx + 1 < chunkCountX && chunkLods[idx + 1] > myLod) {
					stitchMask |= MeshField::kStitchEast;
				}

				const EngineCore::Render::Types::INDEX_BUFFER* ib = nullptr;
				unsigned int indexCount = 0;
				if (!meshField->GetChunkIndexBuffer(chunk, myLod, stitchMask, ib, indexCount) || !ib || indexCount == 0) {
					continue;
				}

				visibleDraws.push_back(VisibleChunkDraw{ ib, indexCount, chunk.baseVertexLocation });
			}
		}

		if (visibleDraws.empty()) {
			if (!isShadowPass) {
				meshField->SetLastDrawnChunks(0);
			}
			return;
		}

		// Bind Pipeline State（コンパイル失敗時は描かない）
		if (isShadowPass) {
			ID3D12PipelineState* shadowPipeline = renderManager->GetOrCreateShadowPipeline(shaderFile);
			if (shadowPipeline) {
				renderManager->SetPipelineState(shadowPipeline);
			} else if (!renderManager->SetPipelineState("Shadow")) {
				return;
			}
		} else {
			ID3D12PipelineState* pipeline = renderManager->GetOrCreatePipeline(
				shaderFile.empty() ? EngineCore::ResourcePath::Shader("Geometry.hlsl") : shaderFile,
				m_RenderPassType, "vtx", "pix", m_CullMode);
			if (!pipeline) {
				meshField->SetLastDrawnChunks(0);
				return;
			}
			renderManager->SetPipelineState(pipeline);
		}

		// Bind Material Constant (b3)
		if (bindMaterial && material->GetBufferSize() > 0) {
			if (!renderManager->SetConstant(
					EngineCore::Render::RenderManager::CONSTANT_TYPE::SUBSET,
					material->GetBufferData(),
					static_cast<unsigned int>(material->GetBufferSize()))) {
				if (!isShadowPass) {
					meshField->SetLastDrawnChunks(0);
				}
				return;
			}
		}

		// Bind Object Constant (b2) once
		{
			OBJECT_CONSTANT objectConstant{};
			DirectX::XMStoreFloat4x4(&objectConstant.World, DirectX::XMMatrixTranspose(world));
			renderManager->SetConstant(
				EngineCore::Render::RenderManager::CONSTANT_TYPE::OBJECT,
				&objectConstant,
				sizeof(objectConstant));
		}

		// Bind BaseColor & Material Texture Table (space1) once
		if (material->GetTextureBaseColor()) {
			renderManager->SetTexture(
				EngineCore::Render::RenderManager::TEXTURE_TYPE::BASE_COLOR,
				material->GetTextureBaseColor());
		} else {
			renderManager->SetTexture(
				EngineCore::Render::RenderManager::TEXTURE_TYPE::BASE_COLOR,
				renderManager->GetWhiteTexture());
		}

		if (material->HasTextureBlock()) {
			renderManager->SetMaterialTextureTable(material->GetTextureBlock());
		} else {
			renderManager->SetMaterialTextureTable(renderManager->GetDefaultMaterialBlock());
		}

		// 個別の MeshField サイズ・地形パラメータに対応するベイク済みハイト/法線マップ (t9/t10) をバインドする
		if (usesFieldShader) {
			renderManager->BindBakedFieldTextures(meshField->GetNumVertexX(), meshField->GetNumVertexY(), bakeParams);
		}

		// Bind Shared Static Vertex Buffer & Topology once
		const auto* sharedVB = meshField->GetSharedVertexBuffer();
		if (!sharedVB) {
			if (!isShadowPass) {
				meshField->SetLastDrawnChunks(0);
			}
			return;
		}
		renderManager->SetVertexBuffer(sharedVB);

		const D3D12_PRIMITIVE_TOPOLOGY topology =
			EngineCore::Render::ToD3D12PrimitiveTopology(meshField->GetPrimitiveTopology());
		auto* commandList = renderManager->GetGraphicsCommandList();
		commandList->IASetPrimitiveTopology(topology);

		// 同一 IB (LOD) ごとにグループ化して IASetIndexBuffer の切替回数を最小化する
		std::sort(visibleDraws.begin(), visibleDraws.end(), [](const VisibleChunkDraw& a, const VisibleChunkDraw& b) {
			if (a.indexBuffer != b.indexBuffer) {
				return a.indexBuffer < b.indexBuffer;
			}
			return a.baseVertexLocation < b.baseVertexLocation;
		});

		const EngineCore::Render::Types::INDEX_BUFFER* lastBoundIB = nullptr;
		for (const auto& draw : visibleDraws) {
			if (draw.indexBuffer != lastBoundIB) {
				renderManager->SetIndexBuffer(draw.indexBuffer);
				lastBoundIB = draw.indexBuffer;
			}
			commandList->DrawIndexedInstanced(draw.indexCount, 1, 0, draw.baseVertexLocation, 0);
			renderManager->RecordDrawCall(draw.indexCount, topology);
		}

		if (!isShadowPass) {
			meshField->SetLastDrawnChunks(static_cast<int>(visibleDraws.size()));
		}
		return;
	}

	auto vertexBuffer = meshFilter->GetVertexBuffer();
	auto vertexData = meshFilter->GetVertexData();
	if (!vertexBuffer || !vertexData) return;

	// Send the caller's World Matrix.
	{
		OBJECT_CONSTANT objectConstant{};
		XMStoreFloat4x4(&objectConstant.World, XMMatrixTranspose(world));

		renderManager->SetConstant(EngineCore::Render::RenderManager::CONSTANT_TYPE::OBJECT, &objectConstant, sizeof(objectConstant));
	}

	// Bind Vertex Buffer and Topology
	renderManager->SetVertexBuffer(vertexBuffer);
	
	auto indexBuffer = meshFilter->GetIndexBuffer();
	if (indexBuffer) {
		renderManager->SetIndexBuffer(indexBuffer);
	}

	renderManager->GetGraphicsCommandList()->IASetPrimitiveTopology(EngineCore::Render::ToD3D12PrimitiveTopology(meshFilter->GetPrimitiveTopology()));

	// Bind Pipeline State
    if (renderManager->IsShadowPass()) {
        // 頂点シェーダーで形を変えるマテリアル（例: Field.hlsl の高さ）は、影用の入口で同じ形にして描く。
        // 入口が無いマテリアルは共通の Shadow.hlsl（World をそのまま使う）
        ID3D12PipelineState* shadowPipeline = renderManager->GetOrCreateShadowPipeline(material->GetShaderFilePath());
        if (shadowPipeline) {
            renderManager->SetPipelineState(shadowPipeline);
        } else if (!renderManager->SetPipelineState("Shadow")) {
            return; // シェーダーの失敗中は影を描かない
        }
    } else {
		// シェーダーファイル×パス種別×CullModeでPSOを引く（初回のみコンパイル）。未設定なら Geometry
		const std::string& shaderFile = material->GetShaderFilePath();
		ID3D12PipelineState* pipeline = renderManager->GetOrCreatePipeline(
			shaderFile.empty() ? EngineCore::ResourcePath::Shader("Geometry.hlsl") : shaderFile,
			m_RenderPassType, "vtx", "pix", m_CullMode);
		if (!pipeline) return; // コンパイル失敗中は描かない
		renderManager->SetPipelineState(pipeline);
	}

	// Reuse the material constant across consecutive branches of the same tree.
	// 大きさ0（b3 を宣言しないシェーダー）は b3 を触らない。シェーダーが b3 を読まないので、前の描画のバインドが残っていてよい
	if (bindMaterial && material->GetBufferSize() > 0) {
		// cbuffer の大きさが不正なシェーダー（Material::SetShader でログに記録済み）では描かない
		if (!renderManager->SetConstant(EngineCore::Render::RenderManager::CONSTANT_TYPE::SUBSET, material->GetBufferData(), static_cast<unsigned int>(material->GetBufferSize()))) return;
	}

	// Bind Material Textures
	if (material->GetTextureBaseColor()) {
		renderManager->SetTexture(EngineCore::Render::RenderManager::TEXTURE_TYPE::BASE_COLOR, material->GetTextureBaseColor());
	} else if (vertexData->GetTextures().empty()) {
		// テクスチャがないとき（読み込み失敗を含む）に、前のオブジェクトのテクスチャを使わない
		renderManager->SetTexture(EngineCore::Render::RenderManager::TEXTURE_TYPE::BASE_COLOR, renderManager->GetWhiteTexture());
	} else {
		for (auto& texture : vertexData->GetTextures()) {
			renderManager->SetTexture(EngineCore::Render::RenderManager::TEXTURE_TYPE::BASE_COLOR, texture.get());
		}
	}

	// マテリアルテクスチャ(space1)テーブルをバインド
	if (material->HasTextureBlock()) {
		renderManager->SetMaterialTextureTable(material->GetTextureBlock());
	} else {
		renderManager->SetMaterialTextureTable(renderManager->GetDefaultMaterialBlock());
	}

	// Issue Draw command
	const D3D12_PRIMITIVE_TOPOLOGY topology = EngineCore::Render::ToD3D12PrimitiveTopology(meshFilter->GetPrimitiveTopology());
	if (indexBuffer && !vertexData->GetIndices().empty()) {
		const UINT indexCount = static_cast<UINT>(vertexData->GetIndices().size());
		renderManager->GetGraphicsCommandList()->DrawIndexedInstanced(
			indexCount, 1, 0, 0, 0);
		renderManager->RecordDrawCall(indexCount, topology);
	} else {
		const UINT vertexCount = static_cast<UINT>(vertexData->GetVertices().size());
		renderManager->GetGraphicsCommandList()->DrawInstanced(
			vertexCount, 1, 0, 0);
		renderManager->RecordDrawCall(vertexCount, topology);
	}
}
