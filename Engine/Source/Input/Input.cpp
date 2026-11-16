#include "Input.h"

#include "Engine/Source/Utility/Log.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <imm.h>

#include <array>
#include <cstdint>
#include <vector>

#pragma comment(lib, "imm32.lib")

namespace EngineCore::Input {

	namespace {
		constexpr int KeyCount = 256;
		constexpr int MouseButtonCount = 3;
		// 0..255: 通常スキャンコード, 256..511: E0, 512..767: E1, 768..1023: スキャンコード無し注入キー(VKey)
		constexpr int PhysicalSlotCount = 1024;
		constexpr std::array<int, MouseButtonCount> PhysicalMouseVks = { VK_LBUTTON, VK_RBUTTON, VK_MBUTTON };

		struct PhysicalKeySlot {
			bool held = false;
			bool ignoreUntilBreak = false;
			std::uint8_t pressedVk = 0;
		};

		struct PhysicalMouseSlot {
			bool held = false;
			bool ignoreUntilBreak = false;
		};

		struct ChannelState {
			int holdCount = 0;
			bool pendingPress = false;
			bool pendingRelease = false;
			bool deferredReleaseNextFrame = false;
			bool current = false;
			bool previous = false;
			bool down = false;
			bool up = false;
		};

		HWND s_Window = nullptr;
		bool s_Enabled = true;
		bool s_WasActive = false;

		std::array<PhysicalKeySlot, PhysicalSlotCount> s_PhysicalSlots{};
		std::array<bool, KeyCount> s_IgnoreVkUntilBreak{};
		std::array<ChannelState, KeyCount> s_KeyChannels{};

		std::array<PhysicalMouseSlot, MouseButtonCount> s_MouseSlots{};
		std::array<ChannelState, MouseButtonCount> s_MouseChannels{};

		long s_PendingRawMouseDx = 0;
		long s_PendingRawMouseDy = 0;
		bool s_PendingSawAbsoluteMouse = false;
		float s_PendingMouseWheel = 0.0f;

		MousePoint s_MousePosition{};
		MousePoint s_MouseDelta{};
		MousePoint s_RawMouseDelta{};
		float s_MouseWheel = 0.0f;
		bool s_HasMousePosition = false;

		bool IsValidKey(int virtualKey) {
			return virtualKey > 0 && virtualKey < KeyCount;
		}

		bool IsAppActiveNow() {
			if (!s_Window) {
				return false;
			}
			HWND fg = GetForegroundWindow();
			if (!fg) {
				return false;
			}
			if (fg == s_Window) {
				return true;
			}
			DWORD pid = 0;
			GetWindowThreadProcessId(fg, &pid);
			return pid == GetCurrentProcessId() && GetPropA(fg, "IMGUI_CONTEXT") != nullptr;
		}

		int PhysicalSlotIndex(std::uint16_t makeCode, bool isE0, bool isE1, std::uint8_t resolvedVk) {
			if (makeCode == 0) {
				return 768 + resolvedVk;
			}
			const int prefix = isE1 ? 2 : (isE0 ? 1 : 0);
			return prefix * 256 + (makeCode & 0xFF);
		}

		bool IsExcludedRawKey(std::uint16_t vkey, std::uint16_t makeCode, bool isE0) {
			if (vkey == 0 || vkey == 0xFF || vkey == VK_PACKET) {
				return true;
			}
			// テンキーや PrintScreen 周辺で送られる偽の拡張 Shift
			if (isE0 && (makeCode == 0x2A || makeCode == 0x36)) {
				return true;
			}
			// JIS 半角/全角は離したイベントが来ないため除外する
			if (vkey == VK_OEM_AUTO || vkey == VK_OEM_ENLW) {
				return true;
			}
			return false;
		}

		std::uint8_t ResolveVirtualKey(std::uint16_t vkey, std::uint16_t makeCode, bool isE0) {
			switch (vkey) {
			case VK_SHIFT:
				return (makeCode == 0x36) ? static_cast<std::uint8_t>(VK_RSHIFT) : static_cast<std::uint8_t>(VK_LSHIFT);
			case VK_CONTROL:
				return isE0 ? static_cast<std::uint8_t>(VK_RCONTROL) : static_cast<std::uint8_t>(VK_LCONTROL);
			case VK_MENU:
				return isE0 ? static_cast<std::uint8_t>(VK_RMENU) : static_cast<std::uint8_t>(VK_LMENU);
			default:
				return static_cast<std::uint8_t>(vkey & 0xFF);
			}
		}

