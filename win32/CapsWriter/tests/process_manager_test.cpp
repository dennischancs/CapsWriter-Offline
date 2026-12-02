#include "process/process_manager.h"

#include <chrono>
#include <condition_variable>
#include <iostream>
#include <mutex>
#include <optional>
#include <string_view>

namespace {
using namespace std::chrono_literals;

const std::vector<std::wstring> kEchoArgs = {
    L"--echo", L"音频 文件.wav", L"\\资料\\待转写\\", L"D:\\", L"a\\\"b", L"", L"-音频"
};

struct Observation {
    OutputCb OnLine() {
        return [this](std::string line) {
            {
                std::lock_guard guard(mutex);
                lines.push_back(std::move(line));
            }
            ready.notify_all();
        };
    }

    ExitCb OnExit() {
        return [this](int code) {
            {
                std::lock_guard guard(mutex);
                exit = code;
            }
            ready.notify_all();
        };
    }

    bool WaitForFirstLine(std::string_view expected) {
        std::unique_lock lock(mutex);
        return ready.wait_for(lock, 5s, [this] { return !lines.empty() || exit.has_value(); }) &&
               !lines.empty() && lines.front() == expected;
    }

    std::string FirstLine() {
        std::unique_lock lock(mutex);
        ready.wait_for(lock, 5s, [this] { return !lines.empty() || exit.has_value(); });
        return lines.empty() ? std::string{} : lines.front();
    }

    bool WaitForExit(int expected_code, const std::vector<std::string>& expected_lines) {
        std::unique_lock lock(mutex);
        return ready.wait_for(lock, 5s, [this] { return exit.has_value(); }) &&
               exit == expected_code && lines == expected_lines;
    }

