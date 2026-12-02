#pragma once

#include <windows.h>

class TrayMenu {
public:
    static int Show(HWND owner, POINT anchor, bool has_close_preference);

    // Command IDs — public so callers can switch on them.
    static constexpr int kShowMain      = 2000;
    static constexpr int kAbout         = 2001;
    static constexpr int kOpenLogs      = 2002;
    static constexpr int kOpenHotwords  = 2003;
    static constexpr int kAskOnClose    = 2004;
    static constexpr int kQuit          = 2005;
};
