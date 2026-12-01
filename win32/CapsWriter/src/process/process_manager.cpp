#include "process/process_manager.h"
#include <sstream>
#include <string>

ProcessManager::ProcessManager() = default;

ProcessManager::~ProcessManager() {
    if (running_.load()) Stop(3000);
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
    std::wstring cmd = cfg.exe;
    for (auto& a : cfg.args) {
        cmd += L" \"" + a + L"\"";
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
        CREATE_NO_WINDOW,  // no console window — we show logs in D2D window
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
        DWORD bytes_read = 0;
        BOOL ok = ReadFile(h_pipe_read_, buf.data(),
                           static_cast<DWORD>(buf.size()), &bytes_read, nullptr);
        if (!ok || bytes_read == 0) break;

        pending.append(buf.data(), bytes_read);

        // Split on '\n', yield each line to UI. Keep trailing partial.
        size_t pos = 0;
        while (true) {
            size_t nl = pending.find('\n', pos);
            if (nl == std::string::npos) break;
            std::string line = pending.substr(pos, nl - pos);
            // Drop trailing '\r' if present.
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!line.empty() && on_line_) {
                // Post back to UI — here we just call directly (the Swift
                // version uses Combine). In D2D Phase 1 we'll PostMessage.
                on_line_(std::move(line));
            }
            pos = nl + 1;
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

    // Wait for pipe reader to finish draining.
    if (pipe_thread_.joinable()) pipe_thread_.join();

    running_.store(false);
    if (on_exit_) on_exit_(static_cast<int>(exit_code));
}

bool ProcessManager::Stop(int timeout_ms) {
    if (!h_process_ || !running_.load()) return true;

    // CTRL_BREAK_EVENT requires child to be in the same console group —
    // but we used CREATE_NO_WINDOW which detaches the console. That
    // means GenerateConsoleCtrlEvent won't work. Fall back to force-kill
    // after timeout.
    //
    // In Phase 1 we may re-enable CREATE_NEW_CONSOLE for prepare only.
    if (pipe_thread_.joinable()) pipe_thread_.join();

    // Poll WaitForSingleObject up to `timeout_ms`.
    DWORD waited = WaitForSingleObject(h_process_, timeout_ms);
    if (waited == WAIT_OBJECT_0) return true;

    // Timeout → force-kill.
    TerminateProcess(h_process_, 1);
    return false;
}

void ProcessManager::Kill() {
    if (h_process_) TerminateProcess(h_process_, 1);
    if (pipe_thread_.joinable()) pipe_thread_.join();
}

bool ProcessManager::exit_code(int* out) const {
    if (!h_process_) return false;
    DWORD code = 0;
    if (!GetExitCodeProcess(h_process_, &code)) return false;
    if (code == STILL_ACTIVE) return false;
    if (out) *out = static_cast<int>(code);
    return true;
}
