#include "ImGuiController.h"

#include "Engine/Source/Input/Input.h"
#include "Engine/Source/Manager/Main.h"

#include "ThirdParty/ImGui/Code/imgui.h"
#include "ThirdParty/ImGui/Code/imgui_internal.h"
#include "ThirdParty/ImGui/Code/imgui_impl_win32.h"
#include "ThirdParty/ImGui/Code/imgui_impl_dx12.h"
#include "ThirdParty/ImGuizmo/ImGuizmo.h"

#include "RenderManager.h"
#include "Engine/Source/Utility/ResourcePath.h"
#include "Editor/Utility/FileOperations.h"

#include <algorithm>
#include <stdexcept>
#include <unordered_map>
#include <vector>

using namespace EngineCore;
using namespace GUIController::Gui;

namespace {
    struct ImeSyncState {
        std::unordered_map<HWND, bool> enabledByHwnd;
        ImGuiID lastActiveId = 0;
        HWND lastActiveHwnd = nullptr;
    };

    ImeSyncState s_ImeSync;

    bool IsNumericOrPasswordInput(ImGuiContext* ctx) {
        if (!ctx || ctx->ActiveId == 0) {
            return false;
        }
        ImGuiInputTextState* state = ImGui::GetInputTextState(ctx->ActiveId);
        if (!state) {
            return false;
        }
        constexpr ImGuiInputTextFlags DisallowedImeFlags =
            ImGuiInputTextFlags_CharsDecimal |
            ImGuiInputTextFlags_CharsHexadecimal |
            ImGuiInputTextFlags_CharsScientific |
            ImGuiInputTextFlags_Password;
        return (state->Flags & DisallowedImeFlags) != 0;
    }

    void FlushImeCompositionOnActiveIdChange(ImGuiContext* ctx, bool willDisableLastHwnd) {
        const ImGuiID activeId = ctx ? ctx->ActiveId : 0;
        if (activeId == s_ImeSync.lastActiveId) {
            return;
        }
        // 同じ HWND のまま別の文字列欄へ移る場合等、無効化を伴わない切替でも未確定文字列の流入を防ぐため破棄する
        if (!willDisableLastHwnd && s_ImeSync.lastActiveHwnd) {
            EngineCore::Input::CancelImeComposition(s_ImeSync.lastActiveHwnd);
        }
        s_ImeSync.lastActiveId = activeId;
        s_ImeSync.lastActiveHwnd = nullptr;
    }

    bool ApplyImeEnabledCached(HWND hwnd, bool enabled) {
        if (!hwnd) {
            return false;
        }
        auto it = s_ImeSync.enabledByHwnd.find(hwnd);
        if (it != s_ImeSync.enabledByHwnd.end() && it->second == enabled) {
            return false;
        }
        EngineCore::Input::SetImeEnabled(hwnd, enabled);
        s_ImeSync.enabledByHwnd[hwnd] = enabled;
        return true;
    }

    void UpdateImeCompositionPositions(HWND hwnd, ImGuiViewport* viewport, const ImGuiPlatformImeData* data) {
        if (!hwnd || !viewport || !data) {
            return;
        }
        EngineCore::Input::SetImeCompositionPosition(
            hwnd,
            static_cast<int>(data->InputPos.x - viewport->Pos.x),
            static_cast<int>(data->InputPos.y - viewport->Pos.y));
    }

    // テキスト入力欄の有効化と同時に候補ウィンドウ位置を設定するため、関連付け → 位置設定の順で処理する
    void CustomSetImeDataFn(ImGuiContext* ctx, ImGuiViewport* viewport, ImGuiPlatformImeData* data) {
        if (!viewport || !data) {
            return;
        }
        HWND hwnd = static_cast<HWND>(viewport->PlatformHandleRaw ? viewport->PlatformHandleRaw : viewport->PlatformHandle);
        if (!hwnd) {
            return;
        }

        const bool allowIme = data->WantVisible && !IsNumericOrPasswordInput(ctx);
        const bool willDisableSameHwnd = (!allowIme && hwnd == s_ImeSync.lastActiveHwnd);
        FlushImeCompositionOnActiveIdChange(ctx, willDisableSameHwnd);

        ApplyImeEnabledCached(hwnd, allowIme);
        if (allowIme) {
            UpdateImeCompositionPositions(hwnd, viewport, data);
            s_ImeSync.lastActiveHwnd = hwnd;
        }
    }

