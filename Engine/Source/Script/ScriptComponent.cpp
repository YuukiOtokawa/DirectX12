#include "ScriptComponent.h"

#include "Engine/Source/Script/ScriptSystem.h"
#include "Engine/Source/Utility/FrameTime.h"

namespace EngineCore::Script {

	ScriptComponent::ScriptComponent(const std::string& className)
		: m_ScriptClassName(className) {}

	ScriptComponent::~ScriptComponent() {
		// エンジンの終了後（ScriptSystem が先に消えた後）は何もしない
		if (ScriptSystem* system = ScriptSystem::GetInstance(); system && m_Handle != 0) {
			system->DestroyInstance(m_Handle);
		}
	}

	void ScriptComponent::OnAttach() {
		if (ScriptSystem* system = ScriptSystem::GetInstance()) {
			m_Handle = system->CreateInstance(m_ScriptClassName, GetOwner());
		}
	}

	void ScriptComponent::Update() {
		ScriptSystem* system = ScriptSystem::GetInstance();
		if (!system || m_Handle == 0 || !system->IsRunning()) {
			return;
		}
		if (!m_LuaStarted) {
			m_LuaStarted = true;
			system->CallStart(m_Handle);
		}
		system->CallUpdate(m_Handle, EngineCore::Time::GetDeltaTime());
	}

	void ScriptComponent::LateUpdate() {
		ScriptSystem* system = ScriptSystem::GetInstance();
		if (!system || m_Handle == 0 || !system->IsRunning() || !m_LuaStarted) {
			return;
		}
		system->CallLateUpdate(m_Handle, EngineCore::Time::GetDeltaTime());
	}

	void ScriptComponent::OnBeforeDestroy() {
		if (ScriptSystem* system = ScriptSystem::GetInstance(); system && m_Handle != 0) {
			system->CallOnDestroy(m_Handle);
		}
	}
}
