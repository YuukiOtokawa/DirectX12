#pragma once

#include "Engine/Source/Manager/Main.h"
#include <cstdint>
#include <vector>

namespace EngineCore::Render {

	class GpuProfiler
	{
	public:
		static constexpr uint32_t kMaxScopesPerFrame = 64;
		static constexpr uint32_t kQueriesPerFrame = kMaxScopesPerFrame * 2; // 128
		static constexpr uint32_t kBackBufferCount = 2;
		static constexpr uint32_t kTotalQueryCount = kQueriesPerFrame * kBackBufferCount; // 256

		~GpuProfiler();

		bool Init(ID3D12Device* device, ID3D12CommandQueue* commandQueue);
		void Shutdown();

		bool IsInitialized() const { return m_Initialized; }

		void BeginFrame(ID3D12GraphicsCommandList* cmdList, UINT rtIndex, uint64_t frameIndex);
		void BeginScope(ID3D12GraphicsCommandList* cmdList, const char* name);
		void EndScope(ID3D12GraphicsCommandList* cmdList);
		void EndFrame(ID3D12GraphicsCommandList* cmdList);
		void CollectResults(UINT rtIndex);
		void InvalidateAllSlots();

	private:
		struct PendingScope {
			const char* name = "";
			uint32_t startQuery = 0;
			uint32_t endQuery = 0;
			uint16_t depth = 0;
			int16_t parentIndex = -1;
		};

		struct ActiveScope {
			int32_t pendingIndex = -1; // -1 when scope limit was exceeded (marker-only)
		};

		struct FrameSlot {
			bool valid = false;
			uint64_t frameIndex = 0;
			uint32_t queryCount = 0;
			std::vector<PendingScope> scopes;
		};

		ComPtr<ID3D12QueryHeap> m_QueryHeap;
		ComPtr<ID3D12Resource> m_ReadbackBuffer;
		UINT64* m_MappedReadback = nullptr;
		UINT64 m_GpuFrequency = 0;

		bool m_Initialized = false;
		bool m_RecordingFrame = false;
		bool m_WarnedScopeLimit = false;
		UINT m_CurrentSlotIndex = 0;

		FrameSlot m_Slots[kBackBufferCount]{};
		std::vector<ActiveScope> m_ActiveStack;
	};

}
