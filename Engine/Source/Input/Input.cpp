#include "Input.h"

#include <Windows.h>

#include <array>

namespace EngineCore::Input {

	namespace {
		constexpr int KeyCount = 256;

		HWND s_Window = nullptr;
		bool s_Enabled = true;

		// OS から読んだ生の状態。有効・無効に関係なく毎フレーム更新し、有効になった瞬間に押下が誤検出されないようにする
		std::array<bool, KeyCount> s_Current{};
		std::array<bool, KeyCount> s_Previous{};

		MousePoint s_MousePosition{};
		MousePoint s_MouseDelta{};
		bool s_HasMousePosition = false;

		// GetAsyncKeyState の物理ボタンを、左右入れ替えの設定を反映した論理ボタンに直す
		int MouseButtonToVirtualKey(MouseButton button) {
			const bool swapped = GetSystemMetrics(SM_SWAPBUTTON) != 0;
			switch (button) {
			case MouseButton::Left:
				return swapped ? VK_RBUTTON : VK_LBUTTON;
			case MouseButton::Right:
				return swapped ? VK_LBUTTON : VK_RBUTTON;
			case MouseButton::Middle:
				return VK_MBUTTON;
			}
			return 0;
		}

		bool IsValidKey(int virtualKey) {
			return virtualKey > 0 && virtualKey < KeyCount;
		}
	}

	void Initialize(void* windowHandle) {
		s_Window = static_cast<HWND>(windowHandle);
	}

	void Update() {
		s_Previous = s_Current;

		// ウィンドウが前面にないときは、何も押されていない扱いにする
		const bool focused = s_Window && GetForegroundWindow() == s_Window;
		for (int key = 1; key < KeyCount; ++key) {
			s_Current[key] = focused && (GetAsyncKeyState(key) & 0x8000) != 0;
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
	}

	void SetEnabled(bool enabled) {
		s_Enabled = enabled;
	}

	bool IsEnabled() {
		return s_Enabled;
	}

	bool GetKey(int virtualKey) {
		return s_Enabled && IsValidKey(virtualKey) && s_Current[virtualKey];
	}

	bool GetKeyDown(int virtualKey) {
		return s_Enabled && IsValidKey(virtualKey) && s_Current[virtualKey] && !s_Previous[virtualKey];
	}

	bool GetKeyUp(int virtualKey) {
		return s_Enabled && IsValidKey(virtualKey) && !s_Current[virtualKey] && s_Previous[virtualKey];
	}

	bool GetMouseButton(MouseButton button) {
		return GetKey(MouseButtonToVirtualKey(button));
	}

	bool GetMouseButtonDown(MouseButton button) {
		return GetKeyDown(MouseButtonToVirtualKey(button));
	}

	bool GetMouseButtonUp(MouseButton button) {
		return GetKeyUp(MouseButtonToVirtualKey(button));
	}

	MousePoint GetMousePosition() {
		return s_MousePosition;
	}

	MousePoint GetMouseDelta() {
		return s_Enabled ? s_MouseDelta : MousePoint{};
	}
}
