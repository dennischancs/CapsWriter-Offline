#include "window/settings_window.h"
#include <algorithm>

static constexpr float kPad = 16.0f;
static constexpr float kGap = 8.0f;
static constexpr float kRowH = 28.0f;
static constexpr float kLabelH = 20.0f;
static constexpr float kEditW = 200.0f;

SettingsWindow::SettingsWindow() {
    // Two tabs — filled with lambda paint stubs.
    tabs.tabs.push_back({ L"client", [](D2DRenderer&, const Theme&) {} });
    tabs.tabs.push_back({ L"server", [](D2DRenderer&, const Theme&) {} });
    tabs.header_h = 34.0f;

    addr_edit.placeholder = L"127.0.0.1";
    port_edit.placeholder = L"6016";
    hold_mode_cb.label = L"按住键触发听写";
    hold_mode_cb.checked = true;
    log_dir_edit.placeholder = L"%LOCALAPPDATA%\\CapsWriter\\Logs";

    save_btn.text = L"保存";
    save_btn.is_primary = true;
    refresh_btn.text = L"刷新";
}

void SettingsWindow::Layout() {
    tabs.bounds = bounds;
    tabs.Layout();

    float y = bounds.top + kPad + tabs.header_h + kLabelH;
    float x = bounds.left + kPad;
    float w = bounds.right - bounds.left - 2 * kPad;

    // addr
    addr_edit.bounds = D2D1::RectF(x + 120.0f, y, x + 120.0f + kEditW, y + kRowH);
    y += kRowH + kGap;

    // port
    port_edit.bounds = D2D1::RectF(x + 120.0f, y, x + 120.0f + kEditW, y + kRowH);
    y += kRowH + kGap;

    // hold mode
    hold_mode_cb.bounds = D2D1::RectF(x, y, x + 400.0f, y + kRowH);
    y += kRowH + kGap;

    // log dir
    log_dir_edit.bounds = D2D1::RectF(x + 120.0f, y, x + w, y + kRowH);
    y += kRowH + 2 * kGap;

    // buttons
    save_btn.bounds = D2D1::RectF(x, y, x + 100.0f, y + kRowH);
    refresh_btn.bounds = D2D1::RectF(x + 100.0f + kGap, y,
                                      x + 100.0f + kGap + 100.0f, y + kRowH);
}

void SettingsWindow::Paint(D2DRenderer& r, const Theme& t) {
    if (!r.valid()) return;

    // Background.
    r.FillRectangle(bounds, t.panel);
    r.DrawRectangle(bounds, t.panel_border, 1.0f);

    tabs.Paint(r, t);

    // Labels — "现在这样跑" header + 字段名 for client tab.
    float y = bounds.top + kPad + tabs.header_h;
    float x = bounds.left + kPad;

    RectF header = D2D1::RectF(x, y, x + 400.0f, y + 20.0f);
    r.DrawText(L"现在这样跑", L"Segoe UI Semibold", 14.0f, t.text_primary,
               header, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    y += 26.0f;

    RectF group = D2D1::RectF(x, y - 8.0f, bounds.right - kPad, bounds.bottom - kPad);
    r.FillRectangle(group, t.background);
    r.DrawRectangle(group, t.panel_border, 1.0f);

    float gy = group.top + 16.0f;
    r.DrawText(L"连接", L"Segoe UI Semibold", 12.0f, t.text_primary,
               D2D1::RectF(x + 10.0f, gy - 2.0f, x + 200.0f, gy + 16.0f),
               DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    gy += 16.0f + kLabelH;

    r.DrawText(L"服务端地址", L"Segoe UI", 12.0f, t.text_primary,
               D2D1::RectF(x + 10.0f, gy, x + 120.0f, gy + kRowH),
               DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    addr_edit.Paint(r, t);
    gy += kRowH + kGap;

    r.DrawText(L"端口", L"Segoe UI", 12.0f, t.text_primary,
               D2D1::RectF(x + 10.0f, gy, x + 120.0f, gy + kRowH),
               DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    port_edit.Paint(r, t);
    gy += kRowH + kGap;

    hold_mode_cb.Paint(r, t);
    gy += kRowH + 2 * kGap;

    r.DrawText(L"输出", L"Segoe UI Semibold", 12.0f, t.text_primary,
               D2D1::RectF(x + 10.0f, gy - 2.0f, x + 200.0f, gy + 16.0f),
               DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    gy += 16.0f + kLabelH;

    r.DrawText(L"日志目录", L"Segoe UI", 12.0f, t.text_primary,
               D2D1::RectF(x + 10.0f, gy, x + 120.0f, gy + kRowH),
               DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    log_dir_edit.Paint(r, t);
    gy += kRowH + 2 * kGap;

    refresh_btn.Paint(r, t);
    save_btn.Paint(r, t);
}

bool SettingsWindow::DispatchMouseDown(PointF p) {
    if (tabs.OnMouseDown(p)) return true;
    return save_btn.OnMouseDown(p) || refresh_btn.OnMouseDown(p) ||
           addr_edit.OnMouseDown(p) || port_edit.OnMouseDown(p) ||
           hold_mode_cb.OnMouseDown(p) || log_dir_edit.OnMouseDown(p);
}
bool SettingsWindow::DispatchMouseUp(PointF p) {
    return save_btn.OnMouseUp(p) || refresh_btn.OnMouseUp(p) ||
           addr_edit.OnMouseUp(p) || port_edit.OnMouseUp(p) ||
           hold_mode_cb.OnMouseUp(p) || log_dir_edit.OnMouseUp(p);
}
bool SettingsWindow::DispatchMouseMove(PointF p) {
    return addr_edit.OnMouseMove(p) || port_edit.OnMouseMove(p) ||
           log_dir_edit.OnMouseMove(p);
}
bool SettingsWindow::DispatchMouseWheel(float delta, PointF p) {
    return false;
}
bool SettingsWindow::DispatchKeyDown(UINT vk) {
    return addr_edit.OnKeyDown(vk) || port_edit.OnKeyDown(vk) ||
           log_dir_edit.OnKeyDown(vk);
}
bool SettingsWindow::DispatchChar(UINT ch) {
    return addr_edit.OnChar(ch) || port_edit.OnChar(ch) ||
           log_dir_edit.OnChar(ch);
}
