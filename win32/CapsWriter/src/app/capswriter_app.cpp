#include "app/capswriter_app.h"
#include "window/main_window.h"
#include "tray/tray_controller.h"

#include <ole32.h>
#include <shellapi.h>

CapsWriterApp::CapsWriterApp() = default;
CapsWriterApp::~CapsWriterApp() = default;

HRESULT CapsWriterApp::Initialize() {
    // COM for Shell_NotifyIconW (tray uses Shell subsystem).
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    // RPC_E_CHANGED_MODE means someone else already initialized with a different apartment model;
    // we can still run — tray doesn't strictly require STA.
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) {
        return hr;
    }

    main_window_ = std::make_unique<MainWindow>();
    if (!main_window_->Create()) {
        CoUninitialize();
        return E_FAIL;
    }

    tray_ = std::make_unique<TrayController>();
    tray_->Create(main_window_->hwnd());

    running_ = true;
    return S_OK;
}

void CapsWriterApp::Shutdown() {
    tray_.reset();
    if (main_window_) main_window_->Destroy();
    CoUninitialize();
    running_ = false;
}

int CapsWriterApp::Run(int n_cmd_show) {
    HRESULT hr = Initialize();
    if (FAILED(hr)) return -1;

    main_window_->Show(n_cmd_show);

    int exit_code = MessageLoop();

    Shutdown();
    return exit_code;
}

int CapsWriterApp::MessageLoop() {
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        // WM_QUIT gets msg.message == WM_QUIT → GetMessageW returns 0 → exit loop.
        if (msg.message == WM_QUIT) break;

        // Tray callback handling — translate tray message before dispatching.
        if (tray_ && msg.message == tray_->callback_message()) {
            OnTrayMessage(msg.wParam, msg.lParam);
            continue;
        }

        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}

LRESULT CapsWriterApp::OnTrayMessage(WPARAM wparam, LPARAM lparam) {
    UINT uID = static_cast<UINT>(wparam);
    UINT event = LOWORD(lparam);

    if (event == WM_RBUTTONUP && main_window_ && main_window_->hwnd()) {
        // Phase 1: TrackPopupMenuW here. Phase 0: just toggle visibility.
        if (main_window_->IsVisible()) {
            main_window_->Hide();
        } else {
            main_window_->Show(SW_RESTORE);
            SetForegroundWindow(main_window_->hwnd());
        }
    }
    return 0;
}
