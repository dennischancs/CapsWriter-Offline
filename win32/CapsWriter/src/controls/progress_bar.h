#pragma once
#include "controls/control.h"

class ProgressBar : public Control {
public:
    float value = 0.0f;    // 0..1
    float min_height = 8.0f;

    void Paint(D2DRenderer& r, const Theme& t) override;
};