    bool WaitForExit() {
        std::unique_lock lock(mutex);
        return ready.wait_for(lock, 5s, [this] { return exit.has_value(); });
    }

private:
    std::mutex mutex;
    std::condition_variable ready;
    std::vector<std::string> lines;
    std::optional<int> exit;
};

int Fail(const char* step) {
    std::cerr << step << '\n';
    return 1;
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc > 1 && std::wstring_view(argv[1]) == L"--echo") {
        if (static_cast<size_t>(argc - 1) != kEchoArgs.size()) return 2;
        for (size_t index = 0; index < kEchoArgs.size(); ++index) {
            if (argv[index + 1] != kEchoArgs[index]) return 3;
        }
        std::cout << "verified argv\nfinal line without newline";
        return 0;
    }
    if (argc > 1 && std::wstring_view(argv[1]) == L"--hold") {
        std::cout << "child ready" << std::endl;
        ::Sleep(15000);
        return 29;
    }
    if (argc > 1 && std::wstring_view(argv[1]) == L"--hold-with-child") {
        if ((argc != 3 && argc != 4) || GetEnvironmentVariableW(L"CAPSWRITER_GUI_TASK_JOB", nullptr, 0) != 2) return 5;
        // Model the Python launcher's separate endpoint job for a ready server.
        const bool start_server = argc == 4;
        const bool ready = start_server && std::wstring_view(argv[3]) == L"--server-ready";
        std::wstring command = L"\"" + std::wstring(argv[2]) + L"\" --hold";
        STARTUPINFOEXW startup{};
        startup.StartupInfo.cb = start_server ? sizeof(startup) : sizeof(STARTUPINFOW);
        HANDLE endpoint_job = nullptr;
        std::vector<unsigned char> attributes;
        if (start_server) {
            endpoint_job = CreateJobObjectW(nullptr, nullptr);
            if (!endpoint_job) return 7;
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
            limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            if (!SetInformationJobObject(endpoint_job, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) return 8;
            SIZE_T bytes = 0;
            InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
            attributes.resize(bytes);
            startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
            if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &bytes) ||
                !UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST,
                                           &endpoint_job, sizeof(endpoint_job), nullptr, nullptr)) return 9;
        }
        PROCESS_INFORMATION child{};
        DWORD flags = CREATE_NO_WINDOW;
        if (start_server) flags |= EXTENDED_STARTUPINFO_PRESENT | CREATE_BREAKAWAY_FROM_JOB;
        if (!CreateProcessW(argv[2], command.data(), nullptr, nullptr, FALSE, flags,
                            nullptr, nullptr, &startup.StartupInfo, &child)) return 6;
        if (start_server) {
            if (ready) {
                HANDLE server_reference = nullptr;
                if (!DuplicateHandle(GetCurrentProcess(), endpoint_job, child.hProcess, &server_reference,
                                     JOB_OBJECT_QUERY, FALSE, 0)) return 10;
                CloseHandle(endpoint_job);
            }
            DeleteProcThreadAttributeList(startup.lpAttributeList);
        }
        CloseHandle(child.hThread);
        CloseHandle(child.hProcess);
        std::cout << child.dwProcessId << std::endl;
        ::Sleep(15000);
        return 30;
    }
    if (argc > 1 && std::wstring_view(argv[1]) == L"--legacy-progress") {
        constexpr std::string_view updates =
            "    发送进度：0.00s / 12.00s\r    发送进度：12.00s / 12.00s\r\n"
            "    转录进度: 12.00s\rfinal line without newline";
        DWORD written = 0;
        return ::WriteFile(::GetStdHandle(STD_OUTPUT_HANDLE), updates.data(),
                           static_cast<DWORD>(updates.size()), &written, nullptr) &&
               written == updates.size() ? 0 : 4;
    }

    std::wstring executable(32768, L'\0');
    const auto size = ::GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
    if (size == 0 || size == executable.size()) return Fail("Cannot locate the test executable");
    executable.resize(size);

    const ProcessConfig echo{executable, L"", kEchoArgs};
    const ProcessConfig hold{executable, L"", {L"--hold"}};
    const ProcessConfig legacy{executable, L"", {L"--legacy-progress"}};
    const std::vector<std::string> echo_lines{"verified argv", "final line without newline"};
    Observation first, stopped, restarted, legacy_log, tree, independent, ready_server, pending_server, gui_owner;
    ProcessManager process;

    if (!process.Start(echo, first.OnLine(), first.OnExit()) ||
        !first.WaitForExit(0, echo_lines) || process.running()) {
        return Fail("The child did not receive intact arguments or return all output");
    }
    if (!process.Start(hold, stopped.OnLine(), stopped.OnExit()) ||
        !stopped.WaitForFirstLine("child ready") || !process.running()) {
        return Fail("The next child did not start after the first child exited");
    }
    if (!process.Stop(3000) || !stopped.WaitForExit(1, {"child ready"}) || process.running()) {
        return Fail("The running child did not stop or report its exit");
    }
    if (!process.Start(echo, restarted.OnLine(), restarted.OnExit()) ||
        !restarted.WaitForExit(0, echo_lines) || process.running()) {
        return Fail("The child did not relaunch after cancellation");
    }
    if (!process.Start(legacy, legacy_log.OnLine(), legacy_log.OnExit()) ||
        !legacy_log.WaitForExit(0, {"    发送进度：0.00s / 12.00s", "    发送进度：12.00s / 12.00s",
                                  "    转录进度: 12.00s", "final line without newline"})) {
        return Fail("Carriage-return progress did not arrive as individual UTF-8 records");
    }
    if (!process.Start({executable, L"", {L"--hold-with-child", executable}}, tree.OnLine(), tree.OnExit())) {
        return Fail("The process tree did not start");
    }
    const std::string child_line = tree.FirstLine();
    if (child_line.empty()) return Fail("The task did not report its child PID");
    const DWORD child_pid = std::stoul(child_line);
    HANDLE child = OpenProcess(SYNCHRONIZE, FALSE, child_pid);
    if (!child) return Fail("The reported child was not alive");
    const bool stopped_tree = process.Stop(3000) && WaitForSingleObject(child, 3000) == WAIT_OBJECT_0;
    CloseHandle(child);
    if (!stopped_tree || !tree.WaitForExit(1, {child_line})) {
        return Fail("Stopping a task must terminate its child and report the task exit");
    }

    ProcessJob gui;
    ProcessManager existing_service;
    if (!existing_service.Start(hold, independent.OnLine(), independent.OnExit()) ||
        !independent.WaitForFirstLine("child ready")) {
        return Fail("The independent service did not start");
    }
    if (!gui.Open() ||
        !process.Start({executable, L"", {L"--hold-with-child", executable, L"--server-ready"}, gui.get()},
                       ready_server.OnLine(), ready_server.OnExit())) {
        return Fail("The task could not start in the GUI lifetime job");
    }
    const auto server_pid = ready_server.FirstLine();
    if (server_pid.empty()) return Fail("The server could not leave the task job");
    HANDLE server = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, std::stoul(server_pid));
    if (!server) return Fail("The server process was not alive");
    BOOL member = FALSE;
    const bool assigned = IsProcessInJob(server, gui.get(), &member) && member;
    const bool stopped_task = process.Stop(3000) && ready_server.WaitForExit(1, {server_pid});
    const bool survived_stop = WaitForSingleObject(server, 0) == WAIT_TIMEOUT;

    if (!process.Start({executable, L"", {L"--hold-with-child", executable, L"--server-loading"}, gui.get()},
                       pending_server.OnLine(), pending_server.OnExit())) {
        CloseHandle(server);
        return Fail("An additional task could not start in the same GUI lifetime job");
    }
    const auto pending_pid = pending_server.FirstLine();
    HANDLE loading = pending_pid.empty() ? nullptr : OpenProcess(SYNCHRONIZE, FALSE, std::stoul(pending_pid));

    // Transfer the handle to a stand-in GUI in a separate job. Terminating that
    // process must close its last lifetime handle without any C++ destructors.
    ProcessManager gui_process;
    if (!gui_process.Start(hold, gui_owner.OnLine(), gui_owner.OnExit()) ||
        !gui_owner.WaitForFirstLine("child ready")) {
        CloseHandle(server);
        if (loading) CloseHandle(loading);
        return Fail("The GUI owner did not start");
    }
    HANDLE owner = OpenProcess(PROCESS_DUP_HANDLE, FALSE, gui_process.pid());
    HANDLE owner_reference = nullptr;
    const bool transferred = owner && DuplicateHandle(GetCurrentProcess(), gui.get(), owner,
        &owner_reference, 0, FALSE, DUPLICATE_SAME_ACCESS);
    if (owner) CloseHandle(owner);
    gui.Close();
    const bool running_before_crash = WaitForSingleObject(server, 0) == WAIT_TIMEOUT &&
        loading && WaitForSingleObject(loading, 0) == WAIT_TIMEOUT;
    const bool forced_exit = gui_process.Stop(3000) && gui_owner.WaitForExit(1, {"child ready"});
    const bool stopped_server = WaitForSingleObject(server, 3000) == WAIT_OBJECT_0;
    CloseHandle(server);
    const bool stopped_pending = loading && WaitForSingleObject(loading, 3000) == WAIT_OBJECT_0;
    if (loading) CloseHandle(loading);
    if (!assigned || !stopped_task || !survived_stop) {
        return Fail("A ready server must stay in the GUI lifetime job and survive task cancellation");
    }
    if (!transferred || !running_before_crash || !forced_exit) {
        return Fail("The stand-in GUI must own the lifetime job until forcibly terminated");
    }
    if (!stopped_server) return Fail("The ready server survived forced GUI termination");
    if (!loading) return Fail("The server startup fixture did not report a live process");
    if (!stopped_pending) return Fail("The still-loading server survived forced GUI termination");
    if (!pending_server.WaitForExit()) return Fail("The active task survived forced GUI termination");
    if (!existing_service.running()) return Fail("The independent service must survive GUI shutdown");
}
