#pragma once

#include <string>

#include "Engine/Source/Render/Material.h"
#include "Engine/Source/Utility/VectorClass.h"

namespace EngineCore::General {
    class GameObject;
    class MeshFilter;
}

namespace Editor::AssetActions {

    // Recompiles and applies the shader to the material, marks the material dirty when the shader
    // path actually changed, and refreshes cached materials using the same shader.
    // Keeps previous PSO/values on failure.
    bool ApplyShaderToMaterial(
        EngineCore::Render::Material& material,
        const std::string& shaderPath,
        EngineCore::Render::RenderPassType passType = EngineCore::Render::RenderPassType::DeferredOpaque,
        EngineCore::Render::CullMode cullMode = EngineCore::Render::CullMode::Back);

    // Loads a model into MeshFilter and detects success/failure by comparing VertexData before/after.
    bool LoadModelIntoMeshFilter(EngineCore::General::MeshFilter& meshFilter, const std::string& modelPath);

    // Creates a new GameObject at position with MeshFilter + MeshRenderer and loads the model.
    // Removes the temporary object on load failure without selecting or marking the scene dirty.
    EngineCore::General::GameObject* SpawnModelGameObject(const std::string& modelPath, const Vector3& position);

    // Attaches a registered Lua script class (by filename stem) to obj if not already attached.
    bool AttachLuaScriptToObject(EngineCore::General::GameObject& obj, const std::string& scriptPath);

    // Applies a model to obj (adding MeshFilter and MeshRenderer if missing) and marks dirty on success.
    bool ApplyModelToObject(EngineCore::General::GameObject& obj, const std::string& modelPath);

    // Applies a material asset (.mat.yaml) to obj's existing MeshRenderer (no implicit component addition)
    // and marks the scene dirty on success.
    bool ApplyMaterialToObject(EngineCore::General::GameObject& obj, const std::string& materialPath);

    // Applies a shader to obj's assigned editable material asset and marks the material dirty (not the scene).
    bool ApplyShaderToObject(EngineCore::General::GameObject& obj, const std::string& shaderPath);

    // Applies a base color texture to obj's assigned editable material asset and marks the material dirty (not the scene).
    bool ApplyTextureToObject(EngineCore::General::GameObject& obj, const std::string& texturePath);

} // namespace Editor::AssetActions