    void SyncAllViewportImeStates() {
        ImGuiContext* ctx = ImGui::GetCurrentContext();
        if (!ctx) {
            return;
        }

        ImGuiPlatformIO& platformIO = ImGui::GetPlatformIO();
        const ImGuiPlatformImeData& imeData = ctx->PlatformImeData;
        const bool allowIme = imeData.WantVisible && !IsNumericOrPasswordInput(ctx);

        FlushImeCompositionOnActiveIdChange(ctx, !allowIme);

        std::vector<HWND> liveHwnds;
        liveHwnds.reserve(static_cast<size_t>(platformIO.Viewports.Size));
        HWND activeImeHwnd = nullptr;
        for (ImGuiViewport* vp : platformIO.Viewports) {
            HWND vpHwnd = static_cast<HWND>(vp->PlatformHandleRaw ? vp->PlatformHandleRaw : vp->PlatformHandle);
            if (!vpHwnd) {
                continue;
            }
            liveHwnds.push_back(vpHwnd);
            const bool enableForVp = allowIme && (vp->ID == imeData.ViewportId);
            const bool changed = ApplyImeEnabledCached(vpHwnd, enableForVp);
            if (enableForVp) {
                // UpdatePlatformWindows で新設された直後のウィンドウは Render 中に位置設定できていないためここで補う
                if (changed) {
                    UpdateImeCompositionPositions(vpHwnd, vp, &imeData);
                }
                activeImeHwnd = vpHwnd;
            }
        }
        s_ImeSync.lastActiveHwnd = activeImeHwnd;

        for (auto it = s_ImeSync.enabledByHwnd.begin(); it != s_ImeSync.enabledByHwnd.end();) {
            if (std::find(liveHwnds.begin(), liveHwnds.end(), it->first) == liveHwnds.end()) {
                it = s_ImeSync.enabledByHwnd.erase(it);
            }
            else {
                ++it;
            }
        }
    }
}

void ImGuiController::Initialize(HWND hWnd) {

    auto renderManager = EngineCore::Render::RenderManager::GetInstance();
    assert(renderManager);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
    // フローティング状態の Scene View 内でギズモ等を左ドラッグした際にウィンドウ自体が動かないようにする
    io.ConfigWindowsMoveFromTitleBarOnly = true;

    ImGuiStyle& style = ImGui::GetStyle();
    style.ItemSpacing.y = 8.0f;
	style.WindowPadding = ImVec2(1.0f, 1.0f);
    if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable) {
        style.WindowRounding = 0.0f;
        style.Colors[ImGuiCol_WindowBg].w = 1.0f;
    }

    ImGui_ImplWin32_Init(hWnd);

    // テキスト入力欄外でのキー横取りを防ぐため、IME の有効/無効と候補位置の同期を差し替える
    ImGui::GetPlatformIO().Platform_SetImeDataFn = CustomSetImeDataFn;
    ApplyImeEnabledCached(hWnd, false);

    ImGui_ImplDX12_InitInfo initInfo = {};
    initInfo.Device = renderManager->GetDevice();
    initInfo.CommandQueue = renderManager->GetCommandQueue();
    initInfo.NumFramesInFlight = 2;
    initInfo.RTVFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
    initInfo.DSVFormat = DXGI_FORMAT_UNKNOWN;
    initInfo.UserData = renderManager;

    initInfo.SrvDescriptorAllocFn = [](ImGui_ImplDX12_InitInfo* info, D3D12_CPU_DESCRIPTOR_HANDLE* out_cpu_desc_handle, D3D12_GPU_DESCRIPTOR_HANDLE* out_gpu_desc_handle)
    {
        auto* renderManager = static_cast<EngineCore::Render::RenderManager*>(info->UserData);
        assert(renderManager);

        const unsigned int srvIndex = renderManager->CreateShaderResourceView(nullptr);

        D3D12_CPU_DESCRIPTOR_HANDLE cpuHandle = renderManager->GetSRVDescriptorCPUHandle();
        const unsigned int descriptorSize = renderManager->GetDevice()->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        cpuHandle.ptr += static_cast<SIZE_T>(descriptorSize) * srvIndex;

        *out_cpu_desc_handle = cpuHandle;
        *out_gpu_desc_handle = renderManager->GetShaderResourceViewHandle(srvIndex);
    };

    initInfo.SrvDescriptorFreeFn = [](ImGui_ImplDX12_InitInfo* info, D3D12_CPU_DESCRIPTOR_HANDLE cpu_desc_handle, D3D12_GPU_DESCRIPTOR_HANDLE gpu_desc_handle)
    {
        (void)gpu_desc_handle;

        auto* renderManager = static_cast<EngineCore::Render::RenderManager*>(info->UserData);
        assert(renderManager);

        const unsigned int srvIndex = renderManager->GetShaderResourceViewIndex(cpu_desc_handle);
        renderManager->ReleaseShaderResourceView(srvIndex);
    };

    initInfo.SrvDescriptorHeap = renderManager->GetSRVDescriptorHeap();
    if (!ImGui_ImplDX12_Init(&initInfo)) {
        throw std::runtime_error("ImGui_ImplDX12_Init failed");
    }
}

