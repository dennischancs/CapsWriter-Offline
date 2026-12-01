#pragma once

#include "controls/control.h"
#include "controls/tabview.h"
#include "controls/edit.h"
#include "controls/checkbox.h"
#include "controls/combobox.h"
#include "controls/button.h"

#include <string>
#include <vector>

// SettingsWindow — client / server tabs for config editing.
// Phase 1 frame; Phase 2 fills in ConfigBridge.
class SettingsWindow : public Control {
public:
    TabView tabs;

    // Client page controls (grouped, 3 fields).
    Edit addr_edit;
    Edit port_edit;
    Checkbox hold_mode_cb;
    Edit log_dir_edit;
    Button save_btn;
    Button refresh_btn;

    SettingsWindow();

    void Paint(D2DRenderer& r, const Theme& t) override;
    void Layout();

    bool DispatchMouseDown(PointF p);
    bool DispatchMouseUp(PointF p);
    bool DispatchMouseMove(PointF p);
    bool DispatchMouseWheel(float delta, PointF p);
    bool DispatchKeyDown(UINT vk);
    bool DispatchChar(UINT ch);
};
