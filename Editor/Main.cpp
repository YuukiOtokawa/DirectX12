
#include "Engine/Source/Manager/Main.h"
#include "Editor/EditorApp.h"
#include "Engine/Source/Input/Input.h"
#include "Engine/Source/Render/RenderManager.h"
#include "Engine/Source/Utility/Log.h"
#include <exception>
#include <objbase.h>

#include "Editor/Resource/resource.h"



#define APP_NAME "DX12"
#define CLASS_NAME "DX12"




HINSTANCE   g_Instance;
HWND        g_Window;
bool        g_FullWindow;
int         g_WindowWidth;
int         g_WindowHeight;

std::unique_ptr<Editor::EditorApp> g_EditorApp = nullptr;



LRESULT CALLBACK    WndProc(HWND, UINT, WPARAM, LPARAM);





int APIENTRY wWinMain(  _In_ HINSTANCE hInstance,
						_In_opt_ HINSTANCE hPrevInstance,
						_In_ LPWSTR    lpCmdLine,
						_In_ int       nCmdShow)
{

	UNREFERENCED_PARAMETER(hPrevInstance);
	UNREFERENCED_PARAMETER(lpCmdLine);

	// ファイルダイアログ（IFileOpenDialog / IFileSaveDialog）や WIC のため COM を明示的に初期化する
	struct ComScope {
		bool initialized = false;
		ComScope() {
			const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
			initialized = SUCCEEDED(hr);
		}
		~ComScope() {
			if (initialized) {
				CoUninitialize();
			}
		}
	} comScope;


	g_Instance = hInstance;
	g_FullWindow = false;




	int windowWidth, windowHeight;

	windowWidth = 1280;
	windowHeight = 720;




	{
		WNDCLASSEX wcex;
		wcex.cbSize = sizeof(WNDCLASSEX);
		wcex.style = 0;
		wcex.lpfnWndProc = WndProc;
		wcex.cbClsExtra = 0;
		wcex.cbWndExtra = 0;
		wcex.hInstance = g_Instance;
		wcex.hIcon = nullptr;
		wcex.hCursor = LoadCursor(nullptr, IDC_ARROW);
		wcex.hbrBackground = nullptr;
		wcex.lpszMenuName = nullptr;
		wcex.lpszClassName = CLASS_NAME;
		wcex.hIconSm = nullptr;

		RegisterClassEx(&wcex);


		RECT rc = { 0, 0, (LONG)windowWidth, (LONG)windowHeight };
		AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);

		g_WindowWidth = rc.right - rc.left;
		g_WindowHeight = rc.bottom - rc.top;

		g_Window = CreateWindow(CLASS_NAME, APP_NAME, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
			rc.right - rc.left, rc.bottom - rc.top, nullptr, nullptr, g_Instance, nullptr);// TODO : ウィンドウサイズを記録できるようにする
	}



	try {


		g_EditorApp = std::make_unique<Editor::EditorApp>(g_Window);

		{
			HMENU hMenu = LoadMenu(g_Instance, MAKEINTRESOURCE(IDR_MENU1));

			SetMenu(g_Window, hMenu);
		}


		ShowWindow(g_Window, SW_SHOW);



		//フレームカウント初期化
		DWORD dwExecLastTime;
		DWORD dwCurrentTime;
		timeBeginPeriod(1);
		dwExecLastTime = timeGetTime();
		dwCurrentTime = 0;

		g_EditorApp->Initialize(g_Window);

		while (true)
		{

			//DWORD frame = 0;
			MSG msg;

			if (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE))
			{
				if (msg.message == WM_QUIT)
				{
					break;
				}
				else
				{
					TranslateMessage(&msg);
					DispatchMessage(&msg);
				}
			}
			else
			{
				dwCurrentTime = timeGetTime();

				if ((dwCurrentTime - dwExecLastTime) >= (1000 / 60 / 5))
				{
					g_EditorApp->Update();
					g_EditorApp->Draw();

					dwExecLastTime = dwCurrentTime;
				}
				else
				{
					Sleep(0);
				}


			}
		}
	}
	catch (const std::exception& error) {
		// Do not submit this partially recorded frame or draw with stale constants.
		EngineCore::Log::Write(EngineCore::Log::Level::Fatal, error.what());
		MessageBoxA(g_Window, error.what(), "Fatal Error", MB_OK | MB_ICONERROR);
		return 1;
	}



	return 0;
}


void ChangeFullWindow()
{
	g_FullWindow = !g_FullWindow;

	if (g_FullWindow)
	{
		SetWindowLong(g_Window, GWL_STYLE, WS_POPUP);
		ShowWindow(g_Window, SW_MAXIMIZE);
	}
	else
	{
		SetWindowLong(g_Window, GWL_STYLE, WS_OVERLAPPEDWINDOW);

		SetWindowPos(g_Window, NULL, 0, 0, g_WindowWidth, g_WindowHeight, (SWP_NOMOVE | SWP_NOZORDER | SWP_FRAMECHANGED));
		ShowWindow(g_Window, SW_NORMAL);
	}
}

void EngineMenuBarCommand(WPARAM wParam) {
	switch (LOWORD(wParam)) {
	case ID_FILE_EXIT:
		DestroyWindow(g_Window);
		break;
	case ID_WINDOW_NEWWINDOW:
	case ID_FILE_NEWSCENE:
	case ID_FILE_OPENSCENE:
	case ID_FILE_SAVESCENE:
	case ID_FILE_SAVESCENEAS:
		if (g_EditorApp) {
			g_EditorApp->MenuBarCommand(wParam);
		}
		break;
	default:
		break;
	}
}

LRESULT CALLBACK WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	EngineCore::Input::HandleWindowMessage(
		hWnd,
		message,
		static_cast<std::uintptr_t>(wParam),
		static_cast<std::intptr_t>(lParam));

	if (g_EditorApp && g_EditorApp->WndProc(hWnd,message,wParam,lParam))
		return true;

	auto renderManager = EngineCore::Render::RenderManager::GetInstance();

	switch (message)
	{
	case WM_SIZE:
		// 初期化中や初期化の失敗後は RenderManager がない
		if (renderManager && renderManager->GetDevice() && wParam != SIZE_MINIMIZED) {
			renderManager->Resize((unsigned int)LOWORD(lParam), (unsigned int)HIWORD(lParam));
		}
		return 0;
	case WM_DESTROY:
		PostQuitMessage(0);
		break;

	case WM_KEYDOWN:
		if (wParam == VK_F11 && (lParam & (1LL << 30)) == 0)
		{
			ChangeFullWindow();
		}
		break;

	case WM_COMMAND:
		EngineMenuBarCommand(wParam);
		break;
	default:
		return DefWindowProc(hWnd, message, wParam, lParam);

	}

	return 0;
}