		int LogicalMouseButtonIndex(MouseButton button) {
			const bool swapped = GetSystemMetrics(SM_SWAPBUTTON) != 0;
			switch (button) {
			case MouseButton::Left:
				return swapped ? 1 : 0;
			case MouseButton::Right:
				return swapped ? 0 : 1;
			case MouseButton::Middle:
				return 2;
			}
			return -1;
		}

		void ClearPendingDeltas() {
			s_PendingRawMouseDx = 0;
			s_PendingRawMouseDy = 0;
			s_PendingSawAbsoluteMouse = false;
			s_PendingMouseWheel = 0.0f;
		}

		int AggregateModifierVirtualKey(std::uint8_t resolvedVk) {
			switch (resolvedVk) {
			case VK_LSHIFT:
			case VK_RSHIFT:
				return VK_SHIFT;
			case VK_LCONTROL:
			case VK_RCONTROL:
				return VK_CONTROL;
			case VK_LMENU:
			case VK_RMENU:
				return VK_MENU;
			default:
				return 0;
			}
		}

		// フォーカス喪失時などに全物理キー・ボタンを強制解放する
		void ForceReleaseAllInputs() {
			for (auto& slot : s_PhysicalSlots) {
				slot.ignoreUntilBreak = false;
				if (slot.held) {
					const std::uint8_t vk = slot.pressedVk;
					slot.held = false;
					slot.pressedVk = 0;
					if (s_KeyChannels[vk].holdCount > 0) {
						s_KeyChannels[vk].holdCount--;
					}
					s_KeyChannels[vk].pendingRelease = true;

					const int aggVk = AggregateModifierVirtualKey(vk);
					if (aggVk != 0 && s_KeyChannels[aggVk].holdCount > 0) {
						s_KeyChannels[aggVk].holdCount--;
						if (s_KeyChannels[aggVk].holdCount == 0) {
							s_KeyChannels[aggVk].pendingRelease = true;
						}
					}
				}
			}
			for (int i = 0; i < MouseButtonCount; ++i) {
				if (s_MouseSlots[i].held) {
					s_MouseSlots[i].held = false;
					if (s_MouseChannels[i].holdCount > 0) {
						s_MouseChannels[i].holdCount--;
					}
					s_MouseChannels[i].pendingRelease = true;
				}
				s_MouseSlots[i].ignoreUntilBreak = false;
			}
			s_IgnoreVkUntilBreak.fill(false);
			for (auto& ch : s_KeyChannels) {
				ch.pendingPress = false;
				if (ch.deferredReleaseNextFrame) {
					ch.pendingRelease = true;
					ch.deferredReleaseNextFrame = false;
				}
			}
			for (auto& ch : s_MouseChannels) {
				ch.pendingPress = false;
				if (ch.deferredReleaseNextFrame) {
					ch.pendingRelease = true;
					ch.deferredReleaseNextFrame = false;
				}
			}
			ClearPendingDeltas();
		}

		// 復帰時点で既に押されているキー/ボタンは一度離されるまで押下イベントを無視する
		void MarkCurrentlyDownInputsIgnoreUntilBreak() {
			s_IgnoreVkUntilBreak.fill(false);
			for (int vk = 1; vk < KeyCount; ++vk) {
				if (vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON ||
					vk == VK_XBUTTON1 || vk == VK_XBUTTON2 ||
					vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU) {
					continue;
				}
				if ((GetAsyncKeyState(vk) & 0x8000) != 0) {
					s_IgnoreVkUntilBreak[vk] = true;
				}
			}
			for (int i = 0; i < MouseButtonCount; ++i) {
				s_MouseSlots[i].ignoreUntilBreak = (GetAsyncKeyState(PhysicalMouseVks[i]) & 0x8000) != 0;
			}
		}

