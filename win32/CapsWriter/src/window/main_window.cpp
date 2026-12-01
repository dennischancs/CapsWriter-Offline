#include "window/main_window.h"
#include "renderer/d2d_renderer.h"
#include "theme/theme.h"
#include "window/batch_window.h"
#include "window/settings_window.h"

#include <windowsx.h>
#include "tray/tray_controller.h"
#include "ui/drag_drop.h"

#include <d2d1.h>
#include <dwrite.h>
#include <shcore.h>
#include <shellscalingapi.h>
#include <cmath>
#include <string>
#include <cassert>

namespace {
const wchar_t kWindowClass[]  = L"CapsWriter.MainWindow";
const wchar_t kWindowTitle[]  = L"CapsWriter";
const int     kDefaultWidth   = 860;
const int     kDefaultHeight  = 620;
const int     kMinWidth       = 760;
const int     kMinHeight      = 520;
}

MainWindow::MainWindow()
    : renderer_(std::make_unique<D2DRenderer>())
    , theme_(Theme::Light())
    , batch_(std::make_unique<BatchWindow>())
    , settings_(std::make_unique<SettingsWindow>()) {}

MainWindow::~MainWindow() {
    Destroy();
}

bool MainWindow::Create() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    WNDCLASSEXW wc = {};
    wc.cbSize        = sizeof(WNDCLASSEXW);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = WindowProc;
    wc.hInstance     = GetModuleHandleW(nullptr);
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kWindowClass;
    wc.hIconSm       = wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);

    RegisterClassExW(&wc);

    int screen_w = GetSystemMetrics(SM_CXSCREEN);
    int screen_h = GetSystemMetrics(SM_CYSCREEN);
    int x = std::max(0, (screen_w - kDefaultWidth) / 2);
    int y = std::max(0, (screen_h - kDefaultHeight) / 2);

    hwnd_ = CreateWindowExW(
        0, kWindowClass, kWindowTitle,
        WS_OVERLAPPEDWINDOW,
        x, y, kDefaultWidth, kDefaultHeight,
        nullptr, nullptr, GetModuleHandleW(nullptr), this
    );
    if (!hwnd_) return false;

    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));

    if (FAILED(renderer_->Initialize(hwnd_))) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
        return false;
    }

    // Layout pages to initial client rect.
    OnSize();

    // Register drag-drop for whole window — drops flow to active page.
    // Target is leaked on purpose (owned by OLE refcount; RevokeDragDrop clears when hwnd destroyed).
    auto* drop_target = new D2DDropTarget([this](const std::wstring& path) {
        // Only BatchWindow consumes drops.
        if (batch_ && active_page_ == 0) {
            batch_->path_edit.text = path;
            batch_->path_edit.caret_pos = batch_->path_edit.text.size();
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
    });
    RegisterDragDrop(hwnd_, drop_target);

    return true;
}

void MainWindow::Show(int n_cmd_show) {
    if (hwnd_) ShowWindow(hwnd_, n_cmd_show);
}

void MainWindow::Hide() {
    if (hwnd_) ShowWindow(hwnd_, SW_HIDE);
}

bool MainWindow::IsVisible() const noexcept {
    return hwnd_ && IsWindowVisible(hwnd_);
}

void MainWindow::Destroy() {
    if (hwnd_) {
        RevokeDrop(hwnd_);
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

PointF MainWindow::ClientPoint(LPARAM lparam) const {
    POINT pt = { GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
    // DPI → DIPs.
    FLOAT dpi = static_cast<FLOAT>(GetDpiForWindow(hwnd_));
    FLOAT scale = dpi / 96.0f;
    return D2D1::Point2F(pt.x / scale, pt.y / scale);
}

LRESULT MainWindow::HandleMessage(UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
    case WM_PAINT:
        OnPaint();
        return 0;

    case WM_SIZE:
        OnSize();
        return 0;

    case WM_DPICHANGED:
        OnDpiChanged();
        return 0;

    case WM_CLOSE:
        if (!OnClose()) DestroyWindow(hwnd_);
        return 0;

    case WM_DESTROY:
        RevokeDrop(hwnd_);
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
        return 0;

    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lparam);
        mmi->ptMinTrackSize.x = kMinWidth;
        mmi->ptMinTrackSize.y = kMinHeight;
        return 0;
    }

    case WM_LBUTTONDOWN: {
        auto p = ClientPoint(lparam);
        if (active_page_ == 0 && batch_) {
            if (batch_->DispatchMouseDown(p)) return 0;
        } else if (active_page_ == 1 && settings_) {
            if (settings_->DispatchMouseDown(p)) return 0;
        }
        return DefWindowProcW(hwnd_, msg, wparam, lparam);
    }
    case WM_LBUTTONUP: {
        auto p = ClientPoint(lparam);
        if (active_page_ == 0 && batch_) {
            if (batch_->DispatchMouseUp(p)) return 0;
        } else if (active_page_ == 1 && settings_) {
            if (settings_->DispatchMouseUp(p)) return 0;
        }
        return DefWindowProcW(hwnd_, msg, wparam, lparam);
    }
    case WM_MOUSEMOVE: {
        auto p = ClientPoint(lparam);
        if (active_page_ == 0 && batch_) batch_->DispatchMouseMove(p);
        else if (active_page_ == 1 && settings_) settings_->DispatchMouseMove(p);
        return DefWindowProcW(hwnd_, msg, wparam, lparam);
    }
    case WM_MOUSEWHEEL: {
        float delta = static_cast<float>(GET_WHEEL_DELTA_WPARAM(wparam));
        POINT pt = {};
        GetCursorPos(&pt);
        ScreenToClient(hwnd_, &pt);
        auto p = ClientPoint(MAKELPARAM(pt.x, pt.y));
        if (active_page_ == 0 && batch_) {
            if (batch_->DispatchMouseWheel(delta, p)) return 0;
        } else if (active_page_ == 1 && settings_) {
            if (settings_->DispatchMouseWheel(delta, p)) return 0;
        }
        return 0;
    }
    case WM_KEYDOWN: {
        if (active_page_ == 0 && batch_) {
            if (batch_->DispatchKeyDown(static_cast<UINT>(wparam))) return 0;
        } else if (active_page_ == 1 && settings_) {
            if (settings_->DispatchKeyDown(static_cast<UINT>(wparam))) return 0;
        }
        return DefWindowProcW(hwnd_, msg, wparam, lparam);
    }
    case WM_CHAR: {
        if (active_page_ == 0 && batch_) {
            if (batch_->DispatchChar(static_cast<UINT>(wparam))) return 0;
        } else if (active_page_ == 1 && settings_) {
            if (settings_->DispatchChar(static_cast<UINT>(wparam))) return 0;
        }
        return DefWindowProcW(hwnd_, msg, wparam, lparam);
    }

    default:
        return DefWindowProcW(hwnd_, msg, wparam, lparam);
    }
}

