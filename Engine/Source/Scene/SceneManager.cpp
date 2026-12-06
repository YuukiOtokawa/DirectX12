#include "SceneManager.h"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <Windows.h>

#include "Engine/Source/Scene/SceneSerializer.h"
#include "Engine/Source/Manager/ObjectManager.h"
#include "Engine/Source/Render/RenderManager.h"
#include "Engine/Source/Utility/Log.h"
#include "Engine/Source/Utility/ResourcePath.h"
#include "Engine/Source/Utility/WorldInitializer.h"
#include "Engine/Source/Component/Transform/Transform.h"
#include "Engine/Source/Component/PostProcessComponent.h"

namespace EngineCore::Scene {

	SceneManager* SceneManager::s_Instance = nullptr;

	namespace {
		std::filesystem::path PathFromUtf8(const std::string& utf8) {
			return std::filesystem::path(reinterpret_cast<const char8_t*>(utf8.c_str()));
		}

		bool ReadTextFile(const std::string& filePath, std::string& outContent, std::string* outError) {
			std::ifstream ifs(PathFromUtf8(filePath), std::ios::in | std::ios::binary);
			if (!ifs.is_open()) {
				if (outError) {
					*outError = "Failed to open scene file: " + filePath;
				}
				return false;
			}
			std::ostringstream oss;
			oss << ifs.rdbuf();
			outContent = oss.str();
			return true;
		}

		// 一時ファイルに書き出してから置換することで、書き込み途中の異常終了による破損を防ぐ
		bool WriteTextFile(const std::string& filePath, const std::string& content, std::string* outError) {
			std::error_code ec;
			const std::filesystem::path targetPath = PathFromUtf8(filePath);
			if (targetPath.has_parent_path()) {
				std::filesystem::create_directories(targetPath.parent_path(), ec);
			}
			const std::filesystem::path tempPath = PathFromUtf8(filePath + ".tmp");
			{
				std::ofstream ofs(tempPath, std::ios::out | std::ios::binary | std::ios::trunc);
				if (!ofs.is_open()) {
					if (outError) {
						*outError = "Failed to open temporary scene file for write: " + filePath;
					}
					return false;
				}
				ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
				ofs.flush();
				if (!ofs.good()) {
					if (outError) {
						*outError = "Failed while writing scene file: " + filePath;
					}
					ofs.close();
					std::filesystem::remove(tempPath, ec);
					return false;
				}
			}

			if (!MoveFileExW(tempPath.c_str(), targetPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
				if (outError) {
					*outError = "Failed to replace scene file: " + filePath;
				}
				std::filesystem::remove(tempPath, ec);
				return false;
			}
			return true;
		}
	}

	SceneManager::SceneManager(Manager::ObjectManager* objectManager)
		: m_ObjectManager(objectManager)
	{
		s_Instance = this;
	}

	SceneManager::~SceneManager() {
		if (s_Instance == this) {
			s_Instance = nullptr;
		}
	}

	void SceneManager::SetCurrentScenePath(const std::string& filePath) {
		m_CurrentScenePath = filePath;
		m_CurrentSceneName = ResourcePath::ExtractSceneName(filePath);
	}

	bool SceneManager::SaveScene(const std::string& filePath, std::string* outError) {
		if (!m_ObjectManager || filePath.empty()) {
			if (outError) *outError = "SaveScene: invalid argument.";
			return false;
		}

		const std::string sceneName = ResourcePath::ExtractSceneName(filePath);
		const std::string yamlText = SceneSerializer::SerializeToYaml(*m_ObjectManager, sceneName);

		std::string error;
		if (!WriteTextFile(filePath, yamlText, &error)) {
			Log::Write(Log::Level::Error, "[Scene] " + error);
			if (outError) *outError = error;
			return false;
		}

		SetCurrentScenePath(filePath);
		ClearDirty();
		Log::Write(Log::Level::Info, "[Scene] Saved scene: " + filePath);
		return true;
	}

	bool SceneManager::SaveCurrentScene(std::string* outError) {
		if (m_CurrentScenePath.empty()) {
			if (outError) *outError = "No current scene path is set.";
			return false;
		}
		return SaveScene(m_CurrentScenePath, outError);
	}