		void UpdateChannelFrameState(ChannelState& ch) {
			ch.previous = ch.current;

			const bool heldNow = ch.holdCount > 0;
			const bool pressed = ch.pendingPress;
			const bool released = ch.pendingRelease;
			const bool deferredUp = ch.deferredReleaseNextFrame;

			ch.pendingPress = false;
			ch.pendingRelease = false;
			ch.deferredReleaseNextFrame = false;

			if (pressed) {
				// 1フレーム内の押して離しは、このフレームを Down/GetKey=true にし、解放を次フレームへ送る
				ch.current = true;
				ch.down = true;
				ch.up = false;
				if (!heldNow) {
					ch.deferredReleaseNextFrame = true;
				}
			}
			else if (heldNow) {
				ch.current = true;
				ch.down = false;
				ch.up = false;
			}
			else {
				ch.current = false;
				ch.down = false;
				ch.up = (released || deferredUp) && ch.previous;
			}
		}

		void ProcessRawKeyboard(const RAWKEYBOARD& kb, bool active) {
			const bool isBreak = (kb.Flags & RI_KEY_BREAK) != 0;
			const bool isE0 = (kb.Flags & RI_KEY_E0) != 0;
			const bool isE1 = (kb.Flags & RI_KEY_E1) != 0;

			if (IsExcludedRawKey(kb.VKey, kb.MakeCode, isE0)) {
				return;
			}

			const std::uint8_t resolvedVk = ResolveVirtualKey(kb.VKey, kb.MakeCode, isE0);
			if (!IsValidKey(resolvedVk)) {
				return;
			}

			const int slotIndex = PhysicalSlotIndex(kb.MakeCode, isE0, isE1, resolvedVk);
			PhysicalKeySlot& slot = s_PhysicalSlots[slotIndex];

			if (isBreak) {
				slot.ignoreUntilBreak = false;
				s_IgnoreVkUntilBreak[resolvedVk] = false;
				if (!slot.held) {
					return;
				}
				const std::uint8_t vk = slot.pressedVk;
				s_IgnoreVkUntilBreak[vk] = false;
				slot.held = false;
				slot.pressedVk = 0;
				if (s_KeyChannels[vk].holdCount > 0) {
					s_KeyChannels[vk].holdCount--;
				}
				s_KeyChannels[vk].pendingRelease = true;

				const int aggVk = AggregateModifierVirtualKey(vk);
				if (aggVk != 0 && s_KeyChannels[aggVk].holdCount > 0) {
					s_KeyChannels[aggVk].holdCount--;
					if (s_KeyChannels[aggVk].holdCount == 0) {
						s_KeyChannels[aggVk].pendingRelease = true;
					}
				}
			}
			else {
				if (!active) {
					// モーダルダイアログ等の独自メッセージループ中にも押下を覚えておき、閉じた直後のリピート誤検出を防ぐ
					slot.ignoreUntilBreak = true;
					return;
				}
				if (slot.ignoreUntilBreak || s_IgnoreVkUntilBreak[resolvedVk]) {
					return;
				}
				if (slot.held) {
					// オートリピートの MK は無視する
					return;
				}
				slot.held = true;
				slot.pressedVk = resolvedVk;
				s_KeyChannels[resolvedVk].holdCount++;
				s_KeyChannels[resolvedVk].pendingPress = true;

				const int aggVk = AggregateModifierVirtualKey(resolvedVk);
				if (aggVk != 0) {
					if (s_KeyChannels[aggVk].holdCount == 0) {
						s_KeyChannels[aggVk].pendingPress = true;
					}
					s_KeyChannels[aggVk].holdCount++;
				}
			}
		}

		void ProcessMouseButtonTransition(int index, bool isDown, bool isUp, bool active) {
			PhysicalMouseSlot& slot = s_MouseSlots[index];
			ChannelState& ch = s_MouseChannels[index];

			if (isDown) {
				if (!active) {
					slot.ignoreUntilBreak = true;
				}
				else if (!slot.ignoreUntilBreak && !slot.held) {
					slot.held = true;
					ch.holdCount++;
					ch.pendingPress = true;
				}
			}
			if (isUp) {
				slot.ignoreUntilBreak = false;
				if (slot.held) {
					slot.held = false;
					if (ch.holdCount > 0) {
						ch.holdCount--;
					}
					ch.pendingRelease = true;
				}
			}
		}

