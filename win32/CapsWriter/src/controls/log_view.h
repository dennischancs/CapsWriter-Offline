#pragma once
#include "controls/control.h"
#include "renderer/d2d_renderer.h"
#include "theme/theme.h"

#include <string>
#include <string_view>
#include <vector>
#include <functional>

// Single-line log with level tag.
struct LogEntry {
    std::string raw;          // after plain_log_line
    std::string level;        // INFO / WARNING / ERROR / PREPARE / PROCESS / FILE
    std::string line;         // plain line
    int current = 0;
    int total   = 0;
    bool is_editing = false;  // true → replace previous same kind
};

class LogView : public Control {
public:
    std::vector<LogEntry> entries;
    int scroll_top = 0;  // line offset (integer — simple scroll)
    float font_size = 12.0f;
    float line_h    = 16.0f;

    // Append raw stdout — parses level/progress internally.
    void AppendRawLine(std::string_view line);
    void Clear();

    // Scroll follow: auto-scroll if near bottom.
    bool follow = true;

    void Paint(D2DRenderer& r, const Theme& t) override;
    bool OnMouseWheel(float delta, PointF p) override;

private:
    std::string last_kind_;  // current send/progress line marker for replace
};
