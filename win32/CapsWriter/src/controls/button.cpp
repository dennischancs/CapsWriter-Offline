#include "controls/button.h"
#include <d2d1.h>
#include <dwrite.h>

static constexpr float kRadius = 4.0f;  // corner radius (Pulse style)
static constexpr float kStrokeWidth = 1.0f;

static D2D1_ROUNDED_RECT RoundedRect(RectF rect, float radius) {
    return D2D1::RoundedRect(rect, radius, radius);
}

void Button::Paint(D2DRenderer& r, const Theme& t) {
    if (!r.valid()) return;

    // Pick colors.
    D2D1_COLOR_F fill;
    D2D1_COLOR_F stroke;
    D2D1_COLOR_F text_color;

    if (!enabled) {
        fill = D2D1::ColorF(0.90f, 0.90f, 0.92f);
        stroke = D2D1::ColorF(0.85f, 0.85f, 0.87f);
        text_color = t.text_secondary;
    } else if (is_primary) {
        fill = pressed ? t.pressed : hovered ? t.hover : t.accent;
        stroke = fill;  // filled primary has no visible stroke
        text_color = D2D1::ColorF(1.0f, 1.0f, 1.0f);   // white
    } else {
        fill = pressed ? D2D1::ColorF(0.88f, 0.88f, 0.90f)
              : hovered ? D2D1::ColorF(0.93f, 0.93f, 0.95f)
                        : D2D1::ColorF(1.0f, 1.0f, 1.0f);
        stroke = D2D1::ColorF(0.82f, 0.82f, 0.85f);
        text_color = t.text_primary;
    }

    // Fill rectangle. (D2DRenderer doesn't expose rounded geometry yet —
    // Phase 2 adds D2D1RoundedRectangleGeometry for buttons; square corners
    // are acceptable at this size.)
    r.FillRectangle(bounds, fill);
    r.DrawRectangle(bounds, stroke, kStrokeWidth);

    // Text centered.
    if (!text.empty()) {
        r.DrawText(text, L"Segoe UI", 13.0f, text_color, bounds,
                   DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

bool Button::OnMouseDown(PointF p) {
    if (!enabled) return false;
    if (HitTest(p)) { pressed = true; return true; }
    return false;
}

bool Button::OnMouseUp(PointF p) {
    bool was_pressed = pressed;
    pressed = false;
    if (was_pressed && enabled && HitTest(p) && on_click) {
        on_click();
    }
    return was_pressed;
}