		void ProcessRawMouse(const RAWMOUSE& ms, bool active) {
			const USHORT btn = ms.usButtonFlags;
			ProcessMouseButtonTransition(0, (btn & RI_MOUSE_LEFT_BUTTON_DOWN) != 0, (btn & RI_MOUSE_LEFT_BUTTON_UP) != 0, active);
			ProcessMouseButtonTransition(1, (btn & RI_MOUSE_RIGHT_BUTTON_DOWN) != 0, (btn & RI_MOUSE_RIGHT_BUTTON_UP) != 0, active);
			ProcessMouseButtonTransition(2, (btn & RI_MOUSE_MIDDLE_BUTTON_DOWN) != 0, (btn & RI_MOUSE_MIDDLE_BUTTON_UP) != 0, active);

			if (!active) {
				return;
			}
			if ((ms.usFlags & MOUSE_MOVE_ABSOLUTE) != 0) {
				s_PendingSawAbsoluteMouse = true;
			}
			else {
				s_PendingRawMouseDx += ms.lLastX;
				s_PendingRawMouseDy += ms.lLastY;
			}
			if ((btn & RI_MOUSE_WHEEL) != 0) {
				const SHORT wheelDelta = static_cast<SHORT>(ms.usButtonData);
				s_PendingMouseWheel += static_cast<float>(wheelDelta) / static_cast<float>(WHEEL_DELTA);
			}
		}
	}

	void Initialize(void* windowHandle) {
		s_Window = static_cast<HWND>(windowHandle);
		s_PhysicalSlots.fill({});
		s_IgnoreVkUntilBreak.fill(false);
		s_KeyChannels.fill({});
		s_MouseSlots.fill({});
		s_MouseChannels.fill({});
		ClearPendingDeltas();
		s_HasMousePosition = false;
		s_MouseDelta = {};
		s_RawMouseDelta = {};
		s_MouseWheel = 0.0f;

		if (!s_Window) {
			s_WasActive = false;
			return;
		}

		// 既存の登録との衝突を検知するため、登録済みデバイスを確認してから登録する
		// 第1引数 nullptr 時は registeredCount に個数が入り、(UINT)-1 (ERROR_INSUFFICIENT_BUFFER) が返る場合がある
		UINT registeredCount = 0;
		GetRegisteredRawInputDevices(nullptr, &registeredCount, sizeof(RAWINPUTDEVICE));
		if (registeredCount > 0) {
			std::vector<RAWINPUTDEVICE> existing(registeredCount);
			if (GetRegisteredRawInputDevices(existing.data(), &registeredCount, sizeof(RAWINPUTDEVICE)) != static_cast<UINT>(-1)) {
				for (UINT i = 0; i < registeredCount; ++i) {
					const auto& dev = existing[i];
					if (dev.usUsagePage == 0x01 && (dev.usUsage == 0x06 || dev.usUsage == 0x02) && dev.hwndTarget != s_Window) {
						Log::Write(Log::Level::Warning, "[Input] Overwriting an existing Raw Input registration");
					}
				}
			}
		}

		RAWINPUTDEVICE devices[2]{};
		devices[0].usUsagePage = 0x01;
		devices[0].usUsage = 0x06; // Keyboard
		devices[0].dwFlags = 0;
		devices[0].hwndTarget = s_Window;
		devices[1].usUsagePage = 0x01;
		devices[1].usUsage = 0x02; // Mouse
		devices[1].dwFlags = 0;
		devices[1].hwndTarget = s_Window;

		if (!RegisterRawInputDevices(devices, 2, sizeof(RAWINPUTDEVICE))) {
			Log::Write(Log::Level::Warning, "[Input] RegisterRawInputDevices failed");
		}

		s_WasActive = IsAppActiveNow();
		if (s_WasActive) {
			MarkCurrentlyDownInputsIgnoreUntilBreak();
		}
	}

