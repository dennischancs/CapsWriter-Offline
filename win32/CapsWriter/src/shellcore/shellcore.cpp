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
#include <cctype>
#include <chrono>
#include <ctime>
#include <fstream>
#include <filesystem>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <regex>
#include <set>
#include <system_error>
#include <unordered_map>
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
struct ModelFile {
    const wchar_t* name;
    const char* path_setting = nullptr;
    const char* argument = nullptr;
};

struct WindowsModel {
    const wchar_t* id;
    const wchar_t* label;
    const char* path_setting;
    const wchar_t* directory;
    std::initializer_list<ModelFile> files;
    const char* argument_class = nullptr;
    bool extracted_flat = false;
};

// Keep the required files aligned with ModelPaths and check_model.py.
const std::initializer_list<ModelFile> kQwenFiles = {
    {L"qwen3_asr_encoder_frontend.onnx", "qwen3_asr_gguf_encoder_frontend", "encoder_frontend_fn"},
    {L"qwen3_asr_encoder_backend.onnx", "qwen3_asr_gguf_encoder_backend", "encoder_backend_fn"},
    {L"qwen3_asr_llm.gguf", "qwen3_asr_gguf_llm_decode", "llm_fn"},
};
const wchar_t kQwen4bitDirectory[] = L"Qwen3-ASR/Qwen3-ASR-1.7B-4bit";
const wchar_t kQwen4bitLabel[] = L"Qwen3-ASR 1.7B 4bit";

const WindowsModel kWindowsModels[] = {
    {L"sensevoice", L"SenseVoice Small", "sensevoice_dir", L"SenseVoice-Small/Sensevoice-Small-ONNX",
        {{L"SenseVoice-Encoder.fp16.onnx", "sensevoice_encoder", "encoder_path"},
         {L"SenseVoice-CTC.fp16.onnx", "sensevoice_decoder", "decoder_path"},
         {L"tokenizer.bpe.model", "sensevoice_tokenizer", "tokenizer_path"}}, "SenseVoiceArgs", true},
    {L"fun_asr_nano", L"Fun-ASR Nano", "fun_asr_nano_gguf_dir", L"Fun-ASR-Nano/Fun-ASR-Nano-GGUF",
        {{L"Fun-ASR-Nano-Encoder-Adaptor.fp16.onnx", "fun_asr_nano_gguf_encoder_adaptor", "encoder_onnx_path"},
         {L"Fun-ASR-Nano-CTC.fp16.onnx", "fun_asr_nano_gguf_ctc", "ctc_onnx_path"},
         {L"Fun-ASR-Nano-Decoder.q5_k.gguf", "fun_asr_nano_gguf_llm_decode", "decoder_gguf_path"},
         {L"tokens.txt", "fun_asr_nano_gguf_token", "tokens_path"}}, "FunASRNanoGGUFArgs", true},
    {L"qwen_asr:1.7b-6bit", L"Qwen3-ASR 1.7B 6bit", nullptr, L"Qwen3-ASR/Qwen3-ASR-1.7B-6bit", kQwenFiles},
    {L"qwen_asr:legacy", L"Qwen3-ASR 1.7B", "qwen3_asr_gguf_dir", L"Qwen3-ASR/Qwen3-ASR-1.7B",
        kQwenFiles, "Qwen3ASRGGUFArgs"},
    {L"qwen_asr:0.6b-mxfp4", L"Qwen3-ASR 0.6B MXFP4", nullptr, L"Qwen3-ASR/Qwen3-ASR-0.6B-MXFP4", kQwenFiles},
    {L"paraformer", L"Paraformer", "paraformer_dir",
        L"Paraformer/speech_paraformer-large-vad-punc_asr_nat-zh-cn-16k-common-vocab8404-onnx",
        {{L"model.onnx", "paraformer_model", "paraformer"},
         {L"tokens.txt", "paraformer_tokens", "tokens"}}, "ParaformerArgs"},
};

using ModelPathSettings = std::unordered_map<std::string, std::optional<fs::path>>;

void trim_path_expression(std::string_view& expression) {
    const auto start = expression.find_first_not_of(" \t");
    expression.remove_prefix(start == std::string_view::npos ? expression.size() : start);
}

