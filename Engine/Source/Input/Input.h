#pragma once

#include "Engine/Public/EngineAPI.h"

// キーボード・マウスの入力。ゲーム（スクリプト）向けで、ImGui に依存しない（製品 exe は ImGui をリンクしないため）
// Engine::Update の先頭で1回、OS からキーとマウスの状態を読み取る（ポーリング）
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

	// 入力を読むウィンドウを設定する。このウィンドウが前面にないときは、何も押されていない扱いにする
	ENGINE_API void Initialize(void* windowHandle);

	// 今のフレームの状態を読み取る。Engine が呼ぶ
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
	// 前フレームからの移動量（ピクセル）
	ENGINE_API MousePoint GetMouseDelta();
}
