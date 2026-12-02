#include "shellcore/progress.h"
#include "shellcore/shellcore.h"

#include <iostream>

namespace {
bool CheckProgress() {
    const auto pending = batch_count_from_log("找到 5 个音视频，跳过 1 个，待转录 4 个");
    const auto second = batch_count_from_log("[2026-12-02 12:00:01.123] [2/4] C:\\录音\\会议.wav");
    const auto clipped = batch_count_from_log("[2147483647/1] C:\\audio.wav");
    if (!pending || pending->current != 0 || pending->total != 4 ||
        !second || second->current != 2 || second->total != 4 || second->ProgressBarPosition() != 500 ||
        !clipped || clipped->ProgressBarPosition() != 1000 ||
        batch_count_from_log("[222222222222222222222/1] C:\\audio.wav") ||
        batch_count_from_log("INFO file name embeds [9/9]")) {
        return false;
    }

    ProgressLog log;
    const auto edit_is = [&](std::string_view line, ProgressAction action, ProgressKind kind) {
        const auto edit = log.Ingest(line);
        return edit.action == action && edit.kind == kind && !batch_count_from_log(line);
    };
    return edit_is("    发送进度：0s / 180s", ProgressAction::Append, ProgressKind::Send) &&
           edit_is("    发送进度：60s / 180s", ProgressAction::Replace, ProgressKind::Send) &&
           edit_is("    转录进度: 60.25s", ProgressAction::Append, ProgressKind::Transcribe) &&
           edit_is("    发送进度：60.00s / 180s", ProgressAction::Drop, ProgressKind::Send) &&
           edit_is("    发送进度：0s / 42s", ProgressAction::Append, ProgressKind::Send) &&
           edit_is("    转录进度：120.25s", ProgressAction::Replace, ProgressKind::Transcribe) &&
           log.Ingest("发送完成").action == ProgressAction::Append &&
           !log.Ingest("  失败: 读取发送进度：99s 时出错").kind &&
           !log.Ingest("[2/4] C:\\录音\\发送进度：45s.wav").kind;
}

bool CheckLog() {
    constexpr std::string_view stamped = "[2026-12-02 12:00:01.123] INFO message";
    const auto clean = plain_log_line("\x1b[31mERROR\x1b[0m message\r\b");
    const auto added = stamp_log_line(clean);
    return clean == "ERROR message" && added.ends_with(" ERROR message") &&
           added.size() == clean.size() + 26 && stamp_log_line(added) == added &&
           stamp_log_line(stamped) == stamped &&
           !log_line_visible(stamped, LogLevel::Warning) &&
           !log_line_visible("2026-12-02T12:00:01.123 DEBUG details", LogLevel::Info) &&
           log_line_visible(stamped, LogLevel::Info) &&
           log_line_visible(added, LogLevel::Error) &&
           log_line_visible("[12:00:01 PM]   WARN retry", LogLevel::Warning) &&
           !log_line_visible("WARNING retry", LogLevel::Error) &&
           log_line_visible("[2026-12-02 12:00:01,123] [CRITICAL] failure", LogLevel::Error) &&
           log_line_visible("    第 1/2 次失败: 音频发送失败", LogLevel::Warning) &&
           !log_line_visible("    第 1/2 次失败: 音频发送失败", LogLevel::Error) &&
           log_line_visible("  失败: 音频发送失败", LogLevel::Error) &&
           log_line_visible("服务端 127.0.0.1:6016 没开。先运行 start_server.py", LogLevel::Error) &&
           log_line_visible("完成 1，跳过 0，失败 1。记录: report.json", LogLevel::Error) &&
           !log_line_visible("完成 1，跳过 0，失败 0。记录: report.json", LogLevel::Warning) &&
           log_line_visible("    发送进度：60s / 180s", LogLevel::Info) &&
           !log_line_visible("    发送进度：60s / 180s", LogLevel::Warning) &&
           !log_line_visible("识别结果：请记录错误、失败和 WARNING", LogLevel::Warning) &&
           !log_line_visible("ERROR.wav", LogLevel::Warning);
}
}

int main() {
    if (!CheckProgress()) {
        std::cerr << "Batch count or per-file log progress regressed\n";
        return 1;
    }
    if (!CheckLog()) {
        std::cerr << "Log cleanup, timestamp preservation, or level filtering regressed\n";
        return 1;
    }
    using Label = std::wstring_view;
    if (Label(batch_exit_label(0, false)) != L"完成" ||
        Label(batch_exit_label(1, false)) != L"完成，有失败" ||
        Label(batch_exit_label(2, false)) != L"没有开始" ||
        Label(batch_exit_label(130, false)) != L"已停止" ||
        Label(batch_exit_label(1, true)) != L"已停止") {
        std::cerr << "Unexpected batch exit label\n";
        return 1;
    }
}
