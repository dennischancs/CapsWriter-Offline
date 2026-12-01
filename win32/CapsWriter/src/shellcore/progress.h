#pragma once

// Progress state machine translated from Swift ShellCore.swift.
// Two message types:
//   send     "发送进度: 1 / 3"  — sender still running
//   progress "转录进度: 4 / 10" — progress per file
//   done     "发送完成" / "全部完成"

#include <string>
#include <string_view>
#include <optional>
#include <variant>

enum class ProgressKind { None, Send, Progress, Done };

struct ProgressEdit {
    ProgressKind kind = ProgressKind::None;
    std::string line;          // full original line (after plain_log_line).
    std::string label;         // "发送" or "转录"
    int current = 0;
    int total   = 0;
    bool is_edit = false;      // true → replace previous same-kind line; false → append.

    // Convenience — format for display.
    std::string display() const;
};

ProgressEdit progress_edit(std::string_view line);
