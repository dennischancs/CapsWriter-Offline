#pragma once

#include "controls/control.h"
#include "controls/button.h"
#include "controls/edit.h"
#include "controls/checkbox.h"
#include "controls/combobox.h"
#include "controls/tabview.h"
#include "controls/progress_bar.h"
#include "controls/log_view.h"
#include "theme/theme.h"
#include "shellcore/shellcore.h"

#include <memory>
#include <string>
#include <vector>

// Lamp state (traffic light).
enum class Lamp { Red, Yellow, Green };

// BatchWindow owns: all controls for the "批量转录" page.
class BatchWindow : public Control {
public:
    // Controls (public so App can hook up ProcessManager).
    Edit       path_edit;
    Button     browse_btn;
    Button     start_btn;
    Button     stop_btn;
    Checkbox   recursive_cb;
    Checkbox   split_long_cb;
    Checkbox   force_cb;
    Checkbox   hidden_cb;
    Checkbox   start_server_cb;
    Checkbox   stop_server_cb;
    ComboBox   model_cb;
    ComboBox   log_level_cb;
    ProgressBar progress_bar;
    LogView    log_view;

    Lamp lamp = Lamp::Red;

    // Current/total display (textual — drawn in Paint).
    std::wstring header_text;  // "当前 N / 总计 M"
    std::wstring progress_text; // "空闲" / "运行中"

    BatchWindow();

    void Paint(D2DRenderer& r, const Theme& t) override;
    void PaintInner(D2DRenderer& r, const Theme& t);
    void Layout();

    // Refresh models from disk — fills model_cb.items.
    void RefreshModels(const std::wstring& root);

    // Lamp helpers.
    void SetLamp(Lamp l) { lamp = l; }

    // Mouse/keyboard dispatch — returns true if any child consumed.
    bool DispatchMouseDown(PointF p);
    bool DispatchMouseUp(PointF p);
    bool DispatchMouseMove(PointF p);
    bool DispatchMouseWheel(float delta, PointF p);
    bool DispatchKeyDown(UINT vk);
    bool DispatchChar(UINT ch);

    // All sub-controls.
    std::vector<Control*> controls() {
        return { &path_edit, &browse_btn, &start_btn, &stop_btn,
                 &recursive_cb, &split_long_cb, &force_cb, &hidden_cb,
                 &start_server_cb, &stop_server_cb,
                 &model_cb, &log_level_cb,
                 &progress_bar, &log_view };
    }
};
