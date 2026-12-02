#include "process/process_manager.h"
#include "process/windows_arguments.h"
#include <array>
#include <string>
#include <string_view>
#include <algorithm>
#include <chrono>

namespace {

std::wstring helper_environment() {
    constexpr std::wstring_view marker = L"CAPSWRITER_GUI_TASK_JOB=";
    wchar_t* source = GetEnvironmentStringsW();
    if (!source) return {};
    std::unique_ptr<wchar_t, decltype(&FreeEnvironmentStringsW)> env(source, FreeEnvironmentStringsW);
    std::wstring block;
    bool inserted = false;
    for (auto entry = source; *entry;) {
        const std::wstring_view current(entry);
        entry += current.size() + 1;
        const int length = static_cast<int>(std::min(current.size(), marker.size()));
        const auto order = CompareStringOrdinal(current.data(), length, marker.data(),
                                                static_cast<int>(marker.size()), TRUE);
        if (!inserted && order != CSTR_LESS_THAN) {
            block.append(marker);
            block.append(L"1", 2);
            inserted = true;
        }
        if (order != CSTR_EQUAL) block.append(current.data(), current.size() + 1);
    }
    if (!inserted) {
        block.append(marker);
        block.append(L"1", 2);
    }
    return block;  // c_str() supplies the second terminating NUL.
}

} // namespace

bool ProcessJob::Open() {
    if (handle_) return true;
    handle_ = CreateJobObjectW(nullptr, nullptr);
    if (!handle_) return false;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (SetInformationJobObject(handle_, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) {
        return true;
    }
    Close();
    return false;
}

void ProcessJob::Close() {
    if (!handle_) return;
    CloseHandle(handle_);
    handle_ = nullptr;
}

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
    if (h_job_)        { CloseHandle(h_job_);        h_job_ = nullptr; }
    pid_ = 0;
}

bool ProcessManager::Start(const ProcessConfig& cfg, OutputCb on_line, ExitCb on_exit) {
    if (running_.load()) return false;
    if (wait_thread_.joinable()) wait_thread_.join();
    CloseAll();
    process_ended_.store(false);

    on_line_ = std::move(on_line);
    on_exit_ = std::move(on_exit);

    auto environment = helper_environment();
    if (environment.empty()) return false;
    h_job_ = CreateJobObjectW(nullptr, nullptr);
    if (!h_job_) return false;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    // A server can leave the task job to survive cancellation. With a GUI
    // lifetime job it stays under that outer job until the GUI exits.
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_BREAKAWAY_OK;
    if (!SetInformationJobObject(h_job_, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) {
        CloseAll();
        return false;
    }

    // ---- Create anonymous pipe (inheritable handles so child can write).
    SECURITY_ATTRIBUTES sa = {};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    sa.lpSecurityDescriptor = nullptr;

    HANDLE read_side = nullptr, write_side = nullptr;
    if (!CreatePipe(&read_side, &write_side, &sa, 0)) {
        CloseAll();
        return false;
    }
    // Tell system not to inherit the read side back into our main thread handle table —
    // we'll read from the one we keep.
    SetHandleInformation(read_side, HANDLE_FLAG_INHERIT, 0);

    // ---- Build command line: "<exe> arg1 arg2 ..."
    std::wstring cmd;
    AppendQuotedArgument(cmd, cfg.exe);
    for (const auto& arg : cfg.args) {
        cmd.push_back(L' ');
        AppendQuotedArgument(cmd, arg);
    }

    SIZE_T attribute_size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attribute_size);
    std::vector<unsigned char> attributes(attribute_size);
    STARTUPINFOEXW si{};
    si.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.StartupInfo.hStdOutput = write_side;
    si.StartupInfo.hStdError = write_side;

    PROCESS_INFORMATION pi{};
    bool created = false;
    std::array jobs{cfg.parent_job, h_job_};
    const size_t first_job = cfg.parent_job ? 0 : 1;
    if (attribute_size && InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &attribute_size)) {
        // Assign the outer job first, so the child joins both jobs before it runs.
        if (UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST,
                                      jobs.data() + first_job,
                                      (jobs.size() - first_job) * sizeof(HANDLE), nullptr, nullptr)) {
            created = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE,
                CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT,
                environment.data(), cfg.working_dir.empty() ? nullptr : cfg.working_dir.c_str(),
                &si.StartupInfo, &pi) != FALSE;
        }
        DeleteProcThreadAttributeList(si.lpAttributeList);
    }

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
    // A helper that exits normally can leave task children behind.
    TerminateJobObject(h_job_, 1);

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
    if (h_job_) TerminateJobObject(h_job_, 1);
}

bool ProcessManager::exit_code(int* out) const {
    if (!h_process_) return false;
    DWORD code = 0;
    if (!GetExitCodeProcess(h_process_, &code)) return false;
    if (code == STILL_ACTIVE) return false;
    if (out) *out = static_cast<int>(code);
    return true;
}
