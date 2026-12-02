// main.cpp — entry point for CapsWriter Win32++ GUI.
// CRITICAL: wxx_setup.h MUST be included first — it defines macros, CObject, windows.h
// that Win32++ classes depend on. Omitting it causes runtime crashes.
#include "wxx_setup.h"
#include "wxx_frame.h"
#include <commctrl.h>
#include <fstream>

#include "window/main_frame.h"
#include "app/capswriter_app.h"

class CCapsWriterWinApp : public Win32xx::CWinApp {
public:
    CMainFrame m_frame;

    virtual BOOL InitInstance() override {
        // DPI awareness — must be before any window creation.
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

        // Register Common Controls (tab, progressbar, listview, comboboxex, standard).
        INITCOMMONCONTROLSEX icc = { sizeof(icc),
            ICC_TAB_CLASSES | ICC_PROGRESS_CLASS | ICC_LISTVIEW_CLASSES |
            ICC_STANDARD_CLASSES | ICC_BAR_CLASSES };
        InitCommonControlsEx(&icc);

        // Set singleton so MainFrame can access it via GetInstance().
        CapsWriterApp::SetInstance(&app);

        // Resolve backend paths + refresh models.
        app.ResolveToolPaths();
        app.RefreshModels();

        // Create frame — creates top-level window + sends WM_CREATE (OnCreate).
        m_frame.Create();

        // Make visible.
        m_frame.ShowWindow(SW_SHOW);
        m_frame.UpdateWindow();

        return TRUE;
    }

    CapsWriterApp app;
};

int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR, int) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);

    try {
        CCapsWriterWinApp app;
        return app.Run();
    }
    catch (const Win32xx::CException& e) {
        std::wstring msg = e.GetText();
        MessageBoxW(nullptr, msg.c_str(), L"CapsWriter Error", MB_ICONERROR);
    }
    catch (const std::exception& e) {
        MessageBoxA(nullptr, e.what(), "CapsWriter Error", MB_ICONERROR);
    }
    catch (...) {
        MessageBoxW(nullptr, L"Unknown exception", L"CapsWriter Error", MB_ICONERROR);
    }
    return 1;
}
