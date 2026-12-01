#pragma once
#include "controls/control.h"
#include <string>
#include <vector>
#include <functional>

class TabView : public Control {
public:
    struct Tab { std::wstring title; std::function<void(D2DRenderer&, const Theme&)> paint; };
    std::vector<Tab> tabs;
    int active = 0;
    float header_h = 32.0f;

    std::function<void(int index)> on_change;

    void Paint(D2DRenderer& r, const Theme& t) override;
    bool OnMouseDown(PointF p) override;
};
