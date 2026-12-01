// Entry point — no console window, DPI-aware, COM initialized inside App.
//
// Build:
//   cmake -B build -G "Visual Studio 17 2022" -A x64
//   cmake --build build --config Release

#include "app/capswriter_app.h"

#include <windows.h>
#include <memory>

// Use wWinMain — Windows.h under UNICODE #define WinMain wWinMain, and MSVC
// CRT start code looks for wWinMain in UNICODE builds.
int WINAPI wWinMain(HINSTANCE /*hInst*/,
                    HINSTANCE /*hPrev*/,
                    LPWSTR    /*lpCmd*/,
                    int       nCmdShow) {
    // DPI awareness — call before any HWND creation. Coarse-grained here;
    // MainWindow::Create will refine to PER_MONITOR_AWARE_V2.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_SYSTEM_AWARE);

    auto app = std::make_unique<CapsWriterApp>();
    return app->Run(nCmdShow);
}
