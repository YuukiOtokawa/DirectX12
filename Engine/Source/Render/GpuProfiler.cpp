#include "GpuProfiler.h"
#include "Engine/Source/Render/D3DX12.h"
#include "Engine/Source/Utility/Log.h"
#include "Engine/Source/Utility/Profiler.h"
#include <algorithm>
#include <cstring>

namespace EngineCore::Render {

	namespace {
		constexpr UINT kPixEventUnicodeVersion = 0;
	}

	GpuProfiler::~GpuProfiler()
	{
		Shutdown();
	}

	bool GpuProfiler::Init(ID3D12Device* device, ID3D12CommandQueue* commandQueue)
	{
		if (m_Initialized) {
			return true;
		}
		if (!device || !commandQueue) {
			return false;
		}

		UINT64 frequency = 0;
		HRESULT hr = commandQueue->GetTimestampFrequency(&frequency);
		if (FAILED(hr) || frequency == 0) {
			Log::Write(Log::Level::Warning, "GpuProfiler: GetTimestampFrequency failed or returned 0. GPU profiling is disabled.");
			return false;
		}
		m_GpuFrequency = frequency;

		D3D12_QUERY_HEAP_DESC heapDesc{};
		heapDesc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
		heapDesc.Count = kTotalQueryCount;
		heapDesc.NodeMask = 0;

		hr = device->CreateQueryHeap(&heapDesc, IID_PPV_ARGS(&m_QueryHeap));
		if (FAILED(hr)) {
			Log::Write(Log::Level::Warning, "GpuProfiler: CreateQueryHeap failed. GPU profiling is disabled.");
			return false;
		}
		m_QueryHeap->SetName(L"GpuProfiler_TimestampQueryHeap");

		const UINT64 bufferSize = sizeof(UINT64) * kTotalQueryCount;
		CD3DX12_HEAP_PROPERTIES heapProps(D3D12_HEAP_TYPE_READBACK);
		CD3DX12_RESOURCE_DESC bufferDesc = CD3DX12_RESOURCE_DESC::Buffer(bufferSize);

		hr = device->CreateCommittedResource(
			&heapProps,
			D3D12_HEAP_FLAG_NONE,
			&bufferDesc,
			D3D12_RESOURCE_STATE_COPY_DEST,
			nullptr,
			IID_PPV_ARGS(&m_ReadbackBuffer));
		if (FAILED(hr)) {
			Log::Write(Log::Level::Warning, "GpuProfiler: CreateCommittedResource for readback failed. GPU profiling is disabled.");
			m_QueryHeap.Reset();
			return false;
		}
		m_ReadbackBuffer->SetName(L"GpuProfiler_ReadbackBuffer");

		D3D12_RANGE readRange{ 0, 0 }; // We only read after fence wait; keep persistently mapped
		hr = m_ReadbackBuffer->Map(0, &readRange, reinterpret_cast<void**>(&m_MappedReadback));
		if (FAILED(hr) || !m_MappedReadback) {
			Log::Write(Log::Level::Warning, "GpuProfiler: Map readback buffer failed. GPU profiling is disabled.");
			m_ReadbackBuffer.Reset();
			m_QueryHeap.Reset();
			return false;
		}

		InvalidateAllSlots();
		m_WarnedScopeLimit = false;
		m_Initialized = true;
		return true;
	}

	void GpuProfiler::Shutdown()
	{
		if (m_ReadbackBuffer && m_MappedReadback) {
			D3D12_RANGE writeRange{ 0, 0 };
			m_ReadbackBuffer->Unmap(0, &writeRange);
			m_MappedReadback = nullptr;
		}
		m_ReadbackBuffer.Reset();
		m_QueryHeap.Reset();
		m_GpuFrequency = 0;
		m_Initialized = false;
		m_RecordingFrame = false;
		InvalidateAllSlots();
	}

	void GpuProfiler::InvalidateAllSlots()
	{
		for (uint32_t i = 0; i < kBackBufferCount; ++i) {
			m_Slots[i].valid = false;
			m_Slots[i].frameIndex = 0;
			m_Slots[i].queryCount = 0;
			m_Slots[i].scopes.clear();
		}
		m_ActiveStack.clear();
		m_RecordingFrame = false;
	}

	void GpuProfiler::BeginFrame(ID3D12GraphicsCommandList* cmdList, UINT rtIndex, uint64_t frameIndex)
	{
		if (!m_Initialized || !cmdList || rtIndex >= kBackBufferCount) {
			return;
		}

		m_CurrentSlotIndex = rtIndex;
		FrameSlot& slot = m_Slots[m_CurrentSlotIndex];
		slot.valid = false;
		slot.frameIndex = frameIndex;
		slot.queryCount = 0;
		slot.scopes.clear();

		m_ActiveStack.clear();
		m_RecordingFrame = true;
	}

