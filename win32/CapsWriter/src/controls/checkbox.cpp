#include "controls/checkbox.h"
#include <d2d1.h>

void Checkbox::Paint(D2DRenderer& r, const Theme& t) {
    if (!r.valid()) return;

    const float kSize = 16.0f;
    RectF box = bounds;
    box.right  = box.left + kSize;
    box.bottom = box.top + kSize;

    D2D1_COLOR_F box_fill = checked
        ? (enabled ? t.accent : D2D1::ColorF(0.70f, 0.70f, 0.72f))
        : (enabled ? D2D1::ColorF(1.0f, 1.0f, 1.0f)
                   : D2D1::ColorF(0.94f, 0.94f, 0.95f));

    r.FillRectangle(box, box_fill);
    r.DrawRectangle(box,
        enabled ? D2D1::ColorF(0.60f, 0.60f, 0.64f)
                : D2D1::ColorF(0.82f, 0.82f, 0.85f),
        1.0f);

    // Check mark (two short lines — draws as diagonal strokes).
    if (checked) {
        // Two thin D2D1PathGeometry strokes → we approximate with two DrawText calls
        // using checkmark glyph.
        RectF mark = box;
        mark.left   += 2.0f;
        mark.right  -= 2.0f;
        mark.top    += 1.0f;
        mark.bottom -= 1.0f;
        r.DrawText(L"\x2713", L"Segoe UI Symbol", 12.0f,
                   D2D1::ColorF(1.0f, 1.0f, 1.0f), mark,
                   DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    // Label to the right.
    if (!label.empty()) {
        RectF label_rect = bounds;
        label_rect.left = box.right + 6.0f;
        r.DrawText(label, L"Segoe UI", 13.0f,
            enabled ? t.text_primary : t.text_secondary,
            label_rect,
            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    // "Recommended" hint — a light background box behind the whole row.
    if (is_recommended) {
        RectF hint = bounds;
        D2D1_COLOR_F prev = D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.0f);  // placeholder — we
        // draw hint *first* by caller, or skip here for simplicity.
        (void)prev;
    }
}

bool Checkbox::OnMouseDown(PointF p) {
    if (enabled && HitTest(p)) { pressed_ = true; return true; }
    return false;
}

bool Checkbox::OnMouseUp(PointF p) {
    if (!pressed_) return false;
    pressed_ = false;
    if (enabled && HitTest(p)) {
        checked = !checked;
        if (on_change) on_change(checked);
    }
    return true;
}
