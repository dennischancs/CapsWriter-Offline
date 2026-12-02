#include "process/process_manager.h"
#include <sstream>
#include <string>
#include <string_view>
#include <tlhelp32.h>
#include <algorithm>
#include <unordered_map>
#include <cwctype>
#include <chrono>

namespace {

// Windows treats backslashes immediately before a quote as escape characters.
// Double trailing backslashes so a path such as D:\ keeps its closing quote.
void append_quoted_arg(std::wstring& command, std::wstring_view argument) {
    command.push_back(L'"');
    size_t backslashes = 0;
    for (const wchar_t ch : argument) {
        if (ch == L'\\') {
            ++backslashes;
            continue;
        }
        command.append(ch == L'"' ? 2 * backslashes + 1 : backslashes, L'\\');
        command.push_back(ch);
        backslashes = 0;
    }
    command.append(2 * backslashes, L'\\');
    command.push_back(L'"');
}

// Recursively collect all descendant PIDs of `root_pid` via CreateToolhelp32Snapshot.
// Returns pids whose parent chain eventually leads back to root_pid.
// Also filters out processes whose exe name contains "start_server" (case-insensitive).
// Swift equivalent: ShellCore.transcriptionStopPids + keepsServerProcess.
std::vector<DWORD> collect_descendant_pids(DWORD root_pid) {
    std::vector<PROCESSENTRY32W> all;
    HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnap == INVALID_HANDLE_VALUE) return {};