std::optional<fs::path> take_path_literal(std::string_view& remaining) {
    auto expression = remaining;
    trim_path_expression(expression);
    const bool raw = expression.starts_with('r') || expression.starts_with('R');
    if (raw) expression.remove_prefix(1);
    if (expression.empty() || (expression.front() != '\'' && expression.front() != '"')) return std::nullopt;
    const char quote = expression.front();
    std::u8string decoded;
    for (size_t i = 1; i < expression.size(); ++i) {
        const char ch = expression[i];
        if (ch == quote) {
            expression.remove_prefix(i + 1);
            trim_path_expression(expression);
            try {
                auto path = fs::path(decoded);
                remaining = expression;
                return path;
            } catch (const std::system_error&) {
                return std::nullopt;
            }
        }
        if (ch == '\\' && i + 1 < expression.size()) {
            const char next = expression[++i];
            if (raw || (next != '\\' && next != '\'' && next != '"')) {
                if (!raw && std::string_view("abfnrtv01234567xNuU").find(next) != std::string_view::npos)
                    return std::nullopt;
                decoded.push_back(u8'\\');
            }
            decoded.push_back(static_cast<char8_t>(next));
        } else {
            decoded.push_back(static_cast<char8_t>(ch));
        }
    }
    return std::nullopt;
}

// Resolve the literal paths, pathlib joins and references used by the shipped config.
// A configured expression we cannot resolve must not make a different file look installed.
std::optional<fs::path> resolve_path_expression(std::string_view expression, const std::string& section,
                                               const ModelPathSettings& settings) {
    static const std::regex reference(R"(^((?:ModelPaths\.)?)([A-Za-z_]\w*)(?:\.(as_posix\(\)|name))?[ \t]*)");
    std::match_results<std::string_view::const_iterator> match;
    fs::path result;
    if (expression.starts_with("Path(")) {
        expression.remove_prefix(5);
        trim_path_expression(expression);
        if (!expression.starts_with(')')) {
            const auto path = take_path_literal(expression);
            if (!path || !expression.starts_with(')')) return std::nullopt;
            result = *path;
        }
        expression.remove_prefix(1);
        trim_path_expression(expression);
    } else if (const auto path = take_path_literal(expression)) {
        result = *path;
    } else if (std::regex_search(expression.begin(), expression.end(), match, reference)) {
        const auto key = (match[1].length() ? match[1].str() : section + ".") + match[2].str();
        const auto found = settings.find(key);
        if (found == settings.end() || !found->second) return std::nullopt;
        result = match[3] == "name" ? found->second->filename() : *found->second;
        expression.remove_prefix(static_cast<size_t>(match.length()));
    } else {
        return std::nullopt;
    }
    while (expression.starts_with('/')) {
        expression.remove_prefix(1);
        const auto path = take_path_literal(expression);
        if (!path) return std::nullopt;
        result /= *path;
    }
    if (!expression.empty() && expression.front() != '#') return std::nullopt;
    return result;
}

ModelPathSettings read_model_path_settings(std::string_view config) {
    static const std::regex class_start(R"re(^class\s+([A-Za-z_]\w*)(?:\([^)]*\))?\s*:\s*(#.*)?$)re");
    static const std::regex assignment(R"(^([ \t]+)([A-Za-z_]\w*)[ \t]*=[ \t]*(.*?)[ \t\r]*$)");
    std::istringstream stream{std::string(config)};
    ModelPathSettings settings;
    std::string section;
    size_t class_indent = 0;
    std::string line;
    while (std::getline(stream, line)) {
        if (line.ends_with('\r')) line.pop_back();
        const auto content = line.find_first_not_of(" \t");
        if (content == std::string::npos || line[content] == '#') continue;
        std::smatch match;
        if (content == 0) {
            section = std::regex_match(line, match, class_start) ? match[1].str() : std::string{};
            class_indent = 0;
            continue;
        }
        if (section.empty()) continue;
        if (class_indent == 0) class_indent = content;
        if (content == class_indent && std::regex_match(line, match, assignment)) {
            const auto key = section + "." + match[2].str();
            auto value = resolve_path_expression(match[3].str(), section, settings);
            settings.insert_or_assign(key, std::move(value));
        }
    }
    return settings;
}

std::optional<fs::path> configured_path(const ModelPathSettings& settings, const std::string& key,
                                        std::optional<fs::path> fallback) {
    const auto found = settings.find(key);
    return found == settings.end() ? std::move(fallback) : found->second;
}

