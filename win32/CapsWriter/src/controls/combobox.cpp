#include "controls/combobox.h"
#include <d2d1.h>
#include <dwrite.h>

std::wstring ComboBox::CurrentLabel() const {
    for (auto& i : items) if (i.id == current_id) return i.label;
    return L"";
}

int ComboBox::CurrentIndex() const {
    for (size_t i = 0; i < items.size(); ++i)
        if (items[i].id == current_id) return static_cast<int>(i);
    return -1;
}

static constexpr float kItemH = 24.0f;

void ComboBox::Paint(D2DRenderer& r, const Theme& t) {
    if (!r.valid()) return;

    // Main button.
    r.FillRectangle(bounds, D2D1::ColorF(1.0f, 1.0f, 1.0f));
    r.DrawRectangle(bounds, D2D1::ColorF(0.70f, 0.70f, 0.74f), 1.0f);

    // Text — left-aligned with 10px padding.
    RectF text_rect = bounds;
    text_rect.left += 10.0f;
    text_rect.right -= 24.0f;  // room for chevron
    auto label = CurrentLabel();
    if (label.empty() && !items.empty()) label = items.front().label;
    r.DrawText(label, L"Segoe UI", 13.0f, t.text_primary, text_rect,
               DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    // Chevron down (two stacked small text glyphs — approximation).
    RectF chevron = bounds;
    chevron.left = chevron.right - 20.0f;
    r.DrawText(L"\uE70E", L"Segoe MDL2 Assets", 12.0f, t.text_secondary,
               chevron, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

    if (!expanded) return;

    // Dropdown popup — below bounds.
    float popup_h = static_cast<float>(items.size()) * kItemH;
    RectF popup = D2D1::RectF(
        bounds.left, bounds.bottom,
        bounds.right, bounds.bottom + popup_h
    );
    // Clamp overflow — caller must ensure popup fits the window; here we trust.
    r.FillRectangle(popup, D2D1::ColorF(1.0f, 1.0f, 1.0f));
    r.DrawRectangle(popup, D2D1::ColorF(0.70f, 0.70f, 0.74f), 1.0f);

    // Item rows.
    for (int i = 0; i < static_cast<int>(items.size()); ++i) {
        RectF row = D2D1::RectF(
            popup.left, popup.top + i * kItemH,
            popup.right, popup.top + (i + 1) * kItemH
        );
        if (hover_index == i) {
            r.FillRectangle(row, D2D1::ColorF(0.92f, 0.94f, 0.98f));
        }
        if (items[i].id == current_id) {
            r.FillRectangle(row, D2D1::ColorF(0.94f, 0.96f, 0.99f));
        }
        RectF row_text = row;
        row_text.left += 10.0f;
        row_text.right -= 10.0f;
        r.DrawText(items[i].label, L"Segoe UI", 13.0f,
                   t.text_primary, row_text,
                   DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

bool ComboBox::OnMouseDown(PointF p) {
    if (HitTest(p)) {
        expanded = !expanded;
        hover_index = -1;
        return true;
    }
    return false;
}

bool ComboBox::OnMouseMove(PointF p) {
    if (!expanded) return false;
    float rel = p.y - bounds.bottom;
    if (rel < 0) { hover_index = -1; return true; }
    int idx = static_cast<int>(rel / kItemH);
    hover_index = (idx >= 0 && idx < static_cast<int>(items.size())) ? idx : -1;
    return true;
}

bool ComboBox::OnMouseWheel(float delta, PointF p) {
    if (!expanded) return false;
    if (CurrentIndex() < 0) return true;
    int dir = delta > 0 ? -1 : 1;
    int i = CurrentIndex() + dir;
    if (i < 0) i = static_cast<int>(items.size()) - 1;
    if (i >= static_cast<int>(items.size())) i = 0;
    current_id = items[i].id;
    if (on_change) on_change(current_id);
    return true;
}

bool ComboBox::OnMouseUp(PointF p) {
    if (!expanded) return false;
    float rel = p.y - bounds.bottom;
    int idx = static_cast<int>(rel / kItemH);
    if (idx >= 0 && idx < static_cast<int>(items.size())) {
        current_id = items[idx].id;
        if (on_change) on_change(current_id);
    }
    expanded = false;
    hover_index = -1;
    return true;
}

void ComboBox::Close() {
    expanded = false;
    hover_index = -1;
}
