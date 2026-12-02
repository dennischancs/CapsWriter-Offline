#include "shellcore/progress.h"

#include <windows.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <regex>

namespace {
using LogMatch = std::cmatch;

template<typename T>
bool ParseNumber(const LogMatch::value_type& match, T& number) {
    const auto result = std::from_chars(match.first, match.second, number);
    return result.ec == std::errc{} && result.ptr == match.second;
}

std::string_view LogBody(std::string_view line) {
    static const std::regex timestamp(
        R"(^(?:\[[0-9]{4}-[0-9]{2}-[0-9]{2}[ T][0-9]{2}:[0-9]{2}:[0-9]{2}(?:[.,][0-9]+)?\]|[0-9]{4}-[0-9]{2}-[0-9]{2}[ T][0-9]{2}:[0-9]{2}:[0-9]{2}(?:[.,][0-9]+)?|\[[0-9]{1,2}:[0-9]{2}:[0-9]{2}(?: [AP]M)?\])(?:[ \t]+|$))");
    LogMatch match;
    if (!line.empty() && std::regex_search(line.data(), line.data() + line.size(), match, timestamp)) {
        line.remove_prefix(static_cast<size_t>(match.length()));
    }
    return line;
}
}

int BatchCount::ProgressBarPosition() const {
    if (total <= 0) return 0;
    return static_cast<int>(1000LL * std::clamp(current, 0, total) / total);
}

std::optional<BatchCount> batch_count_from_log(std::string_view line) {
    line = LogBody(line);
    if (line.empty()) return std::nullopt;
    static const std::regex pending(R"(^(?:找到 [0-9]+ 个音视频，跳过 [0-9]+ 个，)?待转录\s*([0-9]+)\s*个)");
    static const std::regex index(R"(^\[([0-9]+)\s*/\s*([0-9]+)\])");
    LogMatch match;
    BatchCount count;
    if (std::regex_search(line.data(), line.data() + line.size(), match, pending) &&
        ParseNumber(match[1], count.total)) {
        return count;
    }
    if (std::regex_search(line.data(), line.data() + line.size(), match, index) &&
        ParseNumber(match[1], count.current) && ParseNumber(match[2], count.total)) {
        return count;
    }
    return std::nullopt;
}

const wchar_t* batch_exit_label(int code, bool stopped_by_user) {
    if (stopped_by_user || code == 130) return L"已停止";
    if (code == 0) return L"完成";
    if (code == 1) return L"完成，有失败";
    return L"没有开始";
}

std::string stamp_log_line(std::string_view line) {
    static const std::regex timestamp(R"(^\[[0-9]{4}-[0-9]{2}-[0-9]{2} [0-9]{2}:[0-9]{2}:[0-9]{2}\.[0-9]{3}\])");
    if (!line.empty() && std::regex_search(line.data(), line.data() + line.size(), timestamp)) {
        return std::string(line);
    }
    SYSTEMTIME now{};
    GetLocalTime(&now);
    char prefix[48];
    std::snprintf(prefix, sizeof(prefix), "[%04d-%02d-%02d %02d:%02d:%02d.%03d]",
                  now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond,
                  now.wMilliseconds);
    std::string result(prefix);
    if (!line.empty()) {
        result += ' ';
        result += line;
    }
    return result;
}

LogLevel log_line_level(std::string_view line) {
    line = LogBody(line);
    const auto first = line.find_first_not_of(" \t");
    if (first == std::string_view::npos) return LogLevel::Info;
    line.remove_prefix(first);

    static const std::regex prefix(
        R"(^(?:\[(DEBUG|INFO|WARN|WARNING|ERROR|CRITICAL)\]|(DEBUG|INFO|WARN|WARNING|ERROR|CRITICAL)(?=$|[ \t:]|：)))");
    static const std::regex retry(R"(^第 [0-9]+/[0-9]+ 次失败[:：])");
    static const std::regex offline(R"(^服务端 \S+:[0-9]+ 没开。)");
    static const std::regex failed_summary(R"(^完成 [0-9]+，跳过 [0-9]+，失败 [1-9][0-9]*。记录: )");
    LogMatch match;
    auto found = LogLevel::Info;
    if (std::regex_search(line.data(), line.data() + line.size(), match, prefix)) {
        const auto& group = match[1].matched ? match[1] : match[2];
        const std::string_view token(group.first, group.second);
        if (token == "DEBUG") found = LogLevel::Debug;
        else if (token == "WARN" || token == "WARNING") found = LogLevel::Warning;
        else if (token == "ERROR" || token == "CRITICAL") found = LogLevel::Error;
    } else if (line.starts_with("skipped ") ||
               std::regex_search(line.data(), line.data() + line.size(), retry)) {
        found = LogLevel::Warning;
    } else if (line.starts_with("失败:") || line.starts_with("失败：") ||
               line.starts_with("未找到 ffmpeg。") || line.starts_with("服务端启动后立刻退出 (code ") ||
               std::regex_search(line.data(), line.data() + line.size(), offline) ||
               std::regex_search(line.data(), line.data() + line.size(), failed_summary)) {
        found = LogLevel::Error;
    }
    return found;
}

bool log_line_visible(std::string_view line, LogLevel level) {
    return log_line_level(line) >= level;
}

ProgressEdit ProgressLog::Ingest(std::string_view line) {
    line = LogBody(line);
    if (line.empty()) return {};
    static const std::regex progress(
        R"(^\s*(发送进度|转录进度)(?::|：)\s*([0-9]+(?:\.[0-9]+)?)(?:s\b|\s*/|\s*$))");
    LogMatch match;
    double seconds = 0;
    if (!std::regex_search(line.data(), line.data() + line.size(), match, progress) ||
        !ParseNumber(match[2], seconds)) {
        return {};
    }
    const auto kind = std::string_view(match[1].first, match[1].second) == "发送进度"
        ? ProgressKind::Send : ProgressKind::Transcribe;
    auto& previous = kind == ProgressKind::Send ? send_ : transcribe_;
    constexpr double tolerance = 0.001;
    if (previous && std::abs(seconds - *previous) < tolerance) {
        return {ProgressAction::Drop, kind};
    }
    const auto action = previous && seconds + tolerance >= *previous
        ? ProgressAction::Replace : ProgressAction::Append;
    previous = seconds;
    return {action, kind};
}