    PROCESSENTRY32W pe = {};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(hSnap, &pe)) {
        do {
            all.push_back(pe);
        } while (Process32NextW(hSnap, &pe));
    }
    CloseHandle(hSnap);

    // Build lookup: pid → parent_pid.
    std::unordered_map<DWORD, DWORD> parent_of;
    std::unordered_map<DWORD, std::wstring> exe_name_of;
    for (auto& e : all) {
        parent_of[e.th32ProcessID] = e.th32ParentProcessID;
        exe_name_of[e.th32ProcessID] = e.szExeFile;
    }

    // Walk chain up from each pid; if we reach root_pid → descendant.
    auto is_descendant = [&](DWORD pid) -> bool {
        DWORD cur = pid;
        int guard = 0;
        while (cur != 0 && guard++ < 100) {
            if (cur == root_pid) return true;
            auto it = parent_of.find(cur);
            if (it == parent_of.end()) return false;
            cur = it->second;
        }
        return false;
    };

    auto is_start_server = [&](DWORD pid) -> bool {
        auto it = exe_name_of.find(pid);
        if (it == exe_name_of.end()) return false;
        std::wstring name = it->second;
        std::transform(name.begin(), name.end(), name.begin(),
            [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
        return name.find(L"start_server") != std::wstring::npos;
    };

    std::vector<DWORD> result;
    for (auto& [pid, pp] : parent_of) {
        if (pid == root_pid) continue;  // skip root itself (we have h_process_ for that)
        if (is_descendant(pid) && !is_start_server(pid)) {
            result.push_back(pid);
        }
    }
    return result;
}

// Terminate a pid without requiring PROCESS_QUERY_LIMITED_INFORMATION + PROCESS_TERMINATE.
// Ignores access errors — best effort.
void terminate_pid(DWORD pid, UINT exit_code = 1) {
    HANDLE h = OpenProcess(PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return;
    TerminateProcess(h, exit_code);
    CloseHandle(h);
}

} // namespace

ProcessManager::ProcessManager() = default;

ProcessManager::~ProcessManager() {
    if (running_.load()) Stop(3000);
    if (wait_thread_.joinable()) wait_thread_.join();
    CloseAll();
}

void ProcessManager::CloseAll() {
    if (h_pipe_read_)  { CloseHandle(h_pipe_read_);  h_pipe_read_  = nullptr; }
    if (h_pipe_write_) { CloseHandle(h_pipe_write_); h_pipe_write_ = nullptr; }
    if (h_process_)    { CloseHandle(h_process_);    h_process_    = nullptr; }
    pid_ = 0;
}

bool ProcessManager::Start(const ProcessConfig& cfg, OutputCb on_line, ExitCb on_exit) {
    if (running_.load()) return false;
    if (wait_thread_.joinable()) wait_thread_.join();
    CloseAll();
    process_ended_.store(false);

    on_line_ = std::move(on_line);
    on_exit_ = std::move(on_exit);

    // ---- Create anonymous pipe (inheritable handles so child can write).
    SECURITY_ATTRIBUTES sa = {};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    sa.lpSecurityDescriptor = nullptr;

    HANDLE read_side = nullptr, write_side = nullptr;
    if (!CreatePipe(&read_side, &write_side, &sa, 0)) return false;
    // Tell system not to inherit the read side back into our main thread handle table —
    // we'll read from the one we keep.
    SetHandleInformation(read_side, HANDLE_FLAG_INHERIT, 0);

    // ---- Build command line: "<exe> arg1 arg2 ..."
    std::wstring cmd;
    append_quoted_arg(cmd, cfg.exe);
    for (const auto& arg : cfg.args) {
        cmd.push_back(L' ');
        append_quoted_arg(cmd, arg);
    }

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags     = STARTF_USESTDHANDLES;
    si.hStdInput   = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput  = write_side;
    si.hStdError   = write_side;  // merge stderr into stdout

    PROCESS_INFORMATION pi = {};

    bool created = CreateProcessW(
        nullptr, cmd.data(),
        nullptr, nullptr,
        TRUE,  // inherit handles → critical for pipe write side
        CREATE_NO_WINDOW,  // Results are displayed in the GUI.
        nullptr,
        cfg.working_dir.empty() ? nullptr : cfg.working_dir.c_str(),
        &si, &pi
    ) != FALSE;

    // Write side must be closed in parent immediately so the read end
    // can detect EOF when the child exits.
    CloseHandle(write_side);

    if (!created) {
        CloseHandle(read_side);
        CloseAll();
        return false;
    }

    h_process_     = pi.hProcess;
    h_pipe_read_   = read_side;
    pid_           = static_cast<int>(pi.dwProcessId);
    CloseHandle(pi.hThread);  // we don't need the thread handle

    running_.store(true);

    // Reader thread + wait thread.
    pipe_thread_ = std::thread([this] { PipeReaderThread(); });
    wait_thread_ = std::thread([this] { WaitThread(); });

    return true;
}

void ProcessManager::PipeReaderThread() {
    if (!h_pipe_read_) return;
    std::vector<char> buf(4096);
    std::string pending;

    while (true) {
        DWORD available = 0;
        if (!PeekNamedPipe(h_pipe_read_, nullptr, 0, nullptr, &available, nullptr)) break;
        if (available == 0) {
            if (process_ended_.load()) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
            continue;
        }
        DWORD bytes_read = 0;
        BOOL ok = ReadFile(h_pipe_read_, buf.data(),
                           std::min(available, static_cast<DWORD>(buf.size())), &bytes_read, nullptr);
        if (!ok || bytes_read == 0) break;

        pending.append(buf.data(), bytes_read);

        // Older clients update the terminal in place with a bare carriage
        // return. Forward each update so the GUI can edit its progress row.
        // Skipping empty records also handles CRLF split across reads.
        size_t pos = 0;
        while (true) {
            const size_t end = pending.find_first_of("\r\n", pos);
            if (end == std::string::npos) break;
            if (end > pos && on_line_) {
                on_line_(pending.substr(pos, end - pos));
            }
            pos = end + 1;
        }
        if (pos > 0) pending.erase(0, pos);
    }

    // Flush remaining.
    if (!pending.empty() && on_line_) on_line_(std::move(pending));
}

void ProcessManager::WaitThread() {
    if (!h_process_) return;
    WaitForSingleObject(h_process_, INFINITE);

    DWORD exit_code = 0;
    GetExitCodeProcess(h_process_, &exit_code);

    // A long-lived child can still hold the write end after the main child exits.
    process_ended_.store(true);
    if (pipe_thread_.joinable()) pipe_thread_.join();

    running_.store(false);
    if (on_exit_) on_exit_(static_cast<int>(exit_code));
}

bool ProcessManager::Stop(int timeout_ms) {
    if (!h_process_ || !running_.load()) return true;

    Kill();
    return WaitForSingleObject(h_process_, timeout_ms) == WAIT_OBJECT_0;
}

void ProcessManager::Kill() {
    if (!h_process_ || WaitForSingleObject(h_process_, 0) == WAIT_OBJECT_0) return;
    auto descendants = collect_descendant_pids(static_cast<DWORD>(pid_));
    TerminateProcess(h_process_, 1);
    for (DWORD child_pid : descendants) {
        terminate_pid(child_pid, 1);
    }
}

bool ProcessManager::exit_code(int* out) const {
    if (!h_process_) return false;
    DWORD code = 0;
    if (!GetExitCodeProcess(h_process_, &code)) return false;
    if (code == STILL_ACTIVE) return false;
    if (out) *out = static_cast<int>(code);
    return true;
}
