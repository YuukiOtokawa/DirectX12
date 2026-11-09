#pragma once
#include "Component/Component.h"

namespace EngineCore::General {

	// エディタカメラの操作（右ドラッグで向き、右ボタンを押しながら WASD / QE で移動、Shift で速く）
	// Scene View の画像の上で右ボタンを押したときから、右ボタンを離すまでだけ動く（BeginControl）
	class EditorCameraController : public Component {
		REGISTER_COMPONENT(EditorCameraController)
	private:
		// 操作中かどうか。Scene View が BeginControl で立て、右ボタンを離したら Update で下ろす
		static inline bool s_IsControlling = false;

		float m_MoveSpeed;			// 1秒あたりの移動量
		float m_LookSensitivity;	// マウス 1 ピクセルあたりの回転量（ラジアン）
	public:
		EditorCameraController();
		~EditorCameraController() override = default;

		void Update() override;

		// Scene View の画像の上で右ボタンが押されたときに呼ぶ
		static void BeginControl() { s_IsControlling = true; }
		static bool IsControlling() { return s_IsControlling; }
	};

}
