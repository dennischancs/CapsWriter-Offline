#pragma once
#include "controls/control.h"
#include <string>
#include <functional>

class Button : public Control {
public:
    std::wstring text;
    bool is_primary = false;   // filled accent vs outline

    std::function<void()> on_click;

    // State machine — updates from window proc.
    bool hovered = false;
    bool pressed = false;

    void Paint(D2DRenderer& r, const Theme& t) override;
    bool OnMouseDown(PointF p) override;
    bool OnMouseUp(PointF p) override;
};