void MainWindow::OnPaint() {
    PAINTSTRUCT ps;
    BeginPaint(hwnd_, &ps);
    EndPaint(hwnd_, &ps);

    if (!renderer_ || !renderer_->valid()) return;

    renderer_->BeginDraw();
    renderer_->Clear(theme_.background);

    // Page header + switch (Batch / Settings tabs).
    RECT rc;
    GetClientRect(hwnd_, &rc);
    FLOAT dpi = static_cast<FLOAT>(GetDpiForWindow(hwnd_));
    FLOAT scale = dpi / 96.0f;
    float cw = rc.right / scale;
    float ch = rc.bottom / scale;

    // Top header tabs (simplified — "批量转录" / "设置").
    float header_h = 34.0f;
    RectF header_bg = D2D1::RectF(0.0f, 0.0f, cw, header_h);
    renderer_->FillRectangle(header_bg, theme_.panel);
    renderer_->DrawRectangle(D2D1::RectF(0.0f, header_h - 1.0f, cw, header_h),
                              theme_.panel_border, 1.0f);

    float tab_w = 120.0f;
    float gap = 2.0f;
    float tab_y = 0.0f;

    auto paint_top_tab = [&](float x, std::wstring_view text, bool active) {
        RectF tab = D2D1::RectF(x, tab_y, x + tab_w, header_h);
        if (active) {
            renderer_->FillRectangle(tab, theme_.background);
            renderer_->DrawRectangle(D2D1::RectF(tab.left, tab.bottom - 2.0f, tab.right, tab.bottom),
                                     theme_.accent, 2.0f);
        } else {
            renderer_->FillRectangle(tab, theme_.panel);
        }
        RectF txt = tab;
        txt.left += 16.0f; txt.right -= 16.0f;
        txt.top += 4.0f;   txt.bottom -= 4.0f;
        renderer_->DrawText(std::wstring(text), L"Segoe UI", 13.0f,
            active ? theme_.text_primary : theme_.text_secondary,
            txt, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    };

    float x0 = 12.0f;
    paint_top_tab(x0, L"批量转录", active_page_ == 0);
    paint_top_tab(x0 + tab_w + gap, L"设置", active_page_ == 1);

    // Page content area.
    RectF page = D2D1::RectF(0.0f, header_h, cw, ch);

    if (active_page_ == 0 && batch_) {
        batch_->bounds = page;
        batch_->PaintInner(*renderer_, theme_);
        // Paint children controls — each widget paints itself.
        for (auto* c : batch_->controls()) if (c->visible) c->Paint(*renderer_, theme_);
    } else if (active_page_ == 1 && settings_) {
        settings_->bounds = page;
        settings_->Paint(*renderer_, theme_);
    }

    HRESULT hr = renderer_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::OnSize() {
    if (!renderer_ || !renderer_->valid()) return;

    RECT rc;
    GetClientRect(hwnd_, &rc);
    FLOAT dpi = static_cast<FLOAT>(GetDpiForWindow(hwnd_));
    FLOAT scale = dpi / 96.0f;
    float cw = rc.right / scale;
    float ch = rc.bottom / scale;

    float header_h = 34.0f;
    RectF page = D2D1::RectF(0.0f, header_h, cw, ch);

    if (batch_)    { batch_->bounds = page;    batch_->Layout(); }
    if (settings_) { settings_->bounds = page; settings_->Layout(); }

    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::OnDpiChanged() {
    if (renderer_ && FAILED(renderer_->RecreateTarget(hwnd_))) {}
    OnSize();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

bool MainWindow::OnClose() {
    // Phase 1 prompt: MessageBoxW with 缩小到托盘 / 退出 / 取消.
    int result = MessageBoxW(
        hwnd_,
        L"关闭主窗口会发生什么？\n\n"
        L"• 缩小到系统托盘 — 程序继续运行\n"
        L"• 退出程序\n\n"
        L"点击「是」缩小到托盘；「否」退出；「取消」不关闭。",
        L"关闭 CapsWriter",
        MB_YESNOCANCEL | MB_ICONQUESTION
    );
    if (result == IDCANCEL) return true;          // cancel close
    if (result == IDYES) { Hide(); return true; } // minimize to tray
    return false; // IDNO → quit
}

LRESULT CALLBACK MainWindow::WindowProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    MainWindow* self = GetFrom(hwnd);
    if (self) return self->HandleMessage(msg, wparam, lparam);
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

MainWindow* MainWindow::GetFrom(HWND hwnd) {
    auto ptr = GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    return reinterpret_cast<MainWindow*>(ptr);
}
