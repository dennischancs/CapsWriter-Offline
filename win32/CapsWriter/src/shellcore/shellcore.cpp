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
const wchar_t* kModelCatalog[11][2] = {
    { L"sensevoice",       L"SenseVoice Small" },
    { L"fun_asr_nano",     L"Fun-ASR Nano" },
    { L"qwen_asr:1.7b",    L"Qwen3-ASR 1.7B 8bit" },
    { L"qwen_asr:1.7b-6bit",  L"Qwen3-ASR 1.7B 6bit" },
    { L"qwen_asr:1.7b-4bit",  L"Qwen3-ASR 1.7B 4bit" },
    { L"qwen_asr:1.7b-mxfp4", L"Qwen3-ASR 1.7B mxfp4" },
    { L"qwen_asr:0.6b",    L"Qwen3-ASR 0.6B 8bit" },
    { L"qwen_asr:0.6b-6bit",  L"Qwen3-ASR 0.6B 6bit" },
    { L"qwen_asr:0.6b-4bit",  L"Qwen3-ASR 0.6B 4bit" },
    { L"qwen_asr:0.6b-mxfp4", L"Qwen3-ASR 0.6B mxfp4" },
    { L"paraformer",       L"Paraformer" },
};

bool has_weights_in(const fs::path& dir) {
    if (!fs::is_directory(dir)) return false;
    static const wchar_t* kNames[] = {
        L"model.safetensors", L"model.onnx", L"encoder.onnx",
        L"model.int8.onnx",
    };
    for (auto& name : kNames) {
        if (fs::exists(dir / name)) return true;
    }
    // Nested weight file fallback.
    std::error_code ec;
    for (auto& entry : fs::recursive_directory_iterator(dir, ec)) {
        if (entry.is_regular_file()) {
            auto name = entry.path().filename().wstring();
            if (name.find(L"model.safetensors") != std::wstring::npos) return true;
            if (name.find(L".onnx") != std::wstring::npos) return true;
        }
    }
    return false;
}

bool directory_has_weights(const fs::path& base, const wchar_t* subfolder) {
    return has_weights_in(base / subfolder);
}

// qwen model folders → id mapping (subfolder names under models/mlx).
const wchar_t* qwen_folder_for_id(const wchar_t* id) {
    // Strip "qwen_asr:" prefix.
    if (wcsncmp(id, L"qwen_asr:", 9) != 0) return nullptr;
    const wchar_t* variant = id + 9;
    // Map "1.7b" → "Qwen3-ASR-1.7B-8bit", "1.7b-6bit" → "Qwen3-ASR-1.7B-6bit" etc.
    // First exact matches.
    static const wchar_t* kFolderMap[9][2] = {
        { L"1.7b",         L"Qwen3-ASR-1.7B-8bit" },
        { L"1.7b-6bit",    L"Qwen3-ASR-1.7B-6bit" },
        { L"1.7b-4bit",    L"Qwen3-ASR-1.7B-4bit" },
        { L"1.7b-mxfp4",   L"Qwen3-ASR-1.7B-mxfp4" },
        { L"0.6b",         L"Qwen3-ASR-0.6B-8bit" },
        { L"0.6b-6bit",    L"Qwen3-ASR-0.6B-6bit" },
        { L"0.6b-4bit",    L"Qwen3-ASR-0.6B-4bit" },
        { L"0.6b-mxfp4",   L"Qwen3-ASR-0.6B-mxfp4" },
        { L"1.7b-8bit",    L"Qwen3-ASR-1.7B-8bit" },
    };
    for (auto& pair : kFolderMap) {
        if (_wcsicmp(variant, pair[0]) == 0) return pair[1];
    }
    return nullptr;
}
} // namespace

