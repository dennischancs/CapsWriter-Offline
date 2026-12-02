#pragma once

// ShellCore: Pure algorithms translated from Swift ShellCore.swift.
// These don't touch any Win32 GUI classes — string/regex/socket math only.

#include <string>
#include <string_view>
#include <vector>
#include <optional>
#include <cstdint>

// TCP port probe (connect + 400ms timeout). Returns true if 127.0.0.1:<port> accepts.
bool is_port_open(uint16_t port);

// Last line of process output → "ready ..." prefix?
bool prepare_succeeded(std::string_view output);

// Strip ANSI SGR sequences (\x1b[...m etc.) and carriage returns.
std::string plain_log_line(std::string_view line);

// Tail punctuation stripping — Swift ShellCore.swift.
// Short text (<= threshold semantic units) → drop trailing mark if it's in `marks`.
std::string strip_trailing_punctuation(std::string_view text, std::string_view marks, int threshold);

// Semantic unit count for CJK + ASCII word boundaries.
int semantic_unit_count(std::string_view text);

// Dictionary for dictation outcome classification.
enum class DictationOutcome { Short, Silent, Text, Empty };

DictationOutcome classify_dictation(double duration, double threshold, float peak, std::string_view text);
std::string dictation_status_string(DictationOutcome outcome);

// Resolve window close choice (persist + prompt → stay/tray/quit).
enum class CloseChoice { Tray, Quit };
enum class CloseResolution { Tray, Quit, Stay };
struct ClosePrompt { CloseChoice choice; bool remember; };

CloseResolution resolve_close(std::optional<CloseChoice> saved, std::optional<ClosePrompt> prompt);
CloseChoice parse_close_choice(std::string_view text);
std::string close_choice_to_string(CloseChoice c);

// Timestamp for shell.log entries.
std::string iso8601_now();

// File helpers — UTF-8 file I/O for logs/choice files.
std::optional<std::string> read_file_text(std::wstring_view path);
bool write_file_text(std::wstring_view path, std::string_view content);

// Windows model directory scanning — match models/ folders with .safetensors or .onnx content.
// 结果按目录顺序（优先级）排序：sensevoice → fun_asr_nano → qwen 各变体 → paraformer。
struct ModelEntry { std::wstring id; std::wstring label; };
std::vector<ModelEntry> installed_model_choices(std::wstring_view root);

// 默认模型解析：config_server.py 当前选择优先（qwen auto 按内存 + 已装目录解析变体），
// 指向的模型不存在时回退到优先级第一项。
std::wstring resolve_default_model(std::wstring_view root,
                                  const std::vector<ModelEntry>& installed,
                                  uint64_t memory_bytes);

// Read / write model selection inside config_server.py (regex-based).
std::optional<std::string> read_model_choice(std::string_view config_text);
bool write_model_choice(std::string& config_text, std::string_view choice);

// Port-wait state machine for model-switch flow.
enum class PortWait { Closed, KeepWaiting, StillOpen };
PortWait port_wait(bool open, int attempt, int limit);
bool server_must_restart(std::string_view loaded, std::string_view selected);
std::string remembered_server_model(std::string_view stamped, std::string_view launching);
bool should_record_launch_model(std::string_view stamped, bool port_open);
std::string loaded_model_after_probe(std::string_view stamped, std::string_view launching, bool port_open);

// Log scroll-follow decision.
bool log_should_follow(double distance_from_bottom, double threshold = 36.0);

// First dropped path selection (first non-empty trimmed entry).
std::optional<std::wstring> first_dropped_path(const std::vector<std::wstring>& paths);

// batch_transcribe command line build — maps Swift ShellCore.batchArguments.
std::vector<std::wstring> batch_arguments(
    std::wstring_view target,
    bool recursive, bool split_long, bool force, bool hidden,
    bool start_server, bool stop_server,
    std::string_view model,
    std::wstring_view exe_path
);

// ShellCore.cpp (top-level entry) — compile this file to get all the above.
