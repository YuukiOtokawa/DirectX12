#include "InspectorRegistry.h"

#include <algorithm>
#include <cfloat>
#include <climits>
#include <cstring>
#include <string>

#include "ThirdParty/ImGui/Code/imgui.h"
#include "Engine/Source/Script/ScriptComponent.h"
#include "Engine/Source/Script/ScriptSystem.h"
#include "Engine/Source/Manager/ObjectManager.h"
#include "Engine/Source/GameObject/GameObject.h"
#include "Engine/Source/Scene/SceneManager.h"
#include "Editor/Utility/EditorDragDrop.h"

// Lua のスクリプト（ScriptComponent）の Inspector。全クラス共通（仕様書「スクリプト機能」Phase 3）
// Class:Property で宣言したプロパティを、宣言順に型に合った部品で表示・編集する
// ImGui は日本語のフォントを読み込んでいないので、表示する文言は英語にする

namespace {

	using EngineCore::Script::GameObjectValue;
	using EngineCore::Script::PropertyInfo;
	using EngineCore::Script::PropertyType;
	using EngineCore::Script::PropertyValue;
	using EngineCore::Script::ScriptSystem;

	const ImVec4 ErrorColor(1.0f, 0.4f, 0.4f, 1.0f);
	const ImVec4 WarningColor(1.0f, 0.8f, 0.3f, 1.0f);

	std::string GameObjectLabel(std::uint64_t id) {
		if (id == 0) {
			return "(none)";
		}
		auto* object = EngineCore::Manager::ObjectManager::GetInstance()->FindObject(id);
		return object ? object->GetName() : std::string("(destroyed)");
	}

	// 1つのプロパティを描く。編集されたら value を書き換えて true
	bool DrawPropertyEditor(const PropertyInfo& property, PropertyValue& value) {
		const char* label = property.name.c_str();
		switch (property.type) {
		case PropertyType::Number: {
			float v = static_cast<float>(std::get<double>(value));
			bool changed;
			if (property.min && property.max) {
				changed = ImGui::SliderFloat(label, &v, static_cast<float>(*property.min), static_cast<float>(*property.max));
			}
			else {
				const float minValue = property.min ? static_cast<float>(*property.min) : -FLT_MAX;
				const float maxValue = property.max ? static_cast<float>(*property.max) : FLT_MAX;
				changed = ImGui::DragFloat(label, &v, 0.1f, minValue, maxValue);
			}
			if (changed) value = static_cast<double>(v);
			return changed;
		}
		case PropertyType::Integer: {
			int v = static_cast<int>(std::get<std::int64_t>(value));
			bool changed;
			if (property.min && property.max) {
				changed = ImGui::SliderInt(label, &v, static_cast<int>(*property.min), static_cast<int>(*property.max));
			}
			else {
				const int minValue = property.min ? static_cast<int>(*property.min) : INT_MIN;
				const int maxValue = property.max ? static_cast<int>(*property.max) : INT_MAX;
				changed = ImGui::DragInt(label, &v, 1.0f, minValue, maxValue);
			}
			if (changed) value = static_cast<std::int64_t>(v);
			return changed;
		}
		case PropertyType::Boolean: {
			bool v = std::get<bool>(value);
			if (ImGui::Checkbox(label, &v)) {
				value = v;
				return true;
			}
			return false;
		}
		case PropertyType::String: {
			char buffer[512];
			const std::string& text = std::get<std::string>(value);
			const size_t length = (std::min)(text.size(), sizeof(buffer) - 1);
			std::memcpy(buffer, text.data(), length);
			buffer[length] = '\0';
			if (ImGui::InputText(label, buffer, sizeof(buffer))) {
				value = std::string(buffer);
				return true;
			}
			return false;
		}
		case PropertyType::Vector3: {
			Vector3 v = std::get<Vector3>(value);
			if (ImGui::DragFloat3(label, &v.x, 0.1f)) {
				value = v;
				return true;
			}
			return false;
		}
		case PropertyType::GameObject: {
			const std::uint64_t current = std::get<GameObjectValue>(value).id;
			bool changed = false;
			if (ImGui::BeginCombo(label, GameObjectLabel(current).c_str())) {
				if (ImGui::Selectable("(none)", current == 0)) {
					value = GameObjectValue{};
					changed = true;
				}
				for (const auto& entry : EngineCore::Manager::ObjectManager::GetInstance()->GetObjects()) {
					if (!entry.object) {
						continue;
					}
					const std::uint64_t id = entry.object->GetID();
					ImGui::PushID(static_cast<int>(id & 0xFFFFFFFF));
					if (ImGui::Selectable(entry.object->GetName().c_str(), id == current)) {
						value = GameObjectValue{ id };
						changed = true;
					}
					ImGui::PopID();
				}
				ImGui::EndCombo();
			}
			std::uint64_t droppedId = 0;
			if (Editor::DragDrop::AcceptGameObjectDrop(droppedId, { Editor::DragDrop::AssetKind::LuaScript })) {
				if (auto* objMgr = EngineCore::Manager::ObjectManager::GetInstance();
					objMgr && objMgr->FindObject(droppedId) != nullptr) {
					value = GameObjectValue{ droppedId };
					changed = true;
				}
			}
			return changed;
		}
		}
		return false;
	}

