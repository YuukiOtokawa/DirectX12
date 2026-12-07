#include "ObjectManager.h"

#include <algorithm>

#include "Object.h"
#include "GameObject/GameObject.h"
#include "Engine/Source/Component/Component.h"
#include "Engine/Source/Render/RenderSystem.h"
#include "Engine/Source/Render/RenderManager.h"

EngineCore::Manager::ObjectManager* EngineCore::Manager::ObjectManager::m_Instance;

EngineCore::Manager::ObjectManager* EngineCore::Manager::ObjectManager::GetInstance() {
	if (!m_Instance) {
		m_Instance = new ObjectManager();
	}
	return m_Instance;
}

namespace EngineCore::Manager {
	using namespace General;

	GameObject* ObjectManager::CreateObject() {
		std::unique_ptr<General::GameObject> object = std::make_unique<General::GameObject>();
		auto raw = object.get();
		AddObject(std::move(object));
		return raw;
	}

	void ObjectManager::AddObject(std::unique_ptr<General::GameObject> object) {
		if (!object) {
			return;
		}

		object->SetName(object->GetName());

		Index i;
		Generation generation;
		if (!m_FreeEntries.empty()) {
			i = m_FreeEntries.back();
			m_FreeEntries.pop_back();
			generation = m_Objects[i].generation; // 解放時に進めた世代を引き継ぐ
			m_Objects[i].object = std::move(object);
		}
		else {
			i = static_cast<Index>(m_Objects.size());
			generation = 0;
			m_Objects.push_back(GameObjectEntry{std::move(object), generation});
		}

		// index と generation からハンドル(ID)を生成して紐付ける
		m_Objects[i].object->SetID(CreateID(i, generation));
	}

	void ObjectManager::RemoveObject(const uint64_t id) {
		// 世代も確認し、解放済みスロットを再利用した別オブジェクトを消さないようにする
		if (!IsValid(id)) {
			return;
		}
		auto index = GetIndex(id);

		// 破棄の直前に各コンポーネントへ知らせる（Lua の OnDestroy。この時点ではまだ GameObject は有効）
		// 通知の中でオブジェクトやコンポーネントが作られると配列が伸びるので、添字で回して後から m_Objects を引き直す
		{
			General::GameObject* object = m_Objects[index].object.get();
			const size_t count = object->GetComponents().size();
			for (size_t i = 0; i < count; ++i) {
				if (auto* component = object->GetComponents()[i].get()) {
					component->OnBeforeDestroy();
				}
			}
		}

		if (m_SelectedObject == m_Objects[index].object.get()) {
			m_SelectedObject = nullptr;
		}
		m_Objects[index].object.reset();
		m_Objects[index].generation++;
		m_FreeEntries.push_back(index);
	}

	void ObjectManager::RequestRemoveObject(const uint64_t id) {
		if (IsValid(id)) {
			m_PendingRemoveIDs.push_back(id);
		}
	}

	void ObjectManager::FlushRemovedObjects() {
		if (m_PendingRemoveIDs.empty()) {
			return;
		}
		// 実行中のコマンドが頂点バッファ等を参照しているため、GPU完了を待ってから破棄する
		auto renderManager = EngineCore::Render::RenderManager::GetInstance();
		if (renderManager) {
			renderManager->WaitGPU();
		}
		// 破棄の通知（Lua の OnDestroy）の中で新しく削除が要求されることがあるので、取り出してから回す
		// その場合の削除は次のフレームで行う
		std::vector<uint64_t> ids;
		ids.swap(m_PendingRemoveIDs);
		for (auto id : ids) {
			RemoveObject(id);
		}
	}

