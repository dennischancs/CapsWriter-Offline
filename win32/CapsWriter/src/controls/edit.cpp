#include "controls/edit.h"
#include <algorithm>
#include <cwctype>

void Edit::Paint(D2DRenderer& r, const Theme& t) {
    if (!r.valid()) return;

    // Background.
    auto bg = focused
        ? D2D1::ColorF(1.0f, 1.0f, 1.0f)
        : D2D1::ColorF(0.98f, 0.98f, 0.99f);
    r.FillRectangle(bounds, bg);
    r.DrawRectangle(bounds,
        focused ? t.accent : D2D1::ColorF(0.82f, 0.82f, 0.85f), 1.0f);

    // Content rect (10px padding).
    RectF content = bounds;
    content.left  += 10.0f;
    content.right -= 10.0f;
    content.top   += 3.0f;
    content.bottom -= 3.0f;

    D2D1_COLOR_F color;
    std::wstring display;
    if (!text.empty()) {
        color = t.text_primary;
        display = text;
    } else if (!placeholder.empty()) {
        color = t.text_secondary;
        display = placeholder;
    } else {
        return;  // empty no placeholder → just caret
    }

    // If focused, draw text up to caret, caret, then after-caret text (two DrawText calls).
    if (focused && !text.empty() && caret_pos < text.size()) {
        std::wstring before(text.begin(), text.begin() + caret_pos);
        std::wstring after(text.begin() + caret_pos, text.end());

        // Left half.
        r.DrawText(before, L"Segoe UI", font_size, color, content,
                   DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        // Right half — we need to know where the left text ended to draw the caret,
        // but without a TextLayout we don't. For now draw caret at fixed visual pos.
        // (Phase 2: IDWriteTextLayout.GetLineMetrics to measure before-string width.)
        float caret_x = content.left +
            static_cast<float>(before.size()) * font_size * 0.58f;
        if (caret_visible) {
            RectF caret = D2D1::RectF(caret_x, content.top + 2.0f,
                                      caret_x + 1.5f, content.bottom - 2.0f);
            r.FillRectangle(caret, t.text_primary);
        }

        if (!after.empty()) {
            RectF after_rect = content;
            after_rect.left = caret_x + 2.0f;
            r.DrawText(after, L"Segoe UI", font_size, color, after_rect,
                       DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
    } else {
        r.DrawText(display, L"Segoe UI", font_size, color, content,
                   DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        // Draw caret if focused.
        if (focused && caret_visible) {
            float caret_x = content.left +
                static_cast<float>(text.size()) * font_size * 0.58f;
            RectF caret = D2D1::RectF(caret_x, content.top + 2.0f,
                                      caret_x + 1.5f, content.bottom - 2.0f);
            r.FillRectangle(caret, t.text_primary);
        }
    }
}

bool Edit::OnMouseDown(PointF p) {
    if (HitTest(p)) { focused = true; return true; }
    focused = false;
    return false;
}

bool Edit::OnKeyDown(UINT vk) {
    if (!focused) return false;
    switch (vk) {
    case VK_BACK:
        DeleteBack(); return true;
    case VK_DELETE:
        DeleteForward(); return true;
    case VK_LEFT:
        if (caret_pos > 0) caret_pos--;
        return true;
    case VK_RIGHT:
        if (caret_pos < text.size()) caret_pos++;
        return true;
    case VK_HOME:
        caret_pos = 0; return true;
    case VK_END:
        caret_pos = text.size(); return true;
    default:
        return false;
    }
}

bool Edit::OnChar(UINT ch) {
    if (!focused) return false;
    if (ch == L'\b') return false;  // handled by WM_KEYDOWN
    if (ch == L'\r' || ch == L'\n') return true;  // swallow
    // Allow printable.
    if (ch >= 32 && ch <= 0xFFFD) {
        InsertAtCaret(std::wstring(1, static_cast<wchar_t>(ch)));
        return true;
    }
    return true;
}

void Edit::InsertAtCaret(std::wstring_view s) {
    text.insert(caret_pos, s.data(), s.size());
    caret_pos += s.size();
    if (on_change) on_change(text);
}

void Edit::DeleteBack() {
    if (caret_pos == 0) return;
    text.erase(caret_pos - 1, 1);
    caret_pos--;
    if (on_change) on_change(text);
}

void Edit::DeleteForward() {
    if (caret_pos >= text.size()) return;
    text.erase(caret_pos, 1);
    if (on_change) on_change(text);
}
