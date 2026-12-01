#pragma once
#include "controls/control.h"
#include <string>

// Single-line text input (D2D self-drawn, no native EDIT control).
class Edit : public Control {
public:
    std::wstring text;
    std::wstring placeholder;  // dimmed when empty
    float font_size = 14.0f;
    bool focused = false;

    // Caret state — driven by WM_TIMER blink.
    size_t caret_pos = 0;
    bool   caret_visible = true;

    std::function<void(const std::wstring&)> on_change;

    void Paint(D2DRenderer& r, const Theme& t) override;
    bool OnMouseDown(PointF p) override;
    bool OnKeyDown(UINT vk) override;
    bool OnChar(UINT ch) override;

    void InsertAtCaret(std::wstring_view s);
    void DeleteBack();
    void DeleteForward();
};