	void HandleWindowMessage(void* hwnd, unsigned int message, std::uintptr_t wParam, std::intptr_t lParam) {
		if (!s_Window || static_cast<HWND>(hwnd) != s_Window) {
			return;
		}

		if (message == WM_ACTIVATEAPP) {
			if (wParam == FALSE) {
				ForceReleaseAllInputs();
				s_WasActive = false;
			}
			else {
				// 直前の別ウィンドウで押されていたキー/ボタンのオートリピートや復帰クリックを無視する
				ClearPendingDeltas();
				MarkCurrentlyDownInputsIgnoreUntilBreak();
				s_WasActive = true;
			}
			return;
		}

		if (message != WM_INPUT) {
			return;
		}

		UINT size = 0;
		if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER)) != 0 || size == 0) {
			return;
		}

		// 通常サイズ（キーボード/マウス）はスタック上で受け取り、ヒープ確保を避ける
		alignas(RAWINPUT) std::array<BYTE, sizeof(RAWINPUT) + 64> stackBuffer{};
		std::vector<BYTE> heapBuffer;
		BYTE* dataPtr = stackBuffer.data();
		if (size > stackBuffer.size()) {
			heapBuffer.resize(size);
			dataPtr = heapBuffer.data();
		}

		if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, dataPtr, &size, sizeof(RAWINPUTHEADER)) != size) {
			return;
		}

		const auto* raw = reinterpret_cast<const RAWINPUT*>(dataPtr);
		const bool active = IsAppActiveNow();
		if (raw->header.dwType == RIM_TYPEKEYBOARD) {
			ProcessRawKeyboard(raw->data.keyboard, active);
		}
		else if (raw->header.dwType == RIM_TYPEMOUSE) {
			ProcessRawMouse(raw->data.mouse, active);
		}
	}

	void Update() {
		const bool active = IsAppActiveNow();
		if (s_WasActive && !active) {
			ForceReleaseAllInputs();
		}
		else if (!s_WasActive && active) {
			ClearPendingDeltas();
			MarkCurrentlyDownInputsIgnoreUntilBreak();
		}
		s_WasActive = active;

		// モーダル等でBRKを逃した場合に備え、現在OS上で離されているキー/ボタンの無視フラグを解除する
		if (active) {
			for (int vk = 1; vk < KeyCount; ++vk) {
				if (s_IgnoreVkUntilBreak[vk] && (GetAsyncKeyState(vk) & 0x8000) == 0) {
					s_IgnoreVkUntilBreak[vk] = false;
				}
			}
			for (int i = 0; i < MouseButtonCount; ++i) {
				if (s_MouseSlots[i].ignoreUntilBreak && (GetAsyncKeyState(PhysicalMouseVks[i]) & 0x8000) == 0) {
					s_MouseSlots[i].ignoreUntilBreak = false;
				}
			}
		}

		for (int vk = 1; vk < KeyCount; ++vk) {
			UpdateChannelFrameState(s_KeyChannels[vk]);
		}
		for (int i = 0; i < MouseButtonCount; ++i) {
			UpdateChannelFrameState(s_MouseChannels[i]);
		}

		POINT cursor{};
		if (s_Window && GetCursorPos(&cursor) && ScreenToClient(s_Window, &cursor)) {
			const MousePoint position{ static_cast<float>(cursor.x), static_cast<float>(cursor.y) };
			if (s_HasMousePosition) {
				s_MouseDelta = { position.x - s_MousePosition.x, position.y - s_MousePosition.y };
			}
			else {
				s_MouseDelta = {};
			}
			s_MousePosition = position;
			s_HasMousePosition = true;
		}
		else {
			s_MouseDelta = {};
		}

		if (!active) {
			s_RawMouseDelta = {};
			s_MouseWheel = 0.0f;
		}
		else if (s_PendingSawAbsoluteMouse) {
			s_RawMouseDelta = s_MouseDelta;
			s_MouseWheel = s_PendingMouseWheel;
		}
		else {
			s_RawMouseDelta = { static_cast<float>(s_PendingRawMouseDx), static_cast<float>(s_PendingRawMouseDy) };
			s_MouseWheel = s_PendingMouseWheel;
		}
		ClearPendingDeltas();
	}

	void SetEnabled(bool enabled) {
		s_Enabled = enabled;
	}

	bool IsEnabled() {
		return s_Enabled;
	}

	bool GetKey(int virtualKey) {
		return s_Enabled && Device::GetKey(virtualKey);
	}

	bool GetKeyDown(int virtualKey) {
		return s_Enabled && Device::GetKeyDown(virtualKey);
	}

	bool GetKeyUp(int virtualKey) {
		return s_Enabled && Device::GetKeyUp(virtualKey);
	}

	bool GetMouseButton(MouseButton button) {
		return s_Enabled && Device::GetMouseButton(button);
	}

	bool GetMouseButtonDown(MouseButton button) {
		return s_Enabled && Device::GetMouseButtonDown(button);
	}

	bool GetMouseButtonUp(MouseButton button) {
		return s_Enabled && Device::GetMouseButtonUp(button);
	}

	MousePoint GetMousePosition() {
		return s_MousePosition;
	}

	MousePoint GetMouseDelta() {
		return s_Enabled ? s_MouseDelta : MousePoint{};
	}

	MousePoint GetRawMouseDelta() {
		return s_Enabled ? s_RawMouseDelta : MousePoint{};
	}

	float GetMouseWheel() {
		return s_Enabled ? s_MouseWheel : 0.0f;
	}

	void CancelImeComposition(void* hwnd) {
		HWND target = static_cast<HWND>(hwnd);
		if (!target) {
			return;
		}
		if (HIMC himc = ImmGetContext(target)) {
			ImmNotifyIME(himc, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
			ImmReleaseContext(target, himc);
		}
	}

	void SetImeEnabled(void* hwnd, bool enabled) {
		HWND target = static_cast<HWND>(hwnd);
		if (!target) {
			return;
		}
		if (!enabled) {
			CancelImeComposition(target);
		}
		ImmAssociateContextEx(target, nullptr, enabled ? IACE_DEFAULT : 0);
	}

	void SetImeCompositionPosition(void* hwnd, int x, int y) {
		HWND target = static_cast<HWND>(hwnd);
		if (!target) {
			return;
		}
		if (HIMC himc = ImmGetContext(target)) {
			COMPOSITIONFORM compositionForm{};
			compositionForm.ptCurrentPos.x = static_cast<LONG>(x);
			compositionForm.ptCurrentPos.y = static_cast<LONG>(y);
			compositionForm.dwStyle = CFS_FORCE_POSITION;
			ImmSetCompositionWindow(himc, &compositionForm);

			CANDIDATEFORM candidateForm{};
			candidateForm.dwStyle = CFS_CANDIDATEPOS;
			candidateForm.ptCurrentPos.x = static_cast<LONG>(x);
			candidateForm.ptCurrentPos.y = static_cast<LONG>(y);
			ImmSetCandidateWindow(himc, &candidateForm);
			ImmReleaseContext(target, himc);
		}
	}

	namespace Device {
		bool GetKey(int virtualKey) {
			return IsValidKey(virtualKey) && s_KeyChannels[virtualKey].current;
		}

		bool GetKeyDown(int virtualKey) {
			return IsValidKey(virtualKey) && s_KeyChannels[virtualKey].down;
		}

		bool GetKeyUp(int virtualKey) {
			return IsValidKey(virtualKey) && s_KeyChannels[virtualKey].up;
		}

		bool GetMouseButton(MouseButton button) {
			const int idx = LogicalMouseButtonIndex(button);
			return idx >= 0 && s_MouseChannels[idx].current;
		}

		bool GetMouseButtonDown(MouseButton button) {
			const int idx = LogicalMouseButtonIndex(button);
			return idx >= 0 && s_MouseChannels[idx].down;
		}

		bool GetMouseButtonUp(MouseButton button) {
			const int idx = LogicalMouseButtonIndex(button);
			return idx >= 0 && s_MouseChannels[idx].up;
		}

		MousePoint GetRawMouseDelta() {
			return s_RawMouseDelta;
		}

		float GetMouseWheel() {
			return s_MouseWheel;
		}

		bool IsAppActive() {
			return s_WasActive;
		}
	}
}