	bool SceneManager::LoadSceneImmediate(const std::string& sceneNameOrPath, std::string* outError) {
		if (!m_ObjectManager || sceneNameOrPath.empty()) {
			if (outError) *outError = "LoadSceneImmediate: invalid argument.";
			return false;
		}

		const std::string resolvedPath = ResourcePath::ResolveScenePath(sceneNameOrPath);
		std::string yamlText;
		std::string error;
		if (!ReadTextFile(resolvedPath, yamlText, &error)) {
			Log::Write(Log::Level::Error, "[Scene] " + error);
			if (outError) *outError = error;
			return false;
		}

		if (!SceneSerializer::ValidateYaml(yamlText, &error)) {
			Log::Write(Log::Level::Error, "[Scene] " + error);
			if (outError) *outError = error;
			return false;
		}

		// 万一デシリアライズに失敗したとき用のロールバック退避
		const std::string rollbackYaml = SceneSerializer::SerializeToYaml(*m_ObjectManager, m_CurrentSceneName);

		// 既存シーンの破棄（GPU 完了待ち込み）とポストプロセス状態のクリア
		m_ObjectManager->ClearSceneObjects();
		// OnDestroy 内で新たな loadScene が積まれていた場合は破棄する
		m_PendingSceneLoad.reset();
		if (auto* renderManager = Render::RenderManager::GetInstance()) {
			renderManager->ClearPostProcessPasses();
		}

		std::string parsedName;
		if (!SceneSerializer::DeserializeFromYaml(yamlText, *m_ObjectManager, &parsedName, &error)) {
			Log::Write(Log::Level::Error, "[Scene] " + error + " (rolling back to previous scene)");
			m_ObjectManager->ClearSceneObjects();
			if (auto* renderManager = Render::RenderManager::GetInstance()) {
				renderManager->ClearPostProcessPasses();
			}
			SceneSerializer::DeserializeFromYaml(rollbackYaml, *m_ObjectManager, nullptr, nullptr);
			if (outError) *outError = error;
			return false;
		}

		SetCurrentScenePath(resolvedPath);
		if (!parsedName.empty()) {
			m_CurrentSceneName = parsedName;
		}
		ClearDirty();
		Log::Write(Log::Level::Info, "[Scene] Loaded scene: " + resolvedPath);
		return true;
	}

	void SceneManager::RequestLoadScene(const std::string& sceneNameOrPath) {
		if (sceneNameOrPath.empty()) {
			Log::Write(Log::Level::Warning, "[Scene] RequestLoadScene called with empty name.");
			return;
		}
		m_PendingSceneLoad = sceneNameOrPath;
	}

	bool SceneManager::ConsumePendingSceneLoad() {
		if (!m_PendingSceneLoad) {
			return false;
		}
		std::string nextScene = std::move(*m_PendingSceneLoad);
		m_PendingSceneLoad.reset();
		return LoadSceneImmediate(nextScene);
	}

	void SceneManager::NewScene(bool createDefaultObjects) {
		if (!m_ObjectManager) return;

		m_ObjectManager->ClearSceneObjects();
		m_PendingSceneLoad.reset();
		if (auto* renderManager = Render::RenderManager::GetInstance()) {
			renderManager->ClearPostProcessPasses();
		}

		m_CurrentScenePath.clear();
		m_CurrentSceneName.clear();

		if (createDefaultObjects) {
			Utility::InitializeWorld(m_ObjectManager);
			auto* postProcessObj = m_ObjectManager->CreateObject();
			postProcessObj->SetName("PostProcessManager");
			postProcessObj->AddComponent<General::Transform>();
			postProcessObj->AddComponent<General::PostProcessComponent>();
		}

		ClearDirty();
		Log::Write(Log::Level::Info, "[Scene] Created new scene.");
	}

	std::string SceneManager::SerializeToString() const {
		if (!m_ObjectManager) return "";
		return SceneSerializer::SerializeToYaml(*m_ObjectManager, m_CurrentSceneName);
	}

	bool SceneManager::DeserializeFromString(const std::string& yamlText, std::string* outError) {
		if (!m_ObjectManager) {
			if (outError) *outError = "DeserializeFromString: ObjectManager is null.";
			return false;
		}

		std::string error;
		if (!SceneSerializer::ValidateYaml(yamlText, &error)) {
			Log::Write(Log::Level::Error, "[Scene] " + error);
			if (outError) *outError = error;
			return false;
		}

		m_ObjectManager->ClearSceneObjects();
		m_PendingSceneLoad.reset();
		if (auto* renderManager = Render::RenderManager::GetInstance()) {
			renderManager->ClearPostProcessPasses();
		}

		if (!SceneSerializer::DeserializeFromYaml(yamlText, *m_ObjectManager, nullptr, &error)) {
			Log::Write(Log::Level::Error, "[Scene] " + error);
			if (outError) *outError = error;
			return false;
		}
		return true;
	}

}
