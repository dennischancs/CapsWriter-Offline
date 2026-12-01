// Entry point — no console window, DPI-aware, COM initialized inside App.
//
// Build:
//   cmake -B build -G "Visual Studio 17 2022" -A x64
//   cmake --build build --config Release

// Work around WinMain macro that windows.h defines under UNICODE.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#ifdef WinMain
#undef WinMain
#endif

#include "app/capswriter_app.h"

#include <memory>

int WINAPI WinMain(HINSTANCE /*hInst*/,
                   HINSTANCE /*hPrev*/,
                   LPWSTR    /*lpCmd*/,
                   int       nCmdShow) {
    // DPI awareness — call before any HWND creation. Coarse-grained here;
    // MainWindow::Create will refine to PER_MONITOR_AWARE_V2.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_SYSTEM_AWARE);

    auto app = std::make_unique<CapsWriterApp>();
    return app->Run(nCmdShow);
}
