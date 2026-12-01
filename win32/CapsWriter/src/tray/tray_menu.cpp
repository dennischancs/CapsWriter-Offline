#include "tray/tray_menu.h"
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <string>

int TrayMenu::Show(HWND owner, HWND tray_hwnd) {
    POINT pt = {};
    GetCursorPos(&pt);

    HMENU hmenu = CreatePopupMenu();

    // "显示主窗口"
    AppendMenuW(hmenu, MF_STRING, kShowMain, L"显示主窗口");
    AppendMenuW(hmenu, MF_STRING, kAbout,    L"关于 CapsWriter");
    AppendMenuW(hmenu, MF_SEPARATOR, 0, nullptr);

    // 听写状态 + 麦克风状态 (disabled, informational).
    AppendMenuW(hmenu, MF_STRING | MF_GRAYED, kDictation,
        L"听写：按住 CapsLock 说话");
    AppendMenuW(hmenu, MF_STRING | MF_GRAYED, kMicStatus,
        L"麦克风：已就绪");
    AppendMenuW(hmenu, MF_SEPARATOR, 0, nullptr);

    AppendMenuW(hmenu, MF_STRING, kOpenLogs, L"打开日志目录");
    AppendMenuW(hmenu, MF_STRING, kOpenHotwords, L"打开热词文件");
    AppendMenuW(hmenu, MF_SEPARATOR, 0, nullptr);

    AppendMenuW(hmenu, MF_STRING, kQuit, L"退出");

    UINT selected = TrackPopupMenu(
        hmenu,
        TPM_RETURNCMD | TPM_RIGHTBUTTON,
        pt.x, pt.y,
        0,
        tray_hwnd,
        nullptr
    );
    DestroyMenu(hmenu);
    return static_cast<int>(selected);
}
