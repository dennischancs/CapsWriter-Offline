#pragma once

#include <windows.h>
#include <memory>
#include <string>
#include <vector>

class MainWindow;
class TrayController;
class ProcessManager;

class CapsWriterApp {
public:
    CapsWriterApp();
    ~CapsWriterApp();

    // Lifecycle — called from WinMain.
    int Run(int n_cmd_show);

    // PostMessage target — controls call this to schedule UI updates from worker threads.
    static constexpr UINT WM_APP_LOG     = WM_USER + 200;
    static constexpr UINT WM_APP_EXIT    = WM_USER + 201;
    static constexpr UINT WM_APP_PROGRESS= WM_USER + 202;
    static constexpr UINT WM_APP_LAMP    = WM_USER + 203;
    static constexpr UINT WM_APP_HEADER  = WM_USER + 204;
    static constexpr UINT WM_APP_STATUS  = WM_USER + 205;
    static constexpr UINT WM_APP_REFRESH_MODELS = WM_USER + 206;
    static constexpr UINT WM_APP_OPEN_LICENSE  = WM_USER + 207;
    static constexpr UINT WM_APP_OPEN_LOG_DIR  = WM_USER + 208;
    static constexpr UINT WM_APP_OPEN_HOTWORDS = WM_USER + 209;
    static constexpr UINT WM_APP_START_BATCH   = WM_USER + 210;
    static constexpr UINT WM_APP_STOP_BATCH    = WM_USER + 211;

    // Command handlers (called from TrayMenu or button callbacks on the UI thread).
    void OnTrayShowMain();
    void OnTrayOpenLogDir();
    void OnTrayOpenHotwords();
    void OnTrayQuit();
    void OnOpenLicense();

    // Model refresh — scans models/ dir.
    void RefreshModels();

    // Start / Stop batch transcription — called by start_btn / stop_btn.
    void StartBatch();
    void StopBatch();

    // Port probe — non-blocking, runs on own thread.
    bool WaitForPort(uint16_t port, int timeout_ms = 180000);

private:
    HRESULT Initialize();
    void Shutdown();

    int MessageLoop();

    // Tray callback handling — forwards to main window.
    LRESULT OnTrayMessage(WPARAM wparam, LPARAM lparam);

    // Top-level message handler — App-level messages go here.
    void HandleAppMessage(UINT msg, WPARAM wparam, LPARAM lparam);

    // Build project root (exe directory).
    std::wstring ProjectRoot() const;

    std::unique_ptr<MainWindow> main_window_;
    std::unique_ptr<TrayController> tray_;

    // Process managers — one for prepare (start_server), one for batch.
    std::unique_ptr<ProcessManager> server_proc_;
    std::unique_ptr<ProcessManager> batch_proc_;

    std::wstring root_dir_;

    bool running_ = false;
};
