#include "window/batch_window.h"
#include "shellcore/shellcore.h"
#include <algorithm>

static constexpr float kPad    = 16.0f;
static constexpr float kGap    = 8.0f;
static constexpr float kRowH   = 28.0f;
static constexpr float kLabelH = 22.0f;

BatchWindow::BatchWindow() {
    // Defaults match macOS BatchModel.
    recursive_cb.checked   = true;
    split_long_cb.checked  = true;
    force_cb.checked       = false;
    hidden_cb.checked      = false;
    start_server_cb.checked = true;
    stop_server_cb.checked = false;

    start_btn.text = L"开始转录";
    start_btn.is_primary = true;
    stop_btn.text = L"停止转录";
    stop_btn.enabled = false;

    browse_btn.text = L"打开";

    // Log level filter.
    log_level_cb.items = {
        { L"ALL",     L"所有日志" },
        { L"INFO",    L"信息" },
        { L"WARNING", L"警告" },
        { L"ERROR",   L"错误" },
    };
    log_level_cb.current_id = L"INFO";

    header_text = L"当前 0 / 总计 0";
    progress_text = L"空闲";
}

void BatchWindow::Layout() {
    // Called when bounds change. Positions all children relative to `bounds`.
    float x0 = bounds.left + kPad;
    float y0 = bounds.top + kPad;
    float w  = bounds.right - bounds.left - 2 * kPad;

    // ---- Row 0: 地址 [Edit] [打开] ----
    float row = y0;
    path_edit.bounds = D2D1::RectF(x0, row, x0 + w - 80.0f, row + kRowH);
    browse_btn.bounds = D2D1::RectF(path_edit.bounds.right + kGap, row,
                                     path_edit.bounds.right + 80.0f, row + kRowH);
    row += kRowH + kGap;

    // ---- "参数" group ----
    row += kLabelH;  // group label space (drawn by Paint)
    float param_row_y = row;
    const float col_w = w / 4.0f;

    recursive_cb.bounds  = D2D1::RectF(x0, row, x0 + col_w - kGap, row + kRowH);
    split_long_cb.bounds = D2D1::RectF(x0 + col_w, row, x0 + 2 * col_w - kGap, row + kRowH);
    force_cb.bounds      = D2D1::RectF(x0 + 2 * col_w, row, x0 + 3 * col_w - kGap, row + kRowH);
    hidden_cb.bounds     = D2D1::RectF(x0 + 3 * col_w, row, x0 + w, row + kRowH);
    row += kRowH + kGap;

    start_server_cb.bounds = D2D1::RectF(x0, row, x0 + col_w - kGap, row + kRowH);
    stop_server_cb.bounds  = D2D1::RectF(x0 + col_w, row, x0 + 2 * col_w - kGap, row + kRowH);
    row += kRowH + 2 * kGap;

    (void)param_row_y;

    // ---- Row: 模型 + 刷新 + 日志级别 ----
    row += kLabelH;  // model label
    float combo_h = kRowH;
    float combo_w = 220.0f;
    model_cb.bounds = D2D1::RectF(x0, row, x0 + combo_w, row + combo_h);
    browse_btn.bounds = D2D1::RectF(model_cb.bounds.right + kGap, row,
                                     model_cb.bounds.right + 70.0f, row + combo_h);
    // Reuse browse_btn for model "刷新" — set text below.
    browse_btn.text = L"刷新";

    // Log level combo (right-aligned).
    log_level_cb.bounds = D2D1::RectF(bounds.right - kPad - combo_w, row,
                                       bounds.right - kPad, row + combo_h);
    row += combo_h + kGap;

    // ---- Row: 开始/停止 + header text + progress bar ----
    row += kLabelH;
    float btn_w = 110.0f;
    start_btn.bounds = D2D1::RectF(x0, row, x0 + btn_w, row + kRowH);
    stop_btn.bounds  = D2D1::RectF(start_btn.bounds.right + kGap, row,
                                    start_btn.bounds.right + kGap + btn_w, row + kRowH);

    progress_bar.bounds = D2D1::RectF(stop_btn.bounds.right + 24.0f,
                                       row + (kRowH - 10.0f) / 2.0f,
                                       bounds.right - kPad - 200.0f,
                                       row + (kRowH - 10.0f) / 2.0f + 10.0f);
    row += kRowH + kGap;

    // ---- Row: Lamp + status text ----
    row += 4.0f;

    // ---- Log area (fills remaining) ----
    row += 26.0f;  // lamp + status

    log_view.bounds = D2D1::RectF(x0, row, bounds.right - kPad, bounds.bottom - kPad);
}

void BatchWindow::Paint(D2DRenderer& r, const Theme& t) {
    if (!r.valid()) return;

    // Group box background.
    RectF outer = bounds;
    r.FillRectangle(outer, t.panel);
    r.DrawRectangle(outer, t.panel_border, 1.0f);

    PaintInner(r, t);
}