void ImGuiController::BeginFrame(bool drawDockspace) {
    ImGui_ImplDX12_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    ImGuizmo::BeginFrame();

    if (drawDockspace) {
        DrawDockspace();
    }
}

void ImGuiController::EndFrame() {

    auto renderManager = EngineCore::Render::RenderManager::GetInstance();

    ImGui::Render();

    ID3D12DescriptorHeap* heaps[] = { renderManager->GetSRVDescriptorHeap() };
    renderManager->GetGraphicsCommandList()->SetDescriptorHeaps(1, heaps);

    ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), renderManager->GetGraphicsCommandList());

    ImGuiIO& io = ImGui::GetIO();
    if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable) {
        ImGui::UpdatePlatformWindows();
        ImGui::RenderPlatformWindowsDefault();
    }

    // 新設されたビューポートや別ウィンドウへのフォーカス移動にも追従して IME 状態を揃える
    SyncAllViewportImeStates();
}

void ImGuiController::Finalize() {
    if (s_ImeSync.lastActiveHwnd) {
        EngineCore::Input::CancelImeComposition(s_ImeSync.lastActiveHwnd);
    }
    s_ImeSync.enabledByHwnd.clear();
    s_ImeSync.lastActiveId = 0;
    s_ImeSync.lastActiveHwnd = nullptr;
    ImGui_ImplDX12_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
}

void ImGuiController::DrawDockspace() {
    ImGuiViewport* mainViewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(mainViewport->WorkPos);
    ImGui::SetNextWindowSize(mainViewport->WorkSize);

    ImGui::Begin("DockSpace", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_NoBackground);

    m_DockspaceID = ImGui::GetID("DockSpace");
    if (m_PendingBuildDefaultLayout) {
        m_PendingBuildDefaultLayout = false;
        BuildDefaultDockLayout();
    }
    ImGuiDockNodeFlags dockspaceFlags = ImGuiDockNodeFlags_PassthruCentralNode;
    ImGui::DockSpace(m_DockspaceID, ImVec2(0.0f, 0.0f), dockspaceFlags);

    ImGui::End();
}

