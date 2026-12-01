#pragma once
#include "controls/control.h"
#include <string>
#include <functional>

class Checkbox : public Control {
public:
    std::wstring label;
    bool checked = false;
    bool is_recommended = false;  // gray background hint
    std::function<void(bool checked)> on_change;

    void Paint(D2DRenderer& r, const Theme& t) override;
    bool OnMouseDown(PointF p) override;
    bool OnMouseUp(PointF p) override;

private:
    bool pressed_ = false;
};