bool ready_model_file(const fs::path& file) {
    std::error_code error;
    return fs::is_regular_file(file, error) && fs::file_size(file, error) > 0 && !error;
}

bool model_files_ready(const fs::path& root, const std::vector<fs::path>& files,
                       const std::optional<fs::path>& flat_from) {
    if (std::all_of(files.begin(), files.end(), [&](const auto& file) { return ready_model_file(root / file); }))
        return true;
    return flat_from && std::all_of(files.begin(), files.end(), [&](const auto& file) {
        return file.parent_path() == *flat_from && ready_model_file(root / flat_from->parent_path() / file.filename());
    });
}

bool same_windows_path(const fs::path& first, const fs::path& second) {
    const auto left = first.lexically_normal().make_preferred();
    const auto right = second.lexically_normal().make_preferred();
    return ::CompareStringOrdinal(left.c_str(), -1, right.c_str(), -1, TRUE) == CSTR_EQUAL;
}

const wchar_t* installed_model_label(const WindowsModel& model, const fs::path& root,
                                    const std::optional<fs::path>& base, const ModelPathSettings& settings) {
    const auto standard = base ? std::optional{*base / model.directory} : std::nullopt;
    if (!model.path_setting) {
        const auto ready = standard && std::all_of(model.files.begin(), model.files.end(), [&](const auto& file) {
            return ready_model_file(root / *standard / file.name);
        });
        return ready ? model.label : nullptr;
    }
    const auto dir = configured_path(settings, std::string("ModelPaths.") + model.path_setting, standard);
    const bool legacy_qwen = std::wstring_view(model.id) == L"qwen_asr:legacy";
    const auto flat_from = model.extracted_flat && dir == standard ? dir : std::nullopt;
    const std::string argument_class = model.argument_class;
    const auto argument_dir = legacy_qwen ? configured_path(settings, argument_class + ".model_dir", dir)
                                          : std::nullopt;
    std::vector<fs::path> checked_files;
    std::vector<fs::path> engine_files;
    for (const auto& file : model.files) {
        const auto checked = configured_path(settings, std::string("ModelPaths.") + file.path_setting,
                                             dir ? std::optional{*dir / file.name} : std::nullopt);
        if (!legacy_qwen) {
            if (!checked || checked->empty()) return nullptr;
            checked_files.push_back(*checked);
        }
        if (legacy_qwen) {
            const auto name = configured_path(settings, argument_class + "." + file.argument,
                                              checked ? std::optional{checked->filename()} : std::nullopt);
            if (!argument_dir || !name || name->empty()) return nullptr;
            engine_files.push_back(*argument_dir / *name);
        } else {
            const auto path = configured_path(settings, argument_class + "." + file.argument, *checked);
            if (!path || path->empty()) return nullptr;
            engine_files.push_back(*path);
        }
    }
    if (legacy_qwen && standard) {
        const auto renamed = *base / kQwen4bitDirectory;
        const auto follows_layout = [&](const fs::path& directory) {
            return std::equal(engine_files.begin(), engine_files.end(), model.files.begin(), model.files.end(),
                [&](const auto& configured, const auto& file) {
                    return same_windows_path(root / configured, root / directory / file.name);
                });
        };
        if (follows_layout(*standard) || follows_layout(renamed)) {
            const auto ready = std::all_of(model.files.begin(), model.files.end(), [&](const auto& file) {
                return ready_model_file(root / renamed / file.name);
            });
            if (ready) return kQwen4bitLabel;
        }
    }
    const auto ready = model_files_ready(root, checked_files, flat_from) &&
                       model_files_ready(root, engine_files, flat_from);
    return ready ? model.label : nullptr;
}

bool is_qwen_id(std::wstring_view id) {
    return id == L"qwen_asr" || id.starts_with(L"qwen_asr:");
}

const std::regex kModelType(R"re(^([ \t]*model_type[ \t]*=[ \t]*)(['"])([A-Za-z0-9_]+)\2)re",
    std::regex::multiline);
const std::regex kWindowsVariant(R"re(^([ \t]*qwen_gguf_variant[ \t]*=[ \t]*)(['"])([A-Za-z0-9_.-]+)\2)re",
    std::regex::multiline);
} // namespace

