#pragma once

#include <cstdint>

#include "Engine/Public/EngineAPI.h"

// キーボード・マウスの入力。ゲーム（スクリプト）向けで、ImGui に依存しない（製品 exe は ImGui をリンクしないため）
// Raw Input（WM_INPUT）で物理入力を受け取り、Engine::Update の先頭でフレーム状態へ確定する
// ヘッダから <Windows.h> に到達させない。キーは Win32 の仮想キーコード（'A'〜'Z'、'0'〜'9'、VK_SPACE など）を int で渡す
namespace EngineCore::Input {

	enum class MouseButton : int {
		Left = 0,
		Right = 1,
		Middle = 2,
	};

	struct MousePoint {
		float x = 0.0f;
		float y = 0.0f;
	};

	// 入力を読むウィンドウを設定して Raw Input を登録する。このウィンドウ（および所有する ImGui ビューポート）が前面のときだけ押下を受け付ける
	ENGINE_API void Initialize(void* windowHandle);

	// WndProc の先頭で呼ぶ。メッセージを観察するだけで消費しない（WM_INPUT も呼び出し側が DefWindowProc に流す）
	ENGINE_API void HandleWindowMessage(void* hwnd, unsigned int message, std::uintptr_t wParam, std::intptr_t lParam);

	// 今のフレームの状態を確定する。Engine が呼ぶ
	ENGINE_API void Update();

	// ゲームへ入力を渡すかどうか。false の間は、全キー・ボタンが離された状態に見え、マウスの移動量も 0 になる
	// 製品は常に true。エディタは Game View にフォーカスがあるときだけ true にする
	ENGINE_API void SetEnabled(bool enabled);
	ENGINE_API bool IsEnabled();

	// 押されている間 true
	ENGINE_API bool GetKey(int virtualKey);
	// 押されたフレームだけ true
	ENGINE_API bool GetKeyDown(int virtualKey);
	// 離されたフレームだけ true
	ENGINE_API bool GetKeyUp(int virtualKey);

	ENGINE_API bool GetMouseButton(MouseButton button);
	ENGINE_API bool GetMouseButtonDown(MouseButton button);
	ENGINE_API bool GetMouseButtonUp(MouseButton button);

	// ウィンドウのクライアント領域での位置（ピクセル）。エディタではメインウィンドウ基準で、Game View の画像内の位置ではない
	ENGINE_API MousePoint GetMousePosition();
	// 前フレームからのカーソル移動量（ピクセル、加速あり・画面端で止まる）
	ENGINE_API MousePoint GetMouseDelta();
	// Raw Input によるマウスの相対移動量（デバイスのカウント値。視点操作向け）
	ENGINE_API MousePoint GetRawMouseDelta();
	// 垂直ホイールの回転量（1ノッチ = 1.0f）
	ENGINE_API float GetMouseWheel();

	// ウィンドウ単位の IME 有効/無効および未確定文字列の破棄・候補位置設定
	ENGINE_API void SetImeEnabled(void* hwnd, bool enabled);
	ENGINE_API void CancelImeComposition(void* hwnd);
	ENGINE_API void SetImeCompositionPosition(void* hwnd, int x, int y);

	// デバイス層（SetEnabled に依存しない。エディタカメラ等のツール用）
	namespace Device {
		ENGINE_API bool GetKey(int virtualKey);
		ENGINE_API bool GetKeyDown(int virtualKey);
		ENGINE_API bool GetKeyUp(int virtualKey);

		ENGINE_API bool GetMouseButton(MouseButton button);
		ENGINE_API bool GetMouseButtonDown(MouseButton button);
		ENGINE_API bool GetMouseButtonUp(MouseButton button);

		ENGINE_API MousePoint GetRawMouseDelta();
		ENGINE_API float GetMouseWheel();
		ENGINE_API bool IsAppActive();
	}
}
