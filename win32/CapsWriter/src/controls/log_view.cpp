#include "controls/log_view.h"
#include "shellcore/shellcore.h"
#include "shellcore/progress.h"

#include <d2d1.h>
#include <dwrite.h>
#include <algorithm>
#include <regex>
#include <sstream>

namespace {
std::string detect_level(std::string_view line) {
    // Same logic as Swift TerminalLogView.swift.
    static const std::regex kTimestamp(R"(^\d{4}-\d{2}-\d{2}[T ]\d{2}:\d{2}:\d{2})");
    static const std::regex kError  (R"(\b(ERROR|exception|Traceback|failed)\b)");
    static const std::regex kWarn   (R"(\b(WARN|warning)\b)");
    static const std::regex kPrepare(R"(ready|preparing|prepare|server)");
    static const std::regex kFile   (R"(文件|file|Processing|处理)");
    static const std::regex kProc   (R"(发送|转录|进度|progress)");

    if (std::regex_search(line.begin(), line.end(), kError))  return "ERROR";
    if (std::regex_search(line.begin(), line.end(), kWarn))   return "WARNING";
    if (std::regex_search(line.begin(), line.end(), kPrepare)) return "PREPARE";
    if (std::regex_search(line.begin(), line.end(), kProc))   return "PROCESS";
    if (std::regex_search(line.begin(), line.end(), kFile))   return "FILE";
    return "INFO";
}

D2D1_COLOR_F level_color(const Theme& t, const std::string& level) {
    if (level == "ERROR")   return D2D1::ColorF(0.84f, 0.27f, 0.27f);
    if (level == "WARNING") return D2D1::ColorF(0.88f, 0.69f, 0.00f);
    if (level == "PREPARE") return D2D1::ColorF(0.30f, 0.50f, 0.80f);
    if (level == "PROCESS") return t.accent;
    if (level == "FILE")    return D2D1::ColorF(0.40f, 0.40f, 0.42f);
    return t.text_primary;
}
}

void LogView::AppendRawLine(std::string_view raw) {
    auto plain = plain_log_line(raw);
    if (plain.empty()) return;

    // Check progress state.
    auto pe = progress_edit(plain);
    if (pe.is_edit && entries.size() > 0 && !last_kind_.empty()) {
        // Replace last entry if same kind (send/progress).
        auto& last = entries.back();
        if ((pe.kind == ProgressKind::Send && last.level == "PROCESS") ||
            (pe.kind == ProgressKind::Progress && last.level == "PROCESS")) {
            last.current = pe.current;
            last.total   = pe.total;
            last.line    = plain;
            last.is_editing = true;
            return;
        }
    }
    if (pe.kind == ProgressKind::Send || pe.kind == ProgressKind::Progress) {
        last_kind_ = pe.label;
    } else if (pe.kind == ProgressKind::Done) {
        last_kind_.clear();
    }

    LogEntry e;
    e.raw = std::string(raw);
    e.line = plain;
    e.level = detect_level(plain);
    e.current = pe.current;
    e.total = pe.total;
    e.is_editing = pe.is_edit;
    entries.push_back(std::move(e));

    if (follow) scroll_top = static_cast<int>(entries.size()) - 1;
}

void LogView::Clear() {
    entries.clear();
    scroll_top = 0;
    last_kind_.clear();
}

void LogView::Paint(D2DRenderer& r, const Theme& t) {
    if (!r.valid()) return;

    // Background.
    r.FillRectangle(bounds, D2D1::ColorF(0.99f, 0.99f, 0.995f));
    r.DrawRectangle(bounds, t.panel_border, 1.0f);

    RectF clip = bounds;
    clip.left += 6.0f; clip.right -= 6.0f;
    clip.top += 4.0f;  clip.bottom -= 4.0f;

    int shown_h = static_cast<int>((clip.bottom - clip.top) / line_h);

    for (int i = scroll_top; i < static_cast<int>(entries.size()) && i < scroll_top + shown_h; ++i) {
        const auto& e = entries[i];
        std::wstring wline;
        wline.reserve(e.line.size());
        for (char c : e.line) wline.push_back(static_cast<wchar_t>(c));

        RectF row = clip;
        row.top = clip.top + (i - scroll_top) * line_h;
        row.bottom = row.top + line_h;

        r.DrawText(wline, L"Consolas", font_size, level_color(t, e.level), row,
                   DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    // Scrollbar thumb (simple).
    if (static_cast<int>(entries.size()) > shown_h) {
        float sb_w = 6.0f;
        RectF sb = bounds;
        sb.left = sb.right - sb_w;
        sb.right = sb.right - 0.0f;
        sb.top = clip.top;
        sb.bottom = clip.bottom;
        r.FillRectangle(sb, D2D1::ColorF(0.88f, 0.88f, 0.90f));

        float total_h = sb.bottom - sb.top;
        float ratio = static_cast<float>(shown_h) / static_cast<float>(entries.size());
        float thumb_h = total_h * ratio;
        float thumb_y = sb.top + (scroll_top * line_h / total_h) * (total_h - thumb_h);
        RectF thumb = sb;
        thumb.top = thumb_y;
        thumb.bottom = thumb_y + thumb_h;
        r.FillRectangle(thumb, D2D1::ColorF(0.70f, 0.70f, 0.74f));
    }
}

bool LogView::OnMouseWheel(float delta, PointF p) {
    if (delta == 0.0f) return false;
    // Only scroll if wheel is over our bounds.
    if (p.x < bounds.left || p.x > bounds.right || p.y < bounds.top || p.y > bounds.bottom) return false;
    int step = delta > 0 ? -3 : 3;
    scroll_top = std::max(0, scroll_top + step);
    follow = false;
    return true;
}