std::vector<ModelEntry> installed_model_choices(std::wstring_view root) {
    std::vector<ModelEntry> result;
    const fs::path root_path(root);
    const auto config_text = read_file_text((root_path / L"config_server.py").native()).value_or("");
    const auto settings = read_model_path_settings(config_text);
    const auto base = configured_path(settings, "ModelPaths.model_dir", L"models");
    for (const auto& model : kWindowsModels) {
        if (const auto label = installed_model_label(model, root_path, base, settings)) {
            result.push_back({model.id, label});
        }
    }
    return result;
}

std::wstring resolve_default_model(std::wstring_view root, const std::vector<ModelEntry>& installed) {
    if (installed.empty()) return {};
    auto config = read_file_text((fs::path(root) / L"config_server.py").native());
    if (config) {
        const auto choice = read_model_choice(*config);
        if (choice) {
            const std::wstring id(choice->begin(), choice->end());
            const auto has_model = [&](std::wstring_view selected) {
                return std::any_of(installed.begin(), installed.end(),
                    [&](const ModelEntry& model) { return model.id == selected; });
            };
            if (has_model(id)) return id;
            if (is_qwen_id(id)) {
                if (has_model(L"qwen_asr")) return L"qwen_asr";  // Legacy service knows one GGUF layout.
                if (std::any_of(installed.begin(), installed.end(), [](const ModelEntry& model) {
                    return is_qwen_id(model.id);
                })) {
                    // Let the updated service resolve its automatic priority without pinning a model.
                    return id == L"qwen_asr" ? id : L"qwen_asr:auto";
                }
            }
        }
    }
    const auto& fallback = installed.front().id;
    return is_qwen_id(fallback) && fallback != L"qwen_asr" ? L"qwen_asr:auto" : fallback;
}

// ---------------------------------------------------------------------------
// Windows model_type and optional qwen_gguf_variant in config_server.py.
// ---------------------------------------------------------------------------

std::optional<std::string> read_model_choice(std::string_view config_text) {
    std::string text(config_text);

    std::smatch m;
    if (!std::regex_search(text, m, kModelType)) return std::nullopt;
    const std::string engine = m[3].str();
    if (engine == "qwen_asr" && std::regex_search(text, m, kWindowsVariant)) {
        std::string variant = m[3].str();
        std::transform(variant.begin(), variant.end(), variant.begin(),
            [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        if (variant != "auto") return engine + ":" + variant;
    }
    return engine;
}

bool write_model_choice(std::string& config_text, std::string_view choice) {
    std::string choice_str(choice);
    auto colon = choice_str.find(':');
    std::string engine = colon == std::string::npos ? choice_str : choice_str.substr(0, colon);
    std::string variant = colon == std::string::npos ? "" : choice_str.substr(colon + 1);

    std::smatch tm;
    if (!std::regex_search(config_text, tm, kModelType)) return false;
    config_text.replace(static_cast<size_t>(tm.position(3)), static_cast<size_t>(tm.length(3)), engine);

    if (engine != "qwen_asr" || variant.empty()) return true;

    std::smatch vm;
    if (std::regex_search(config_text, vm, kWindowsVariant)) {
        config_text.replace(static_cast<size_t>(vm.position(3)), static_cast<size_t>(vm.length(3)), variant);
    } else {
        if (!std::regex_search(config_text, tm, kModelType)) return false;
        const auto indent = tm[1].str();
        const auto eol = config_text.find('\n', static_cast<size_t>(tm.position()));
        const char* newline = eol != std::string::npos && eol > 0 && config_text[eol - 1] == '\r' ? "\r\n" : "\n";
        const auto position = eol == std::string::npos ? config_text.size() : eol + 1;
        const auto line = indent.substr(0, indent.find_first_not_of(" \t")) + "qwen_gguf_variant = '" + variant + "'";
        config_text.insert(position, eol == std::string::npos ? newline + line : line + newline);
    }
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
        "qwen_asr:auto", "qwen_asr:legacy", "qwen_asr:1.7b-6bit", "qwen_asr:0.6b-mxfp4",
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

    args.push_back(L"--model");
    args.emplace_back(model.begin(), model.end());

    if (!recursive)   args.push_back(L"--no-recursive");
    if (!split_long)  args.push_back(L"--no-long-fallback");
    if (force)        args.push_back(L"--force");
    if (hidden)       args.push_back(L"--hidden");
    if (!start_server) args.push_back(L"--no-start-server");
    if (stop_server)  args.push_back(L"--stop-server");

    return args;
}
