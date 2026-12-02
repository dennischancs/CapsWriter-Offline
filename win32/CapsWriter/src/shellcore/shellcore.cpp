#include <string>
#include <sstream>
#include <string_view>
#include <vector>
#include <optional>
#include <cstdint>

#include "shellcore/shellcore.h"
#include "shellcore/progress.h"

// Winsock2 must come before windows.h to avoid WSAStartup macro conflicts.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <algorithm>
#include <cassert>
#include <chrono>
#include <ctime>
#include <fstream>
#include <filesystem>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <regex>
#include <set>
#include <cwctype>

// Link with ws2_32 via CMakeLists.
#pragma comment(lib, "ws2_32.lib")

namespace fs = std::filesystem;

// ---------------------------------------------------------------------------
// TCP port probe.
// ---------------------------------------------------------------------------

bool is_port_open(uint16_t port) {
    WSADATA wsa = {};
    int wsa_init = WSAStartup(MAKEWORD(2, 2), &wsa);
    if (wsa_init != 0) return false;

    SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == INVALID_SOCKET) { WSACleanup(); return false; }

    sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = inet_addr("127.0.0.1");

    // Non-blocking connect with 400ms timeout via select.
    u_long mode = 1;
    ioctlsocket(s, FIONBIO, &mode);

    connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));

    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(s, &fds);

    timeval tv = {};
    tv.tv_sec = 0;
    tv.tv_usec = 400 * 1000;

    int result = select(0, nullptr, &fds, nullptr, &tv);
    closesocket(s);
    WSACleanup();
    return result > 0;
}

// ---------------------------------------------------------------------------
// Process output parsing.
// ---------------------------------------------------------------------------

bool prepare_succeeded(std::string_view output) {
    // Last non-empty line must start with "ready ".
    std::string last;
    // Use brace initialization to avoid Most Vexing Parse.
    std::string copy(output);
    std::istringstream ss{copy};
    std::string line;
    while (std::getline(ss, line)) {
        // Trim whitespace.
        size_t start = line.find_first_not_of(" \t\r\n");
        if (start == std::string::npos) continue;
        size_t end = line.find_last_not_of(" \t\r\n");
        line = line.substr(start, end - start + 1);
        last = line;
    }
    return last.compare(0, 6, "ready ") == 0;
}

// ANSI escape + carriage return + backspace removal.
std::string plain_log_line(std::string_view line) {
    std::string result;
    result.reserve(line.size());

    // Step 1: strip \r → nothing, \b → nothing.
    std::string cleaned;
    cleaned.reserve(line.size());
    for (char c : line) {
        if (c == '\r' || c == '\b') continue;
        cleaned.push_back(c);
    }

    // Step 2: strip ANSI escape sequences (\x1b[ ... [;]*[ -/]*[@-~]).
    static const std::regex kAnsi(R"(\x1b\[[0-9;?]*[ -/]*[@-~])");
    std::smatch m;
    std::string input(cleaned);
    std::string::const_iterator pos = input.cbegin();
    std::string::const_iterator end = input.cend();
    while (pos != end) {
        if (std::regex_search(pos, end, m, kAnsi)) {
            result.append(pos, m[0].first);
            pos = m[0].second;
        } else {
            result.append(pos, end);
            break;
        }
    }
    return result;
}

// ---------------------------------------------------------------------------
// Dictation helpers.
// ---------------------------------------------------------------------------

int semantic_unit_count(std::string_view text) {
    // CJK characters (U+4E00-U+9FFF, U+3400-U+4DBF, U+F900-U+FAFF)
    // + ASCII words + digits.
    static const std::regex kUnit(R"([\u4e00-\u9fff\u3400-\u4dbf\u{f900}-\u{faff}]+|[A-Za-z]+|\d+)");
    std::string t(text);  // regex needs std::string iterators, not string_view.
    return static_cast<int>(
        std::distance(
            std::sregex_iterator(t.begin(), t.end(), kUnit),
            std::sregex_iterator()
        )
    );
}

