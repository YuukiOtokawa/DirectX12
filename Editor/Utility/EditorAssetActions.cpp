#include "Editor/Utility/EditorAssetActions.h"

#include <filesystem>
#include <memory>

#include "Editor/Utility/FileOperations.h"
#include "Engine/Source/Asset/MaterialAsset.h"
#include "Engine/Source/Component/Polygon/MeshFilter.h"
#include "Engine/Source/Component/Polygon/MeshRenderer.h"
#include "Engine/Source/Component/Transform/Transform.h"
#include "Engine/Source/GameObject/GameObject.h"
#include "Engine/Source/Manager/ComponentFactory.h"
#include "Engine/Source/Manager/ObjectManager.h"
#include "Engine/Source/Render/Material.h"
#include "Engine/Source/Render/RenderManager.h"
#include "Engine/Source/Scene/SceneManager.h"
#include "Engine/Source/Script/ScriptComponent.h"
#include "Engine/Source/Script/ScriptSystem.h"
#include "Engine/Source/Utility/Log.h"
#include "Engine/Source/Utility/ResourcePath.h"
#include "Engine/Source/Utility/VertexData.h"

namespace Editor::AssetActions {

    namespace {

        void MarkSceneDirty() {
            if (auto* sceneMgr = EngineCore::Scene::SceneManager::GetInstance()) {
                sceneMgr->MarkDirty();
            }
        }

        std::string GetMaterialDisplayName(const EngineCore::Render::Material& material) {
            const std::string& assetPath = material.GetAssetPath();
            if (!assetPath.empty()) {
                const std::string fileName =
                    Editor::FileOperations::PathToUtf8(Editor::FileOperations::PathFromUtf8(assetPath).filename());
                if (!fileName.empty()) {
                    return fileName;
                }
                return assetPath;
            }
            return material.GetName().empty() ? std::string("(Material)") : material.GetName();
        }

        std::string NormalizeShaderPathForCompare(const std::string& path) {
            if (path.empty()) {
                return {};
            }
            std::string rel = EngineCore::ResourcePath::ToRelativeShaderPath(path);
            if (rel.empty()) {
                rel = path;
            }
            std::string normalized =
                Editor::FileOperations::PathToUtf8(Editor::FileOperations::PathFromUtf8(rel).lexically_normal());
            for (char& c : normalized) {
                if (c == '\\') {
                    c = '/';
                } else if (c >= 'A' && c <= 'Z') {
                    c = static_cast<char>(c - 'A' + 'a');
                }
            }
            return normalized;
        }

    } // namespace

    bool ApplyShaderToMaterial(
        EngineCore::Render::Material& material,
        const std::string& shaderPath,
        EngineCore::Render::RenderPassType passType,
        EngineCore::Render::CullMode cullMode) {
        if (shaderPath.empty()) {
            return false;
        }
        if (material.IsReadOnly()) {
            EngineCore::Log::Write(EngineCore::Log::Level::Warning,
                                   "Cannot modify shader on a read-only material.");
            return false;
        }

        auto* renderManager = EngineCore::Render::RenderManager::GetInstance();
        if (!renderManager) {
            return false;
        }

        if (!renderManager->ReloadPipeline(shaderPath, passType, cullMode)) {
            return false;
        }

        const bool shaderChanged =
            NormalizeShaderPathForCompare(material.GetShaderFilePath()) !=
            NormalizeShaderPathForCompare(shaderPath);

        material.SetShaderFile(shaderPath);
        if (shaderChanged) {
            material.MarkDirty();
        }
        EngineCore::Asset::RefreshMaterialsUsingShader(shaderPath);
        return true;
    }