void ImGuiController::BuildDefaultDockLayout() {
    if (m_DockspaceID == 0) {
        return;
    }

    ImGuiViewport* mainViewport = ImGui::GetMainViewport();
    ImVec2 size = mainViewport->WorkSize;
    if (size.x <= 0.0f || size.y <= 0.0f) {
        size = ImVec2(1280.0f, 720.0f);
    }

    ImGui::DockBuilderRemoveNode(m_DockspaceID);
    ImGui::DockBuilderAddNode(m_DockspaceID, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(m_DockspaceID, size);

    ImGuiID dockMain = m_DockspaceID;
    ImGuiID dockLeft = ImGui::DockBuilderSplitNode(dockMain, ImGuiDir_Left, 0.20f, nullptr, &dockMain);
    ImGuiID dockRight = ImGui::DockBuilderSplitNode(dockMain, ImGuiDir_Right, 0.25f, nullptr, &dockMain);
    ImGuiID dockBottom = ImGui::DockBuilderSplitNode(dockMain, ImGuiDir_Down, 0.28f, nullptr, &dockMain);

    ImGui::DockBuilderDockWindow(m_DefaultDockLabels.hierarchy.c_str(), dockLeft);
    ImGui::DockBuilderDockWindow(m_DefaultDockLabels.inspector.c_str(), dockRight);
    ImGui::DockBuilderDockWindow(m_DefaultDockLabels.project.c_str(), dockBottom);
    ImGui::DockBuilderDockWindow(m_DefaultDockLabels.log.c_str(), dockBottom);
    ImGui::DockBuilderDockWindow(m_DefaultDockLabels.sceneView.c_str(), dockMain);
    ImGui::DockBuilderDockWindow(m_DefaultDockLabels.gameView.c_str(), dockMain);

    ImGui::DockBuilderFinish(m_DockspaceID);
}

void ImGuiController::ApplyProjectLayout(const std::filesystem::path& projectSettingsDir) {
    ImGui::ClearIniSettings();
    if (m_DockspaceID != 0) {
        ImGui::DockBuilderRemoveNode(m_DockspaceID);
    }

    std::error_code ec;
    const std::filesystem::path projectIni = projectSettingsDir / "imgui.ini";
    if (!projectSettingsDir.empty() && std::filesystem::is_regular_file(projectIni, ec)) {
        const std::string iniUtf8 = Editor::FileOperations::PathToUtf8(projectIni);
        ImGui::LoadIniSettingsFromDisk(iniUtf8.c_str());
        m_PendingBuildDefaultLayout = false;
        ImGui::GetIO().WantSaveIniSettings = false;
        return;
    }

    const std::string engineRoot = EngineCore::ResourcePath::GetEngineRoot();
    if (!engineRoot.empty()) {
        const std::filesystem::path defaultIni =
            Editor::FileOperations::PathFromUtf8(engineRoot) / "Settings" / "default_imgui.ini";
        if (std::filesystem::is_regular_file(defaultIni, ec)) {
            const std::string iniUtf8 = Editor::FileOperations::PathToUtf8(defaultIni);
            ImGui::LoadIniSettingsFromDisk(iniUtf8.c_str());
            m_PendingBuildDefaultLayout = false;
            ImGui::GetIO().WantSaveIniSettings = false;
            return;
        }
    }

    m_PendingBuildDefaultLayout = true;
    ImGui::GetIO().WantSaveIniSettings = false;
}

void ImGuiController::SaveLayoutToCurrentProject(const std::filesystem::path& projectSettingsDir) {
    if (projectSettingsDir.empty()) {
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories(projectSettingsDir, ec);
    const std::filesystem::path projectIni = projectSettingsDir / "imgui.ini";
    const std::string iniUtf8 = Editor::FileOperations::PathToUtf8(projectIni);
    ImGui::SaveIniSettingsToDisk(iniUtf8.c_str());
    ImGui::GetIO().WantSaveIniSettings = false;
}

void ImGuiController::SaveLayoutIfWanted(const std::filesystem::path& projectSettingsDir) {
    ImGuiIO& io = ImGui::GetIO();
    if (io.WantSaveIniSettings) {
        SaveLayoutToCurrentProject(projectSettingsDir);
    }
}

void ImGuiController::ResetLayout() {
    ImGui::ClearIniSettings();
    if (m_DockspaceID != 0) {
        ImGui::DockBuilderRemoveNode(m_DockspaceID);
    }
    m_PendingBuildDefaultLayout = true;
}


extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

LRESULT ImGuiController::WindowProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    return ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam);
}
