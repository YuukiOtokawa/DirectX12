#include "MeshAsset.h"

#include <filesystem>

#include "Engine/Source/Render/RenderManager.h"
#include "Engine/Source/Utility/BinaryStream.h"
#include "Engine/Source/Utility/Log.h"
#include "Engine/Source/Utility/ResourcePath.h"
#include "Engine/Source/Utility/VertexData.h"

namespace EngineCore::Asset {

	namespace {
		constexpr uint32_t kMeshMagic = 0x48534D41; // ファイル先頭のバイト列が "AMSH" になる
		constexpr uint32_t kMeshVersion = 1;

		MeshImporter s_Importer = nullptr;

		std::filesystem::path PathFromUtf8(const std::string& utf8) {
			return std::filesystem::path(reinterpret_cast<const char8_t*>(utf8.c_str()));
		}

		std::string PathToUtf8(const std::filesystem::path& path) {
			const auto u8 = path.generic_u8string();
			return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
		}

		bool HasExtension(const std::string& path, const char* extension) {
			const std::string ext = PathToUtf8(PathFromUtf8(path).extension());
			return _stricmp(ext.c_str(), extension) == 0;
		}
	}

	bool SaveMeshAsset(const std::string& filePath, const MeshAsset& mesh) {
		std::ofstream out(PathFromUtf8(filePath), std::ios::binary);
		if (!out) return false;

		BinaryStream::WriteHeader(out, kMeshMagic, kMeshVersion);
		BinaryStream::Write(out, static_cast<uint32_t>(mesh.topology));
		BinaryStream::WriteArray(out, mesh.vertices);
		BinaryStream::WriteArray(out, mesh.indices);
		BinaryStream::Write(out, static_cast<uint32_t>(mesh.textures.size()));
		for (const auto& texture : mesh.textures)
			BinaryStream::Write(out, texture);

		return static_cast<bool>(out);
	}

	bool LoadMeshAsset(const std::string& filePath, MeshAsset& mesh) {
		std::ifstream in(PathFromUtf8(filePath), std::ios::binary);
		if (!in || !BinaryStream::ReadHeader(in, kMeshMagic, kMeshVersion)) return false;

		uint32_t topology = 0, textureNum = 0;
		if (!BinaryStream::Read(in, topology)) return false;
		mesh.topology = static_cast<Render::PrimitiveTopology>(topology);
		if (!BinaryStream::ReadArray(in, mesh.vertices)) return false;
		if (!BinaryStream::ReadArray(in, mesh.indices)) return false;
		if (!BinaryStream::Read(in, textureNum)) return false;
		mesh.textures.resize(textureNum);
		for (auto& texture : mesh.textures) {
			if (!BinaryStream::Read(in, texture)) return false;
		}
		return true;
	}

	void SetMeshImporter(MeshImporter importer) {
		s_Importer = importer;
	}

	VertexData* LoadMesh(const std::string& filePath) {
		MeshAsset mesh;
		bool loaded = false;
		// 壊れた .meshbin は要素数が巨大になり、確保で例外が出ることがある。インポーターの例外も同じく読み込み失敗として扱う
		try {
			if (HasExtension(filePath, ".meshbin")) {
				loaded = LoadMeshAsset(filePath, mesh);
			}
			else if (ResourcePath::GetLayout() == ResourcePath::Layout::Distribution) {
				loaded = LoadMeshAsset(ResourcePath::MeshBin(filePath), mesh);
			}
			else if (s_Importer) {
				loaded = s_Importer(filePath, mesh);
			}
		}
		catch (const std::exception& error) {
			Log::Write(Log::Level::Error, "Failed to load mesh: " + filePath + " (" + error.what() + ")");
			return nullptr;
		}

		if (!loaded) {
			Log::Write(Log::Level::Error, "Failed to load mesh: " + filePath);
			return nullptr;
		}
		if (mesh.vertices.empty()) {
			Log::Write(Log::Level::Error, "Failed to load mesh (no vertices): " + filePath);
			return nullptr;
		}

		auto vertexData = new VertexData(filePath.c_str(), mesh.vertices, mesh.indices);
		vertexData->SetPrimitiveTopology(mesh.topology);

		const std::filesystem::path dir = PathFromUtf8(filePath).parent_path();
		std::vector<std::unique_ptr<Render::Types::TEXTURE>> textures;
		for (const auto& name : mesh.textures) {
			const std::string texturePath = PathToUtf8(dir / PathFromUtf8(name));
			auto texture = Render::RenderManager::GetInstance()->LoadTexture(texturePath.c_str());
			if (texture)
				textures.push_back(std::move(texture));
		}
		vertexData->SetTextures(std::move(textures));

		return vertexData;
	}
}
