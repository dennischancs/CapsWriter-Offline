#pragma once

#include <windows.h>
#include <d2d1.h>
#include <memory>
#include "theme/theme.h"
#include "controls/control.h"

class D2DRenderer;
class BatchWindow;
class SettingsWindow;
class TrayController;

class MainWindow {
public:
    MainWindow();
    ~MainWindow();

    bool Create();
    void Show(int n_cmd_show);
    void Hide();
    bool IsVisible() const noexcept;
    void Destroy();

    HWND hwnd() const noexcept { return hwnd_; }

    D2DRenderer* renderer() { return renderer_.get(); }
    Theme* theme() { return &theme_; }

    BatchWindow*    batch()    { return batch_.get(); }
    SettingsWindow* settings() { return settings_.get(); }
    TrayController* tray()     { return tray_; }

    LRESULT HandleMessage(UINT msg, WPARAM wparam, LPARAM lparam);

private:
    void OnPaint();
    void OnSize();
    void OnDpiChanged();
    bool OnClose();

    // Hit-test against top-level page controls; returns offset in client rect.
    PointF ClientPoint(LPARAM lparam) const;

    static LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    static MainWindow* GetFrom(HWND hwnd);

    HWND hwnd_ = nullptr;
    std::unique_ptr<D2DRenderer> renderer_;
    Theme theme_;
    std::unique_ptr<BatchWindow>    batch_;
    std::unique_ptr<SettingsWindow> settings_;
    TrayController* tray_ = nullptr;

    // Which page is visible (0 = Batch, 1 = Settings).
    int active_page_ = 0;

    bool remember_close_ = false;
};