	void GpuProfiler::BeginScope(ID3D12GraphicsCommandList* cmdList, const char* name)
	{
		if (!m_Initialized || !cmdList || !name) {
			return;
		}

		wchar_t wideName[128]{};
		MultiByteToWideChar(CP_UTF8, 0, name, -1, wideName, static_cast<int>(_countof(wideName)));
		wideName[_countof(wideName) - 1] = L'\0';
		cmdList->BeginEvent(kPixEventUnicodeVersion, wideName, static_cast<UINT>((wcslen(wideName) + 1) * sizeof(wchar_t)));

		if (!m_RecordingFrame) {
			return;
		}

		FrameSlot& slot = m_Slots[m_CurrentSlotIndex];
		if (slot.scopes.size() >= kMaxScopesPerFrame) {
			if (!m_WarnedScopeLimit) {
				Log::Write(Log::Level::Warning, "GpuProfiler: Exceeded max 64 GPU scopes per frame; additional scopes will be ignored.");
				m_WarnedScopeLimit = true;
			}
			m_ActiveStack.push_back(ActiveScope{ -1 });
			return;
		}

		const uint32_t localStartQuery = slot.queryCount;
		slot.queryCount += 2;

		int16_t parentIndex = -1;
		for (auto it = m_ActiveStack.rbegin(); it != m_ActiveStack.rend(); ++it) {
			if (it->pendingIndex >= 0) {
				parentIndex = static_cast<int16_t>(it->pendingIndex);
				break;
			}
		}

		PendingScope scope{};
		scope.name = name;
		scope.startQuery = localStartQuery;
		scope.endQuery = localStartQuery + 1;
		scope.depth = static_cast<uint16_t>(m_ActiveStack.size());
		scope.parentIndex = parentIndex;

		const int32_t pendingIndex = static_cast<int32_t>(slot.scopes.size());
		slot.scopes.push_back(scope);
		m_ActiveStack.push_back(ActiveScope{ pendingIndex });

		const uint32_t heapIndex = m_CurrentSlotIndex * kQueriesPerFrame + localStartQuery;
		cmdList->EndQuery(m_QueryHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, heapIndex);
	}

	void GpuProfiler::EndScope(ID3D12GraphicsCommandList* cmdList)
	{
		if (!m_Initialized || !cmdList) {
			return;
		}

		cmdList->EndEvent();

		if (!m_RecordingFrame || m_ActiveStack.empty()) {
			return;
		}

		const ActiveScope active = m_ActiveStack.back();
		m_ActiveStack.pop_back();

		if (active.pendingIndex < 0) {
			return;
		}

		FrameSlot& slot = m_Slots[m_CurrentSlotIndex];
		if (static_cast<size_t>(active.pendingIndex) < slot.scopes.size()) {
			const uint32_t localEndQuery = slot.scopes[active.pendingIndex].endQuery;
			const uint32_t heapIndex = m_CurrentSlotIndex * kQueriesPerFrame + localEndQuery;
			cmdList->EndQuery(m_QueryHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, heapIndex);
		}
	}

	void GpuProfiler::EndFrame(ID3D12GraphicsCommandList* cmdList)
	{
		if (!m_Initialized || !cmdList || !m_RecordingFrame) {
			return;
		}

		while (!m_ActiveStack.empty()) {
			EndScope(cmdList);
		}

		FrameSlot& slot = m_Slots[m_CurrentSlotIndex];
		if (slot.queryCount > 0) {
			const uint32_t heapStart = m_CurrentSlotIndex * kQueriesPerFrame;
			const UINT64 dstOffset = static_cast<UINT64>(heapStart) * sizeof(UINT64);
			cmdList->ResolveQueryData(
				m_QueryHeap.Get(),
				D3D12_QUERY_TYPE_TIMESTAMP,
				heapStart,
				slot.queryCount,
				m_ReadbackBuffer.Get(),
				dstOffset);
			slot.valid = true;
		} else {
			slot.valid = false;
		}

		m_RecordingFrame = false;
	}

	void GpuProfiler::CollectResults(UINT rtIndex)
	{
		if (!m_Initialized || !m_MappedReadback || m_GpuFrequency == 0 || rtIndex >= kBackBufferCount) {
			return;
		}

		FrameSlot& slot = m_Slots[rtIndex];
		if (!slot.valid || slot.scopes.empty()) {
			return;
		}

		const uint32_t heapStart = rtIndex * kQueriesPerFrame;
		const UINT64* ticks = m_MappedReadback + heapStart;

		UINT64 minStartTick = UINT64_MAX;
		UINT64 maxEndTick = 0;
		bool hasValidOrigin = false;

		for (const auto& s : slot.scopes) {
			const UINT64 startTick = ticks[s.startQuery];
			const UINT64 endTick = ticks[s.endQuery];
			if (endTick >= startTick) {
				if (startTick < minStartTick) minStartTick = startTick;
				if (endTick > maxEndTick) maxEndTick = endTick;
				hasValidOrigin = true;
			}
		}

		std::vector<EngineCore::Profiler::GpuScopeSample> samples;
		samples.reserve(slot.scopes.size());

		const double freqMs = static_cast<double>(m_GpuFrequency) / 1000.0;
		double totalGpuMs = 0.0;

		if (hasValidOrigin && maxEndTick >= minStartTick) {
			totalGpuMs = static_cast<double>(maxEndTick - minStartTick) / freqMs;
		}

		for (const auto& s : slot.scopes) {
			const UINT64 startTick = ticks[s.startQuery];
			const UINT64 endTick = ticks[s.endQuery];

			EngineCore::Profiler::GpuScopeSample sample{};
			sample.name = s.name;
			sample.depth = s.depth;
			sample.parentIndex = s.parentIndex;

			if (endTick >= startTick && hasValidOrigin && startTick >= minStartTick) {
				sample.startMs = static_cast<double>(startTick - minStartTick) / freqMs;
				sample.durationMs = static_cast<double>(endTick - startTick) / freqMs;
			} else {
				sample.startMs = 0.0;
				sample.durationMs = 0.0;
			}

			samples.push_back(sample);
		}

		EngineCore::Profiler::AttachGpuResult(slot.frameIndex, totalGpuMs, samples);

		slot.valid = false;
		slot.queryCount = 0;
		slot.scopes.clear();
	}

}
