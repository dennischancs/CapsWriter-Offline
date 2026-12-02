#pragma once

#include <optional>
#include <string>
#include <string_view>

struct BatchCount {
    int current = 0;
    int total = 0;

    int ProgressBarPosition() const;
};

std::optional<BatchCount> batch_count_from_log(std::string_view plain_line);
const wchar_t* batch_exit_label(int code, bool stopped_by_user);

enum class LogLevel { Debug, Info, Warning, Error };

std::string stamp_log_line(std::string_view plain_line);
LogLevel log_line_level(std::string_view plain_line);
bool log_line_visible(std::string_view plain_line, LogLevel level);

enum class ProgressKind { Send, Transcribe };
enum class ProgressAction { Append, Replace, Drop };

struct ProgressEdit {
    ProgressAction action = ProgressAction::Append;
    std::optional<ProgressKind> kind;
};

class ProgressLog {
public:
    ProgressEdit Ingest(std::string_view plain_line);

private:
    std::optional<double> send_;
    std::optional<double> transcribe_;
};
