#include "tray/tray_controller.h"
#include "app_icon.h"

TrayController::~TrayController() {
    Destroy();
}

bool TrayController::Create(HWND owner_hwnd) {
    if (owner_hwnd == nullptr) return false;
    if (created() && nid_.hWnd == owner_hwnd) return true;
    Destroy();

    nid_ = {};
    nid_.cbSize  = sizeof(NOTIFYICONDATAW);
    nid_.hWnd    = owner_hwnd;
    nid_.uID     = 1;
    nid_.uFlags  = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    nid_.hIcon   = LoadAppIcon(GetDpiForSystem(), true);
    nid_.uCallbackMessage = kBaseMsg;

    // Tooltip text (63 chars max).
    wcsncpy_s(nid_.szTip, L"CapsWriter", _TRUNCATE);

    BOOL ok = Shell_NotifyIconW(NIM_ADD, &nid_);
    if (!ok) {
        nid_ = {};
        return false;
    }
    nid_.uVersion = NOTIFYICON_VERSION_4;
    version_four_ = Shell_NotifyIconW(NIM_SETVERSION, &nid_) != FALSE;
    callback_msg_ = kBaseMsg;
    return true;
}

void TrayController::Destroy() {
    if (nid_.cbSize != sizeof(NOTIFYICONDATAW)) return;
    Shell_NotifyIconW(NIM_DELETE, &nid_);
    nid_ = {};
    callback_msg_ = 0;
    version_four_ = false;
}

POINT TrayController::MenuAnchor() const noexcept {
    POINT cursor{};
    const bool has_cursor = GetCursorPos(&cursor) != FALSE;
    NOTIFYICONIDENTIFIER icon{};
    icon.cbSize = sizeof(icon);
    icon.hWnd = nid_.hWnd;
    icon.uID = nid_.uID;

    RECT bounds{};
    if (SUCCEEDED(Shell_NotifyIconGetRect(&icon, &bounds)) &&
        (!has_cursor || !PtInRect(&bounds, cursor))) {
        // Keyboard requests should open next to the icon, wherever Explorer placed it.
        return {bounds.left, bounds.bottom};
    }
    return cursor;
}
