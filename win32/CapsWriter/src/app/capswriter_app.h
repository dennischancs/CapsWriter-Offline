#pragma once

#include <windows.h>
#include <memory>

class MainWindow;
class TrayController;

class CapsWriterApp {
public:
    CapsWriterApp();
    ~CapsWriterApp();

    // Lifecycle — called from WinMain.
    int Run(int n_cmd_show);

private:
    HRESULT Initialize();
    void Shutdown();

    // Main loop wrapper (PumpMessage + TranslateMessage + DispatchMessage).
    int MessageLoop();

    // Tray callback handling — forwards to main window.
    LRESULT OnTrayMessage(WPARAM wparam, LPARAM lparam);

    std::unique_ptr<MainWindow> main_window_;
    std::unique_ptr<TrayController> tray_;

    bool running_ = false;
};
