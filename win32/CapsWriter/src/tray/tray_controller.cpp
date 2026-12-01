#include "tray/tray_controller.h"
#include <shellapi.h>

TrayController::~TrayController() {
    Destroy();
}

bool TrayController::Create(HWND owner_hwnd) {
    if (owner_hwnd == nullptr) return false;

    nid_ = {};
    nid_.cbSize  = sizeof(NOTIFYICONDATAW);
    nid_.hWnd    = owner_hwnd;
    nid_.uID     = 1;
    nid_.uFlags  = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid_.hIcon   = LoadIconW(nullptr, IDI_APPLICATION);
    nid_.uCallbackMessage = kBaseMsg;

    // Tooltip text (63 chars max).
    wcsncpy_s(nid_.szTip, L"CapsWriter", _TRUNCATE);

    BOOL ok = Shell_NotifyIconW(NIM_ADD, &nid_);
    if (!ok) {
        nid_ = {};
        return false;
    }
    callback_msg_ = kBaseMsg;
    return true;
}

void TrayController::Destroy() {
    if (nid_.cbSize != sizeof(NOTIFYICONDATAW)) return;
    Shell_NotifyIconW(NIM_DELETE, &nid_);
    nid_ = {};
    callback_msg_ = 0;
}
