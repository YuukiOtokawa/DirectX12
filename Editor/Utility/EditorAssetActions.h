#pragma once

#include <string>

#include "Engine/Source/Utility/VectorClass.h"

namespace EngineCore::General {
    class GameObject;
    class MeshFilter;
}

namespace EngineCore::Render {
    class Material;
}

namespace Editor::AssetActions {

    // Recompiles and applies the shader to the material. Keeps previous PSO/values on failure.
    bool ApplyShaderToMaterial(EngineCore::Render::Material& material, const std::string& shaderPath);

    // Loads a model into MeshFilter and detects success/failure by comparing VertexData before/after.
    bool LoadModelIntoMeshFilter(EngineCore::General::MeshFilter& meshFilter, const std::string& modelPath);

    // Creates a new GameObject at position with MeshFilter + MeshRenderer and loads the model.
    // Removes the temporary object on load failure without selecting or marking the scene dirty.
    EngineCore::General::GameObject* SpawnModelGameObject(const std::string& modelPath, const Vector3& position);

    // Attaches a registered Lua script class (by filename stem) to obj if not already attached.
    bool AttachLuaScriptToObject(EngineCore::General::GameObject& obj, const std::string& scriptPath);

    // Applies a model to obj (adding MeshFilter and MeshRenderer if missing) and marks dirty on success.
    bool ApplyModelToObject(EngineCore::General::GameObject& obj, const std::string& modelPath);

    // Applies a shader to obj's existing MeshRenderer (no implicit component addition) and marks dirty on success.
    bool ApplyShaderToObject(EngineCore::General::GameObject& obj, const std::string& shaderPath);

    // Applies a base color texture to obj's existing MeshRenderer (no implicit component addition) and marks dirty on success.
    bool ApplyTextureToObject(EngineCore::General::GameObject& obj, const std::string& texturePath);

} // namespace Editor::AssetActions