// Helper — PaintInner does the real work; Paint wraps group box fill.
static void PaintGroupBox(D2DRenderer& r, const Theme& t, RectF rect,
                          std::wstring_view title) {
    r.FillRectangle(rect, t.panel);
    r.DrawRectangle(rect, t.panel_border, 1.0f);

    if (!title.empty()) {
        RectF label = D2D1::RectF(rect.left + 12.0f, rect.top - 10.0f,
                                   rect.left + 200.0f, rect.top + 4.0f);
        // Overwrite border behind label.
        r.FillRectangle(D2D1::RectF(label.left, rect.top - 1.0f, label.right, rect.top + 2.0f),
                        t.panel);
        r.DrawText(std::wstring(title), L"Segoe UI", 12.0f, t.text_primary,
                   label, DWRITE_TEXT_ALIGNMENT_LEADING,
                   DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

void BatchWindow::PaintInner(D2DRenderer& r, const Theme& t) {
    (void)r; (void)t;
    // Paint calls for each control (they'll call r.DrawText / FillRectangle themselves).
    // We don't call children here — the main window walks `controls()` and Paint each.
    // This method is for header-level items drawn *around* children (labels).

    float x0 = bounds.left + kPad;
    float y0 = bounds.top + kPad;

    // "地址" label.
    RectF addr = D2D1::RectF(x0, y0 - 16.0f, x0 + 100.0f, y0 - 2.0f);
    r.DrawText(L"地址", L"Segoe UI", 12.0f, t.text_primary, addr,
               DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    int first_row = 0;
    first_row = 1;

    // "参数" group label (drawn on top of border).
    RectF group_label = D2D1::RectF(x0, y0 + kRowH + kGap - 16.0f,
                                    x0 + 100.0f, y0 + kRowH + kGap - 2.0f);
    r.FillRectangle(D2D1::RectF(group_label.left, group_label.bottom - 1.0f,
                                 group_label.right, group_label.bottom + 2.0f),
                     t.panel);
    r.DrawText(L"参数", L"Segoe UI", 12.0f, t.text_primary, group_label,
               DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // "模型" label above model combo.
    RectF model_label = D2D1::RectF(model_cb.bounds.left, model_cb.bounds.top - 16.0f,
                                     model_cb.bounds.left + 200.0f, model_cb.bounds.top - 2.0f);
    r.DrawText(L"模型", L"Segoe UI", 12.0f, t.text_primary, model_label,
               DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // "日志级别" label above log_level combo.
    RectF log_label = D2D1::RectF(log_level_cb.bounds.left, log_level_cb.bounds.top - 16.0f,
                                   log_level_cb.bounds.right, log_level_cb.bounds.top - 2.0f);
    r.DrawText(L"日志级别", L"Segoe UI", 12.0f, t.text_primary, log_label,
               DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Header text next to start/stop ("当前 0 / 总计 0").
    RectF header = D2D1::RectF(
        stop_btn.bounds.right + 24.0f,
        stop_btn.bounds.top - 14.0f,
        stop_btn.bounds.right + 400.0f,
        stop_btn.bounds.top + kRowH - 2.0f
    );
    r.DrawText(header_text, L"Segoe UI", 12.0f, t.text_primary, header,
               DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Lamp — to the left of header.
    RectF lamp_rect = header;
    lamp_rect.left = stop_btn.bounds.right + 10.0f;
    lamp_rect.right = lamp_rect.left + 14.0f;
    RectF lamp_inner = lamp_rect;
    lamp_inner.top += 1.0f; lamp_inner.bottom -= 1.0f;
    lamp_inner.left += 1.0f; lamp_inner.right -= 1.0f;
    D2D1_COLOR_F lamp_color;
    switch (lamp) {
    case Lamp::Green:  lamp_color = t.ready_green; break;
    case Lamp::Yellow: lamp_color = t.ready_yellow; break;
    default:           lamp_color = t.ready_red; break;
    }
    // Circle via FillEllipse — call D2DRenderer directly.
    r.FillEllipse(D2D1::Point2F(
        (lamp_inner.left + lamp_inner.right) / 2.0f,
        (lamp_inner.top + lamp_inner.bottom) / 2.0f),
        6.0f, 6.0f, lamp_color);
    r.DrawEllipse(D2D1::Point2F(
        (lamp_inner.left + lamp_inner.right) / 2.0f,
        (lamp_inner.top + lamp_inner.bottom) / 2.0f),
        6.0f, 6.0f, D2D1::ColorF(0.5f, 0.5f, 0.55f), 1.0f);

    // Progress text (right-aligned next to progress bar).
    RectF progress_text_rect = D2D1::RectF(
        progress_bar.bounds.right + 8.0f,
        progress_bar.bounds.top - 4.0f,
        progress_bar.bounds.right + 100.0f,
        progress_bar.bounds.bottom + 6.0f
    );
    r.DrawText(progress_text, L"Segoe UI", 12.0f, t.text_secondary,
               progress_text_rect, DWRITE_TEXT_ALIGNMENT_LEADING,
               DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
}

void BatchWindow::RefreshModels(const std::wstring& root) {
    auto choices = installed_model_choices(root);
    std::vector<ComboBox::Item> items;
    for (auto& m : choices) items.push_back({ m.id, m.label });
    model_cb.items = std::move(items);
    if (!model_cb.items.empty()) model_cb.current_id = model_cb.items.front().id;
}

bool BatchWindow::DispatchMouseDown(PointF p) {
    for (auto* c : controls()) if (c->visible && c->HitTest(p) && c->OnMouseDown(p)) return true;
    return false;
}
bool BatchWindow::DispatchMouseUp(PointF p) {
    for (auto* c : controls()) if (c->visible && c->HitTest(p) && c->OnMouseUp(p)) return true;
    return false;
}
bool BatchWindow::DispatchMouseMove(PointF p) {
    for (auto* c : controls()) if (c->visible && c->HitTest(p) && c->OnMouseMove(p)) return true;
    return false;
}
bool BatchWindow::DispatchMouseWheel(float delta, PointF p) {
    for (auto* c : controls()) if (c->visible && c->HitTest(p) && c->OnMouseWheel(delta, p)) return true;
    return false;
}
bool BatchWindow::DispatchKeyDown(UINT vk) {
    for (auto* c : controls()) if (c->enabled && c->OnKeyDown(vk)) return true;
    return false;
}
bool BatchWindow::DispatchChar(UINT ch) {
    for (auto* c : controls()) if (c->enabled && c->OnChar(ch)) return true;
    return false;
}
