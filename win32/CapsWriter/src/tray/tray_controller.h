#pragma once

#include <windows.h>
#include <shellapi.h>
class TrayController {
public:
    TrayController() = default;
    ~TrayController();

    bool Create(HWND owner_hwnd);   // Shell_NotifyIconW(NIM_ADD)
    void Destroy();                 // Shell_NotifyIconW(NIM_DELETE)
    POINT MenuAnchor() const noexcept;

    // Return NIF flags + callback message used by owner window.
    UINT callback_message() const noexcept { return callback_msg_; }
    bool created() const noexcept { return nid_.cbSize == sizeof(NOTIFYICONDATAW); }
    bool version_four() const noexcept { return version_four_; }

private:
    NOTIFYICONDATAW nid_ = {};
    UINT callback_msg_ = 0;
    bool version_four_ = false;
    static constexpr UINT kBaseMsg = WM_USER + 100;
};
