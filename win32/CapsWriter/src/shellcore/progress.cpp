#include "shellcore/progress.h"
#include <regex>

std::string ProgressEdit::display() const {
    if (kind == ProgressKind::Done) return "完成";
    if (kind == ProgressKind::None) return std::string(line);
    return label + std::to_string(current) + " / " + std::to_string(total);
}

ProgressEdit progress_edit(std::string_view line) {
    ProgressEdit p;
    // Strip ANSI already done by caller.
    std::string s(line);

    // "发送进度: N / T"
    static const std::regex kSend(R"(发送进度[:：]\s*(\d+)\s*/\s*(\d+))");
    // "转录进度: N / T"
    static const std::regex kProgress(R"(转录进度[:：]\s*(\d+)\s*/\s*(\d+))");
    // "发送完成" / "全部完成" / "全部完成 共处理 N 个文件"
    static const std::regex kDone(R"(发送完成|全部完成|全部完成\s*共处理)");

    std::smatch m;
    if (std::regex_search(s, m, kSend)) {
        p.kind = ProgressKind::Send;
        p.label = "发送";
        p.current = std::stoi(m[1].str());
        p.total   = std::stoi(m[2].str());
        // Is edit if current is strictly less than total (still running).
        p.is_edit = (p.current < p.total);
    } else if (std::regex_search(s, m, kProgress)) {
        p.kind = ProgressKind::Progress;
        p.label = "转录";
        p.current = std::stoi(m[1].str());
        p.total   = std::stoi(m[2].str());
        p.is_edit = (p.current < p.total);
    } else if (std::regex_search(s, m, kDone)) {
        p.kind = ProgressKind::Done;
    } else {
        p.kind = ProgressKind::None;
    }
    p.line = s;
    return p;
}