std::string strip_trailing_punctuation(std::string_view text, std::string_view marks, int threshold) {
    if (text.size() <= 1 || marks.empty()) return std::string(text);
    if (threshold > 0 && semantic_unit_count(text) > threshold) return std::string(text);
    char last = text.back();
    if (marks.find(last) == std::string::npos) return std::string(text);
    return std::string(text.substr(0, text.size() - 1));
}

DictationOutcome classify_dictation(double duration, double threshold, float peak, std::string_view text) {
    if (duration < threshold) return DictationOutcome::Short;
    if (peak < 0.001f)       return DictationOutcome::Silent;
    if (text.empty())        return DictationOutcome::Empty;
    return DictationOutcome::Text;
}

std::string dictation_status_string(DictationOutcome outcome) {
    switch (outcome) {
    case DictationOutcome::Short:  return "按得太短";
    case DictationOutcome::Silent: return "这段录音是静音";
    case DictationOutcome::Text:   return "已粘贴";
    case DictationOutcome::Empty:  return "识别结果为空";
    }
    return {};
}

// ---------------------------------------------------------------------------
// Window close choice persistence.
// ---------------------------------------------------------------------------

CloseChoice parse_close_choice(std::string_view text) {
    std::string s(text);
    // lowercased trimmed.
    auto not_space = [](char c) { return !std::isspace(c); };
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), not_space));
    s.erase(std::find_if(s.rbegin(), s.rend(), not_space).base(), s.end());
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c){ return std::tolower(c); });
    if (s == "tray") return CloseChoice::Tray;
    if (s == "quit") return CloseChoice::Quit;
    // Default / unknown → tray.
    return CloseChoice::Tray;
}

std::string close_choice_to_string(CloseChoice c) {
    return c == CloseChoice::Tray ? "tray" : "quit";
}

CloseResolution resolve_close(std::optional<CloseChoice> saved, std::optional<ClosePrompt> prompt) {
    if (saved) return *saved == CloseChoice::Tray
                     ? CloseResolution::Tray : CloseResolution::Quit;
    if (!prompt) return CloseResolution::Stay;
    return prompt->choice == CloseChoice::Tray
               ? CloseResolution::Tray : CloseResolution::Quit;
}

// ---------------------------------------------------------------------------
// File I/O (UTF-8 text).
// ---------------------------------------------------------------------------