std::vector<ModelEntry> installed_model_choices(std::wstring_view root) {
    std::vector<ModelEntry> result;
    fs::path base(root);

    // Collect all directories under models/ (and models/mlx/ for macOS layout)
    // that contain weight files — we'll match them to known IDs by name substring.
    std::vector<fs::path> candidate_dirs;
    auto scan_dirs = [&](const fs::path& p) {
        std::error_code ec;
        if (!fs::is_directory(p, ec)) return;
        for (auto& entry : fs::directory_iterator(p, ec)) {
            if (entry.is_directory(ec)) {
                if (has_weights_in(entry.path())) candidate_dirs.push_back(entry.path());
            }
        }
    };
    // Windows packaged layout: models/<name>/...
    scan_dirs(base / L"models");
    // macOS layout: models/mlx/<name>/...
    scan_dirs(base / L"models" / L"mlx");

    // Also scan nested once more to catch any model we missed.
    std::error_code ec2;
    for (auto& entry : fs::directory_iterator(base / L"models", ec2)) {
        if (entry.is_directory(ec2) && has_weights_in(entry.path())) {
            candidate_dirs.push_back(entry.path());
        }
    }

    // Deduplicate.
    std::sort(candidate_dirs.begin(), candidate_dirs.end());
    candidate_dirs.erase(std::unique(candidate_dirs.begin(), candidate_dirs.end()), candidate_dirs.end());

    // Match each candidate dir to a known model ID.
    auto to_lower = [](std::wstring s) {
        std::transform(s.begin(), s.end(), s.begin(),
            [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
        return s;
    };

    for (auto& dir : candidate_dirs) {
        std::wstring name = to_lower(dir.filename().wstring());

        // SenseVoice variants — matches any dir containing "sensevoice".
        if (name.find(L"sensevoice") != std::wstring::npos) {
            result.push_back({ L"sensevoice", L"SenseVoice Small" });
            continue;
        }
        // Fun-ASR variants.
        if (name.find(L"fun-asr") != std::wstring::npos || name.find(L"fun_asr") != std::wstring::npos) {
            result.push_back({ L"fun_asr_nano", L"Fun-ASR Nano" });
            continue;
        }
        // Paraformer.
        if (name.find(L"paraformer") != std::wstring::npos) {
            result.push_back({ L"paraformer", L"Paraformer" });
            continue;
        }
        // Qwen3-ASR variants — matches dir containing "qwen3-asr" or "qwen_asr".
        if (name.find(L"qwen3-asr") != std::wstring::npos || name.find(L"qwen_asr") != std::wstring::npos) {
            // Try to determine variant from folder name.
            std::wstring variant = L"1.7b";  // default
            if (name.find(L"0.6") != std::wstring::npos) variant = L"0.6b";
            if (name.find(L"4bit") != std::wstring::npos) variant += L"-4bit";
            else if (name.find(L"6bit") != std::wstring::npos) variant += L"-6bit";
            else if (name.find(L"mxfp4") != std::wstring::npos) variant += L"-mxfp4";

            std::wstring id = L"qwen_asr:" + variant;
            // Find display label.
            std::wstring label = L"Qwen3-ASR";
            for (int i = 0; i < 11; ++i) {
                if (_wcsicmp(id.c_str(), kModelCatalog[i][0]) == 0) {
                    label = kModelCatalog[i][1];
                    break;
                }
            }
            result.push_back({ id, label });
            continue;
        }
    }

    // Deduplicate results by id.
    std::set<std::wstring> seen;
    std::vector<ModelEntry> deduped;
    for (auto& e : result) {
        if (seen.insert(e.id).second) deduped.push_back(std::move(e));
    }
    return deduped;
}

// ---------------------------------------------------------------------------
// model_type + qwen_mlx_variant read/write on config_server.py.
// ---------------------------------------------------------------------------

std::optional<std::string> read_model_choice(std::string_view config_text) {
    std::string text(config_text);

    // model_type = '...'
    static const std::regex kType(R"(model_type\s*=\s*['\"]([A-Za-z0-9_]+)['\"])");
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

    // Only qwen_asr carries a variant.
    static const std::set<std::string> kQwenVariants = {
        "1.7b", "1.7b-8bit", "1.7b-6bit", "1.7b-4bit", "1.7b-mxfp4",
        "0.6b", "0.6b-8bit", "0.6b-6bit", "0.6b-4bit", "0.6b-mxfp4",
    };

    if (engine == "qwen_asr") {
        if (variant.empty()) return "qwen_asr";
        // Normalize aliases.
        if (variant == "1.7" || variant == "1.7b") variant = "1.7b";
        if (variant == "0.6" || variant == "0.6b") variant = "0.6b";
        return "qwen_asr:" + (kQwenVariants.count(variant) ? variant : variant);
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
// Qwen auto variant resolution.
// ---------------------------------------------------------------------------

std::string resolve_auto_variant(uint64_t memory_bytes, const std::vector<std::wstring>& installed_qwen_folders) {
    // Match folder names to qwen catalog.
    static const wchar_t* kLargeOrder[4] = {
        L"1.7b", L"1.7b-6bit", L"1.7b-4bit", L"1.7b-mxfp4",
    };
    static const wchar_t* kSmallOrder[4] = {
        L"0.6b", L"0.6b-6bit", L"0.6b-4bit", L"0.6b-mxfp4",
    };
    const wchar_t** order = memory_bytes >= (uint64_t)16 * 1024 * 1024 * 1024
                            ? kLargeOrder : kSmallOrder;
    const int kOrderSize = 4;

    for (int i = 0; i < kOrderSize; ++i) {
        const wchar_t* variant = order[i];
        auto* folder = qwen_folder_for_id((std::wstring(L"qwen_asr:") + variant).c_str());
        if (!folder) continue;
        auto it = std::find_if(installed_qwen_folders.begin(), installed_qwen_folders.end(),
            [folder](const std::wstring& f) { return _wcsicmp(f.c_str(), folder) == 0; });
        if (it != installed_qwen_folders.end()) {
            // Convert wchar variant → std::string variant.
            size_t len = wcslen(variant);
            std::string v(len, '\0');
            for (size_t j = 0; j < len; ++j) v[j] = static_cast<char>(variant[j]);
            return v;
        }
    }
    return memory_bytes >= (uint64_t)16 * 1024 * 1024 * 1024 ? "1.7b" : "0.6b";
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
        "sensevoice", "fun_asr_nano", "qwen_asr", "paraformer",
    };
    if (kIds.count(model)) return true;
    // Also accept catalog entries with colons (convert wchar_t* to std::string).
    for (int i = 0; i < 11; ++i) {
        const wchar_t* cid_w = kModelCatalog[i][0];
        // Convert wchar → narrow (ASCII only for model IDs).
        std::string cid;
        while (*cid_w) { cid.push_back(static_cast<char>(*cid_w)); ++cid_w; }
        if (model == cid) return true;
    }
    return false;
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