    bool LoadModelIntoMeshFilter(EngineCore::General::MeshFilter& meshFilter, const std::string& modelPath) {
        if (modelPath.empty()) {
            return false;
        }

        const VertexData* prevData = meshFilter.GetVertexData();
        const std::string prevPath = prevData ? prevData->GetFilePath() : std::string();

        meshFilter.LoadModel(modelPath);

        const VertexData* curData = meshFilter.GetVertexData();
        if (!curData) {
            return false;
        }

        return (curData != prevData) || (curData->GetFilePath() != prevPath);
    }

    EngineCore::General::GameObject* SpawnModelGameObject(const std::string& modelPath, const Vector3& position) {
        if (modelPath.empty()) {
            return nullptr;
        }

        auto* objectManager = EngineCore::Manager::ObjectManager::GetInstance();
        if (!objectManager) {
            return nullptr;
        }

        auto* obj = objectManager->CreateObject();
        if (!obj) {
            return nullptr;
        }

        const std::filesystem::path path = Editor::FileOperations::PathFromUtf8(modelPath);
        const std::string stem = Editor::FileOperations::PathToUtf8(path.stem());
        if (!stem.empty()) {
            obj->SetName(stem);
        }

        auto* transform = obj->GetComponent<EngineCore::General::Transform>();
        if (!transform) {
            transform = obj->AddComponent<EngineCore::General::Transform>();
        }
        if (transform) {
            transform->SetPosition(position);
        }

        auto* meshFilter = obj->AddComponent<EngineCore::General::MeshFilter>();
        obj->AddComponent<EngineCore::General::MeshRenderer>();

        if (!meshFilter || !LoadModelIntoMeshFilter(*meshFilter, modelPath) ||
            meshFilter->GetVertexData() == nullptr) {
            objectManager->RequestRemoveObject(obj->GetID());
            EngineCore::Log::Write(EngineCore::Log::Level::Warning,
                                   "Failed to load model for new GameObject: " + modelPath);
            return nullptr;
        }

        objectManager->SelectObject(obj);
        MarkSceneDirty();
        return obj;
    }

    bool AttachLuaScriptToObject(EngineCore::General::GameObject& obj, const std::string& scriptPath) {
        if (scriptPath.empty()) {
            return false;
        }

        const std::filesystem::path path = Editor::FileOperations::PathFromUtf8(scriptPath);
        const std::string className = Editor::FileOperations::PathToUtf8(path.stem());
        if (className.empty()) {
            return false;
        }

        auto* scriptSystem = EngineCore::Script::ScriptSystem::GetInstance();
        if (!scriptSystem || !scriptSystem->HasClass(className)) {
            EngineCore::Log::Write(EngineCore::Log::Level::Warning,
                                   "Script class '" + className +
                                       "' is not registered (ensure it is in Assets/Scripts and compiles cleanly).");
            return false;
        }

        for (const auto& existing : obj.GetComponents()) {
            if (const auto* scriptComp =
                    dynamic_cast<const EngineCore::Script::ScriptComponent*>(existing.get())) {
                if (scriptComp->GetScriptClassName() == className) {
                    EngineCore::Log::Write(EngineCore::Log::Level::Warning,
                                           "Script '" + className + "' is already attached to '" + obj.GetName() +
                                               "'.");
                    return false;
                }
            }
        }

        auto* factory = EngineCore::Manager::ComponentFactory::GetInstance();
        if (!factory) {
            return false;
        }

        auto comp = factory->CreateComponent(className);
        if (!comp) {
            EngineCore::Log::Write(EngineCore::Log::Level::Warning,
                                   "Failed to create ScriptComponent for class '" + className + "'.");
            return false;
        }

        obj.AddComponent(std::move(comp));
        MarkSceneDirty();
        return true;
    }