std::optional<std::string> read_file_text(std::wstring_view path) {
    std::ifstream in(std::wstring(path), std::ios::binary);
    if (!in) return std::nullopt;
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

bool write_file_text(std::wstring_view path, std::string_view content) {
    // Ensure parent dir exists.
    fs::path p(path);
    if (p.has_parent_path()) {
        std::error_code ec;
        fs::create_directories(p.parent_path(), ec);
    }
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    return out.good();
}

// ---------------------------------------------------------------------------
// Timestamp.
// ---------------------------------------------------------------------------

std::string iso8601_now() {
    using namespace std::chrono;
    auto now = system_clock::now();
    std::time_t t = system_clock::to_time_t(now);
    std::tm tm_buf = {};
    localtime_s(&tm_buf, &t);
    char buf[64];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%S", &tm_buf);
    std::ostringstream ss;
    ss << buf;
    return ss.str();
}

// ---------------------------------------------------------------------------
// Model discovery.
// ---------------------------------------------------------------------------

namespace {
struct WindowsModel {
    const wchar_t* id;
    const wchar_t* label;
    const char* path_setting;
    const wchar_t* directory;
    std::initializer_list<const wchar_t*> files;
};

// Keep the required files aligned with ModelPaths and check_model.py.
const WindowsModel kWindowsModels[] = {
    {L"sensevoice", L"SenseVoice Small", "sensevoice_dir", L"SenseVoice-Small/Sensevoice-Small-ONNX",
        {L"SenseVoice-Encoder.fp16.onnx", L"SenseVoice-CTC.fp16.onnx", L"tokenizer.bpe.model"}},
    {L"fun_asr_nano", L"Fun-ASR Nano", "fun_asr_nano_gguf_dir", L"Fun-ASR-Nano/Fun-ASR-Nano-GGUF",
        {L"Fun-ASR-Nano-Encoder-Adaptor.fp16.onnx", L"Fun-ASR-Nano-CTC.fp16.onnx",
         L"Fun-ASR-Nano-Decoder.q5_k.gguf", L"tokens.txt"}},
    {L"qwen_asr", L"Qwen3-ASR 1.7B", "qwen3_asr_gguf_dir", L"Qwen3-ASR/Qwen3-ASR-1.7B",
        {L"qwen3_asr_encoder_frontend.onnx", L"qwen3_asr_encoder_backend.onnx", L"qwen3_asr_llm.gguf"}},
    {L"paraformer", L"Paraformer", "paraformer_dir",
        L"Paraformer/speech_paraformer-large-vad-punc_asr_nat-zh-cn-16k-common-vocab8404-onnx",
        {L"model.onnx", L"tokens.txt"}},
};

using ModelPathSettings = std::vector<std::pair<std::string, std::string>>;

ModelPathSettings read_model_path_settings(std::string_view config) {
    static const std::regex class_start(R"(^class\s+ModelPaths\b.*:\s*(#.*)?$)");
    static const std::regex assignment(R"(^[ \t]+([a-zA-Z0-9_]+)\s*=\s*(.*?)\s*\r?$)");
    std::istringstream stream{std::string(config)};
    ModelPathSettings settings;
    std::string line;
    bool in_model_paths = false;
    while (std::getline(stream, line)) {
        if (!in_model_paths) {
            in_model_paths = std::regex_match(line, class_start);
            continue;
        }
        if (line.empty() || line.front() == '\r' || line.front() == '#') continue;
        if (line.front() != ' ' && line.front() != '\t') break;
        std::smatch match;
        if (std::regex_match(line, match, assignment)) settings.emplace_back(match[1], match[2]);
    }
    return settings;
}

std::optional<fs::path> configured_directory(const ModelPathSettings& settings, std::string_view setting,
                                              const fs::path& fallback, const fs::path& model_base = {}) {
    auto found = std::find_if(settings.rbegin(), settings.rend(), [&](const auto& value) {
        return value.first == setting;
    });
    if (found == settings.rend()) return fallback;

    // ModelPaths uses pathlib joins. Read literal paths without executing Python at GUI startup.
    static const std::regex explicit_path(R"re(^Path\([ \t]*(?:r?(['\"])(.*?)\1[ \t]*)?\)[ \t]*)re");
    static const std::regex relative_path(R"(^model_dir\b[ \t]*)");
    static const std::regex path_part(R"re(^/[ \t]*r?(['\"])(.*?)\1[ \t]*)re");
    std::smatch match;
    std::string expression = found->second;
    fs::path result;
    if (std::regex_search(expression, match, explicit_path)) {
        result = fs::path(std::u8string(match[2].first, match[2].second));
    } else if (!model_base.empty() && std::regex_search(expression, match, relative_path)) {
        result = model_base;
    } else {
        return std::nullopt;
    }
    expression = match.suffix().str();
    while (std::regex_search(expression, match, path_part)) {
        result /= fs::path(std::u8string(match[2].first, match[2].second));
        expression = match.suffix().str();
    }
    if (!expression.empty() && expression.front() != '#') return std::nullopt;
    return result;
}
} // namespace

std::vector<ModelEntry> installed_model_choices(std::wstring_view root) {
    std::vector<ModelEntry> result;
    const fs::path root_path(root);
    const auto config_text = read_file_text((root_path / L"config_server.py").native()).value_or("");
    const auto settings = read_model_path_settings(config_text);
    const auto base = configured_directory(settings, "model_dir", L"models");
    if (!base) return result;
    for (const auto& model : kWindowsModels) {
        const auto dir = configured_directory(settings, model.path_setting, *base / model.directory, *base);
        if (!dir) continue;
        const bool installed = std::all_of(model.files.begin(), model.files.end(), [&](const wchar_t* file) {
            std::error_code error;
            const auto path = root_path / *dir / file;
            return fs::is_regular_file(path, error) && fs::file_size(path, error) > 0 && !error;
        });
        if (installed) result.push_back({model.id, model.label});
    }
    return result;
}

std::wstring resolve_default_model(std::wstring_view root, const std::vector<ModelEntry>& installed) {
    if (installed.empty()) return {};
    auto config = read_file_text((fs::path(root) / L"config_server.py").native());
    if (config) {
        auto choice = read_model_choice(*config);
        if (choice) {
            // The Qwen variant in ServerConfig selects macOS MLX weights only.
            if (choice->starts_with("qwen_asr:")) *choice = "qwen_asr";
            const std::wstring id(choice->begin(), choice->end());
            for (const auto& model : installed) {
                if (model.id == id) return model.id;
            }
        }
    }
    return installed.front().id;
}

// ---------------------------------------------------------------------------
// model_type + qwen_mlx_variant read/write on config_server.py.
// ---------------------------------------------------------------------------

std::optional<std::string> read_model_choice(std::string_view config_text) {
    std::string text(config_text);

    // model_type = '...'
    static const std::regex kType(R"(^[ \t]*model_type\s*=\s*['\"]([A-Za-z0-9_]+)['\"])", std::regex::multiline);
    std::smatch m;
    if (!std::regex_search(text, m, kType)) return std::nullopt;
    std::string engine = m[1].str();

    // qwen_mlx_variant = '...'
    static const std::regex kVariant(R"(^\s*qwen_mlx_variant\s*=\s*['\"]([A-Za-z0-9_.-]+)['\"])");
    std::string variant;
    std::istringstream ss(text);
    std::string line;
    while (std::getline(ss, line)) {
        std::smatch vm;
        if (std::regex_search(line, vm, kVariant)) { variant = vm[1].str(); break; }
    }

    // Only qwen_asr carries a variant. Windows 只有 1.7b / 0.6b 两种规格，
    // 其余（含 MLX 量化名）视为 auto，由 resolve_default_model 按内存解析。
    if (engine == "qwen_asr") {
        if (variant == "1.7" || variant == "1.7b" || variant == "1.7b-8bit") return "qwen_asr:1.7b";
        if (variant == "0.6" || variant == "0.6b" || variant == "0.6b-8bit") return "qwen_asr:0.6b";
        if (variant.empty()) return "qwen_asr";
        return "qwen_asr:auto";
    }
    return engine;
}

bool write_model_choice(std::string& config_text, std::string_view choice) {
    std::string choice_str(choice);
    auto colon = choice_str.find(':');
    std::string engine = colon == std::string::npos ? choice_str : choice_str.substr(0, colon);
    std::string variant = colon == std::string::npos ? "" : choice_str.substr(colon + 1);

    static const std::regex kType(R"(model_type\s*=\s*['\"])[^'\"]+(['\"])");
    std::smatch tm;
    if (!std::regex_search(config_text, tm, kType)) return false;
    config_text.replace(tm[0].first, tm[0].second,
        "model_type = '" + engine + "'");

    if (engine != "qwen_asr" || variant.empty()) return true;

    static const std::regex kVariant(R"(^\s*qwen_mlx_variant\s*=\s*['\"])[^'\"]+(['\"])", std::regex::multiline);
    std::smatch vm;
    if (!std::regex_search(config_text, vm, kVariant)) return false;
    config_text.replace(vm[0].first, vm[0].second,
        "  qwen_mlx_variant = '" + variant + "'");
    return true;
}

// ---------------------------------------------------------------------------
// Model-switch flow helpers.
// ---------------------------------------------------------------------------

PortWait port_wait(bool open, int attempt, int limit) {
    if (!open) return PortWait::Closed;
    if (attempt + 1 >= limit) return PortWait::StillOpen;
    return PortWait::KeepWaiting;
}

bool server_must_restart(std::string_view loaded, std::string_view selected) {
    return !loaded.empty() && loaded != selected;
}

std::string remembered_server_model(std::string_view stamped, std::string_view launching) {
    std::string trimmed(stamped);
    // Trim whitespace.
    size_t start = trimmed.find_first_not_of(" \t\r\n");
    size_t end = trimmed.find_last_not_of(" \t\r\n");
    if (start == std::string::npos) return std::string(launching);
    trimmed = trimmed.substr(start, end - start + 1);
    return trimmed.empty() ? std::string(launching) : trimmed;
}

bool should_record_launch_model(std::string_view stamped, bool port_open) {
    std::string trimmed(stamped);
    size_t start = trimmed.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return !port_open;
    size_t end = trimmed.find_last_not_of(" \t\r\n");
    trimmed = trimmed.substr(start, end - start + 1);
    return trimmed.empty() && !port_open;
}

std::string loaded_model_after_probe(std::string_view stamped, std::string_view launching, bool port_open) {
    std::string trimmed(stamped);
    size_t start = trimmed.find_first_not_of(" \t\r\n");
    size_t end = trimmed.find_last_not_of(" \t\r\n");
    bool missing = (start == std::string::npos);
    if (!missing) { trimmed = trimmed.substr(start, end - start + 1); missing = trimmed.empty(); }
    if (missing && port_open) return "unknown";
    return remembered_server_model(stamped, launching);
}

// ---------------------------------------------------------------------------
// Log follow decision.
// ---------------------------------------------------------------------------

bool log_should_follow(double distance_from_bottom, double threshold) {
    return distance_from_bottom <= threshold;
}

// ---------------------------------------------------------------------------
// Batch launch argument builder (maps Swift ShellCore.batchArguments).
// ---------------------------------------------------------------------------

std::optional<std::wstring> first_dropped_path(const std::vector<std::wstring>& paths) {
    for (auto& p : paths) {
        size_t s = p.find_first_not_of(L" \t\r\n");
        if (s != std::wstring::npos) {
            size_t e = p.find_last_not_of(L" \t\r\n");
            return p.substr(s, e - s + 1);
        }
    }
    return std::nullopt;
}

namespace {
bool accepts_model(const std::string& model) {
    static const std::set<std::string> kIds = {
        "sensevoice", "fun_asr_nano", "qwen_asr", "paraformer", "qwen_asr:1.7b", "qwen_asr:0.6b",
    };
    return kIds.contains(model);
}
} // namespace

std::vector<std::wstring> batch_arguments(
    std::wstring_view target,
    bool recursive, bool split_long, bool force, bool hidden,
    bool start_server, bool stop_server,
    std::string_view model,
    std::wstring_view exe_path)
{
    std::vector<std::wstring> args;
    // exe_path is the exe (or "python" + batch_transcribe.py); batch_arguments only fills argv[1:].
    std::wstring trimmed(target);
    {
        size_t s = trimmed.find_first_not_of(L" \t\r\n");
        size_t e = trimmed.find_last_not_of(L" \t\r\n");
        if (s == std::wstring::npos) return {};  // empty target → caller should handle
        trimmed = trimmed.substr(s, e - s + 1);
    }
    if (!accepts_model(std::string(model))) return {};

    args.push_back(trimmed);

    // Build --model value.
    if (model.find(':') == std::string::npos) {
        std::wstring w(model.begin(), model.end());
        args.push_back(L"--model");
        args.push_back(w);
    } else {
        // "qwen_asr:1.7b" → --model qwen_asr --qwen-variant 1.7b
        auto colon = model.find(':');
        std::wstring w_engine(model.begin(), model.begin() + colon);
        std::wstring w_variant(model.begin() + colon + 1, model.end());
        args.push_back(L"--model");
        args.push_back(w_engine);
    }

    if (!recursive)   args.push_back(L"--no-recursive");
    if (!split_long)  args.push_back(L"--no-long-fallback");
    if (force)        args.push_back(L"--force");
    if (hidden)       args.push_back(L"--hidden");
    if (!start_server) args.push_back(L"--no-start-server");
    if (stop_server)  args.push_back(L"--stop-server");

    return args;
}
