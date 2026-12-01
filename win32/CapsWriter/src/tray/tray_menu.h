#pragma once

#include "tray/tray_controller.h"
#include <functional>

// TrayMenu wraps TrackPopupMenuW on a hidden popup HWND so we don't need
// a separate HWND subclass for the menu.
class TrayMenu {
public:
    TrayMenu() = default;

    // Build and show popup menu at current cursor position.
    // Returns the selected WM_COMMAND ID or 0 if dismissed.
    int Show(HWND owner, HWND tray_hwnd);

private:
    // Menu item definitions. Command IDs start at WM_USER + 200.
    static constexpr int kShowMain  = 200;
    static constexpr int kAbout     = 201;
    static constexpr int kSep1      = 0;
    static constexpr int kDictation = 210;
    static constexpr int kMicStatus = 211;
    static constexpr int kSep2      = 0;
    static constexpr int kOpenLogs  = 220;
    static constexpr int kOpenHotwords = 221;
    static constexpr int kSep3      = 0;
    static constexpr int kQuit      = 230;
};
