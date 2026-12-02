#include "tray/tray_menu.h"

int TrayMenu::Show(HWND owner, POINT anchor, bool has_close_preference) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return 0;

    AppendMenuW(menu, MF_STRING, kShowMain, L"显示批量转录");
    SetMenuDefaultItem(menu, kShowMain, FALSE);
    AppendMenuW(menu, MF_STRING, kAbout, L"关于 CapsWriter");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kOpenLogs, L"打开日志目录");
    AppendMenuW(menu, MF_STRING, kOpenHotwords, L"打开热词文件");
    AppendMenuW(menu, MF_STRING | (has_close_preference ? MF_ENABLED : MF_GRAYED),
                kAskOnClose, L"下次关闭再询问");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kQuit, L"退出");

    SetForegroundWindow(owner);
    const int selected = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
                                          anchor.x, anchor.y, owner, nullptr);
    // Let Explorer dismiss the menu cleanly and accept the next invocation.
    PostMessageW(owner, WM_NULL, 0, 0);
    DestroyMenu(menu);
    return selected;
}