	void ObjectManager::ClearSceneObjects() {
		// まず破棄対象の ID を集める（OnBeforeDestroy 中に新規生成された非永続オブジェクトも漏れないようループする）
		std::vector<uint64_t> toRemove;
		for (const auto& entry : m_Objects) {
			if (entry.object && !entry.object->IsPersistent()) {
				toRemove.push_back(entry.object->GetID());
			}
		}

		// 削除予約のうち非永続のものを先に消しておく
		m_PendingRemoveIDs.erase(
			std::remove_if(m_PendingRemoveIDs.begin(), m_PendingRemoveIDs.end(), [this](uint64_t id) {
				auto* obj = FindObject(id);
				return !obj || !obj->IsPersistent();
			}),
			m_PendingRemoveIDs.end());

		if (toRemove.empty()) {
			return;
		}

		// GPU が頂点バッファやテクスチャを参照し終えるのを待ってから破棄する
		if (auto* renderManager = EngineCore::Render::RenderManager::GetInstance()) {
			renderManager->WaitGPU();
		}

		// OnBeforeDestroy の中で新たに作られた非永続オブジェクトも RemoveObject でライフサイクルを揃えて破棄する
		// 無限生成ループを防ぐため上限回数を設ける
		constexpr int kMaxPassCount = 8;
		for (int pass = 0; pass < kMaxPassCount; ++pass) {
			for (uint64_t id : toRemove) {
				RemoveObject(id);
			}
			toRemove.clear();
			for (const auto& entry : m_Objects) {
				if (entry.object && !entry.object->IsPersistent()) {
					toRemove.push_back(entry.object->GetID());
				}
			}
			if (toRemove.empty()) {
				break;
			}
		}

		// 上限を超えても残っている場合のみ強制解放する
		for (size_t i = 0; i < m_Objects.size(); ++i) {
			if (m_Objects[i].object && !m_Objects[i].object->IsPersistent()) {
				if (m_SelectedObject == m_Objects[i].object.get()) {
					m_SelectedObject = nullptr;
				}
				m_Objects[i].object.reset();
				m_Objects[i].generation++;
				m_FreeEntries.push_back(static_cast<Index>(i));
			}
		}
	}

	void ObjectManager::ClearAllObjects() {
		m_PendingRemoveIDs.clear();

		std::vector<uint64_t> toRemove;
		for (const auto& entry : m_Objects) {
			if (entry.object) {
				toRemove.push_back(entry.object->GetID());
			}
		}

		if (toRemove.empty()) {
			m_SelectedObject = nullptr;
			return;
		}

		if (auto* renderManager = EngineCore::Render::RenderManager::GetInstance()) {
			renderManager->WaitGPU();
		}

		// まず通常ライフサイクル（OnBeforeDestroy 含む）で破棄を試みる
		constexpr int kMaxPassCount = 8;
		for (int pass = 0; pass < kMaxPassCount; ++pass) {
			for (uint64_t id : toRemove) {
				RemoveObject(id);
			}
			toRemove.clear();
			for (const auto& entry : m_Objects) {
				if (entry.object) {
					toRemove.push_back(entry.object->GetID());
				}
			}
			if (toRemove.empty()) {
				break;
			}
		}

		// 上限を超えても残っているオブジェクト（永続含む）をすべて強制解放する
		for (size_t i = 0; i < m_Objects.size(); ++i) {
			if (m_Objects[i].object) {
				m_Objects[i].object.reset();
				m_Objects[i].generation++;
				m_FreeEntries.push_back(static_cast<Index>(i));
			}
		}
		m_PendingRemoveIDs.clear();
		m_SelectedObject = nullptr;
	}

	General::GameObject* ObjectManager::FindObject(const uint64_t id) const {
		if (!IsValid(id)) {
			return nullptr;
		}
		return m_Objects[GetIndex(id)].object.get();
	}

	bool ObjectManager::IsValid(const uint64_t id) const {
		auto index = GetIndex(id);
		if (index >= m_Objects.size() || !m_Objects[index].object) {
			return false;
		}
		if (m_Objects[index].generation != GetGeneration(id)) {
			return false;
		}
		return true;
	}

	bool ObjectManager::CheckObjectExists(const std::string& name, const General::GameObject* exclude) const {
		for (const auto& object : m_Objects) {
			if (object.object && object.object.get() != exclude && object.object->GetName() == name) {
				return true;
			}
		}
		return false;
	}

	void ObjectManager::UpdateObjects() {
		// Update の中（Lua など）で CreateObject されると m_Objects が伸びて参照が無効になるので、添字で回す
		// 途中で作られたオブジェクトは次のフレームから Update する
		const size_t count = m_Objects.size();
		for (size_t i = 0; i < count; ++i) {
			if (General::GameObject* object = m_Objects[i].object.get()) {
				object->ExecUpdate();
			}
		}
	}

	void ObjectManager::UpdateObjectByID(uint64_t id) {
		if (General::GameObject* object = FindObject(id)) {
			object->ExecUpdate();
		}
	}

	void ObjectManager::LateUpdateObjects() {
		// UpdateObjects と同じく添字で回す。このフレームに作られたオブジェクトのコンポーネントは
		// まだ Start していないので、GameObject::LateUpdate が飛ばす
		const size_t count = m_Objects.size();
		for (size_t i = 0; i < count; ++i) {
			if (General::GameObject* object = m_Objects[i].object.get()) {
				object->ExecLateUpdate();
			}
		}
	}

	void ObjectManager::DrawObjects() {
		if (m_Objects.empty()) {
			return;
		}
		EngineCore::RenderSystem::RenderSystem::GetInstance()->Render(m_Objects);
	}

}