	void DrawScriptComponent(EngineCore::General::Component& component) {
		auto& script = static_cast<EngineCore::Script::ScriptComponent&>(component);
		ScriptSystem* system = ScriptSystem::GetInstance();
		if (!system) {
			return;
		}

		const ScriptSystem::InstanceHandle handle = script.GetInstanceHandle();
		if (handle == 0) {
			ImGui::TextColored(ErrorColor, "The script instance could not be created (see the log).");
			return;
		}

		// クラスのファイルが消えた・名前が変わった。フィールドは残っていて、同じ名前のファイルが戻れば再接続する
		if (system->IsMissing(handle)) {
			ImGui::TextColored(WarningColor, "Missing Script: %s.lua", script.GetScriptClassName().c_str());
			ImGui::TextDisabled("The file was removed or renamed. Values are kept until the file comes back.");
			return;
		}

		ImGui::PushID(&component);

		// 実行時エラーで停止しているとき
		if (system->IsFaulted(handle)) {
			ImGui::TextColored(ErrorColor, "Stopped by an error:");
			ImGui::PushTextWrapPos(0.0f);
			ImGui::TextUnformatted(system->GetFaultMessage(handle).c_str());
			ImGui::PopTextWrapPos();
			if (ImGui::Button("Resume")) {
				system->Resume(handle);
			}
			ImGui::Separator();
		}

		const auto properties = system->GetProperties(script.GetScriptClassName());
		if (properties.empty()) {
			ImGui::TextDisabled("No properties");
		}
		for (const auto& property : properties) {
			ImGui::PushID(property.name.c_str());

			PropertyValue value;
			if (!system->GetProperty(handle, property, value)) {
				// スクリプトが宣言と違う型の値を入れたとき。実行時には止めず、ここで知らせる
				ImGui::TextUnformatted(property.name.c_str());
				ImGui::SameLine();
				ImGui::TextColored(WarningColor, "(value has the wrong type)");
				ImGui::SameLine();
				if (ImGui::SmallButton("Reset")) {
					system->ResetProperty(handle, property);
					if (auto* sceneMgr = EngineCore::Scene::SceneManager::GetInstance()) {
						sceneMgr->MarkDirty();
					}
				}
			}
			else if (DrawPropertyEditor(property, value)) {
				system->SetProperty(handle, property, value);
				if (auto* sceneMgr = EngineCore::Scene::SceneManager::GetInstance()) {
					sceneMgr->MarkDirty();
				}
			}

			if (!property.tooltip.empty() && ImGui::IsItemHovered()) {
				ImGui::SetTooltip("%s", property.tooltip.c_str());
			}

			ImGui::PopID();
		}

		ImGui::PopID();
	}
}

REGISTER_INSPECTOR(ScriptComponent, DrawScriptComponent)