    bool ApplyModelToObject(EngineCore::General::GameObject& obj, const std::string& modelPath) {
        if (modelPath.empty()) {
            return false;
        }

        auto* meshFilter = obj.GetComponent<EngineCore::General::MeshFilter>();
        if (!meshFilter) {
            auto newFilter = std::make_unique<EngineCore::General::MeshFilter>();
            if (!LoadModelIntoMeshFilter(*newFilter, modelPath)) {
                return false;
            }
            if (!obj.GetComponent<EngineCore::General::Transform>()) {
                obj.AddComponent<EngineCore::General::Transform>();
            }
            obj.AddComponent(std::move(newFilter));
            if (!obj.GetComponent<EngineCore::General::MeshRenderer>()) {
                obj.AddComponent<EngineCore::General::MeshRenderer>();
            }
            MarkSceneDirty();
            return true;
        }

        if (!LoadModelIntoMeshFilter(*meshFilter, modelPath)) {
            return false;
        }

        MarkSceneDirty();
        return true;
    }

    bool ApplyMaterialToObject(EngineCore::General::GameObject& obj, const std::string& materialPath) {
        if (materialPath.empty()) {
            return false;
        }

        auto* renderer = obj.GetComponent<EngineCore::General::MeshRenderer>();
        if (!renderer) {
            EngineCore::Log::Write(EngineCore::Log::Level::Info,
                                   "Cannot apply material to '" + obj.GetName() +
                                       "': MeshRenderer component not found.");
            return false;
        }

        if (!renderer->SetMaterialPath(materialPath)) {
            return false;
        }

        MarkSceneDirty();
        return true;
    }

    bool ApplyShaderToObject(EngineCore::General::GameObject& obj, const std::string& shaderPath) {
        if (shaderPath.empty()) {
            return false;
        }

        auto* renderer = obj.GetComponent<EngineCore::General::MeshRenderer>();
        if (!renderer) {
            EngineCore::Log::Write(EngineCore::Log::Level::Info,
                                   "Cannot apply shader to '" + obj.GetName() +
                                       "': MeshRenderer component not found.");
            return false;
        }

        auto material = renderer->GetMaterial();
        if (!material || material->IsReadOnly()) {
            EngineCore::Log::Write(EngineCore::Log::Level::Warning,
                                   "Cannot apply shader to '" + obj.GetName() +
                                       "': assign an editable Material asset first.");
            return false;
        }

        if (!ApplyShaderToMaterial(
                *material,
                shaderPath,
                renderer->GetRenderPassType(),
                renderer->GetCullMode())) {
            return false;
        }

        EngineCore::Log::Write(EngineCore::Log::Level::Info,
                               "Updated shared material '" + GetMaterialDisplayName(*material) +
                                   "' (changes apply to all objects using it).");
        return true;
    }

    bool ApplyTextureToObject(EngineCore::General::GameObject& obj, const std::string& texturePath) {
        if (texturePath.empty()) {
            return false;
        }

        auto* renderer = obj.GetComponent<EngineCore::General::MeshRenderer>();
        if (!renderer) {
            EngineCore::Log::Write(EngineCore::Log::Level::Info,
                                   "Cannot apply texture to '" + obj.GetName() +
                                       "': MeshRenderer component not found.");
            return false;
        }

        auto material = renderer->GetMaterial();
        if (!material || material->IsReadOnly()) {
            EngineCore::Log::Write(EngineCore::Log::Level::Warning,
                                   "Cannot apply texture to '" + obj.GetName() +
                                       "': assign an editable Material asset first.");
            return false;
        }

        auto* renderManager = EngineCore::Render::RenderManager::GetInstance();
        if (!renderManager) {
            return false;
        }

        std::shared_ptr<EngineCore::Render::Types::TEXTURE> texture =
            renderManager->LoadTexture(texturePath.c_str());
        if (!texture) {
            return false;
        }

        material->SetTextureBaseColor(std::move(texture));
        material->MarkDirty();
        EngineCore::Log::Write(EngineCore::Log::Level::Info,
                               "Updated shared material '" + GetMaterialDisplayName(*material) +
                                   "' (changes apply to all objects using it).");
        return true;
    }

} // namespace Editor::AssetActions
