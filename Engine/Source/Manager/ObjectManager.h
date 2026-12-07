#pragma once

#include <vector>
#include <memory>
#include <string>

#include "Engine/Source/Utility/ObjectIDManipulator.h"

#include "Engine/Source/GameObject/GameObject.h"
#include "Engine/Public/EngineAPI.h"

namespace EngineCore::General {
	class GameObject;
}

namespace EngineCore::Manager {
	using namespace General;

	class ENGINE_API ObjectManager {
	public:
		struct GameObjectEntry {
			std::unique_ptr<General::GameObject> object;
			uint32_t generation;

		};

	private:

		static ObjectManager* m_Instance;

		std::vector<GameObjectEntry> m_Objects;
		std::vector<Index> m_FreeEntries;
		std::vector<uint64_t> m_PendingRemoveIDs;

		General::GameObject* m_SelectedObject = nullptr;

	public:
		ObjectManager() = default;
		ObjectManager(const ObjectManager&) = delete;
		ObjectManager& operator=(const ObjectManager&) = delete;
		
		// 定義は .cpp に置く（モジュールをまたいでも実体が1つになるように）
		static ObjectManager* GetInstance();

		General::GameObject* CreateObject();

		void AddObject(std::unique_ptr<General::GameObject> object);

		void RemoveObject(const uint64_t id);

		// 描画コマンド記録中でも安全に呼べる削除要求。実際の破棄はFlushRemovedObjectsで行う
		void RequestRemoveObject(const uint64_t id);
		void FlushRemovedObjects();
		// シーン切替用：IsPersistent() == true のオブジェクトを残して他を一括破棄する（GPU 完了待ち込み）
		void ClearSceneObjects();
		// エンジン終了用：永続オブジェクトを含め全オブジェクトを確実に解放する（GPU 完了待ち込み）
		void ClearAllObjects();

		bool IsValid(const uint64_t id) const;
		// ID（ハンドル）からオブジェクトを引く。破棄済み・不正な ID なら nullptr
		General::GameObject* FindObject(const uint64_t id) const;

		const std::vector<GameObjectEntry>& GetObjects() const {
			return m_Objects;
		}

		bool CheckObjectExists(const std::string& name, const General::GameObject* exclude = nullptr) const;

		void SelectObject(General::GameObject* object) {
			m_SelectedObject = object;
		}

		General::GameObject* GetSelectedObject() const {
			return m_SelectedObject;
		}

		void UpdateObjects();
		// 指定 ID のオブジェクトのみ Update する（Pause 中の EditorCamera 更新用）
		void UpdateObjectByID(uint64_t id);
		// UpdateObjects の後に呼ぶ。全オブジェクトの LateUpdate
		void LateUpdateObjects();
		void DrawObjects();
	};

}
