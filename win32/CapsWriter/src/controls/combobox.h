#pragma once
#include "controls/control.h"
#include <string>
#include <vector>
#include <functional>

class ComboBox : public Control {
public:
    struct Item { std::wstring id; std::wstring label; };
    std::vector<Item> items;
    std::wstring current_id;

    bool expanded = false;  // dropdown open
    int  hover_index = -1;

    std::function<void(const std::wstring& id)> on_change;

    std::wstring CurrentLabel() const;
    int  CurrentIndex() const;

    void Paint(D2DRenderer& r, const Theme& t) override;
    bool OnMouseDown(PointF p) override;
    bool OnMouseMove(PointF p) override;
    bool OnMouseWheel(float delta, PointF p) override;
    bool OnMouseUp(PointF p) override;
    void Close();
};
