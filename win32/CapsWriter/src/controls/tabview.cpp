#include "controls/tabview.h"
#include <d2d1.h>
#include <dwrite.h>

static constexpr float kTabH = 30.0f;
static constexpr float kTabPadX = 16.0f;
static constexpr float kTabPadY = 8.0f;

void TabView::Paint(D2DRenderer& r, const Theme& t) {
    if (!r.valid() || tabs.empty()) return;

    // Header area.
    RectF header = bounds;
    header.bottom = header.top + header_h;
    r.FillRectangle(header, t.panel);
    r.DrawRectangle(D2D1::RectF(header.left, header.bottom - 1.0f,
                                header.right, header.bottom),
                    t.panel_border, 1.0f);

    // Tab buttons.
    float x = header.left;
    for (size_t i = 0; i < tabs.size(); ++i) {
        RectF tab = D2D1::RectF(x, header.top, x + 120.0f, header.bottom);
        bool is_active = static_cast<int>(i) == active;

        if (is_active) {
            r.FillRectangle(tab, t.background);
            r.DrawRectangle(D2D1::RectF(tab.left, tab.top, tab.right, tab.bottom + 1.0f),
                            t.background, 1.0f);
            r.DrawRectangle(D2D1::RectF(tab.left, tab.bottom - 1.0f, tab.right, tab.bottom),
                            t.accent, 2.0f);
        }

        RectF text_rect = tab;
        text_rect.left += kTabPadX;
        text_rect.right -= kTabPadX;
        text_rect.top += kTabPadY;
        text_rect.bottom -= kTabPadY;
        r.DrawText(tabs[i].title, L"Segoe UI", 13.0f,
                   is_active ? t.text_primary : t.text_secondary,
                   text_rect,
                   DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        x += 120.0f;
    }

    // Content area.
    RectF content = bounds;
    content.top = header.bottom;
    if (tabs[active].paint) tabs[active].paint(r, t);
}

bool TabView::OnMouseDown(PointF p) {
    if (p.y > bounds.top + header_h) return false;
    float x = bounds.left;
    for (size_t i = 0; i < tabs.size(); ++i) {
        RectF tab = D2D1::RectF(x, bounds.top, x + 120.0f, bounds.top + header_h);
        if (p.x >= tab.left && p.x <= tab.right) {
            active = static_cast<int>(i);
            if (on_change) on_change(active);
            return true;
        }
        x += 120.0f;
    }
    return false;
}
