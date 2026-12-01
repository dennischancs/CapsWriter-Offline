#pragma once

// ProcessManager wraps CreateProcessW with anonymous-pipe stdout capture.
// Model: Swift BatchModel.launchPrepare / launchBatch / signalRunning.

#include <windows.h>
#include <string>
#include <functional>
#include <memory>
#include <thread>
#include <atomic>

struct ProcessConfig {
    std::wstring exe;          // Path to .exe (or "python.exe" if you use PyInstaller-less).
    std::wstring working_dir;  // If empty → current process working dir.
    std::vector<std::wstring> args;  // argv for the child (exe fills argv[0]; these are 1..n).
};

// Output line callback — runs on the UI thread; PM schedules it.
using OutputCb = std::function<void(std::string line)>;
using ExitCb   = std::function<void(int exit_code)>;

class ProcessManager {
public:
    ProcessManager();
    ~ProcessManager();

    // Non-copyable.
    ProcessManager(const ProcessManager&) = delete;
    ProcessManager& operator=(const ProcessManager&) = delete;

    // Start a child process. Returns true on CreateProcessW success.
    // NOTE: `exe` must be a real executable. To run a Python script, pass
    //  exe = L"python.exe" and prepend L"-u", L"<script>.py" to args.
    bool Start(const ProcessConfig& cfg, OutputCb on_line, ExitCb on_exit);

    bool running() const noexcept { return running_.load(); }
    bool exit_code(int* out) const;

    // Graceful stop: GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT) then wait up to `timeout_ms`.
    bool Stop(int timeout_ms = 5000);

    // Hard kill.
    void Kill();

    int pid() const { return pid_; }

private:
    void PipeReaderThread();
    void WaitThread();
    void CloseAll();

    std::atomic<bool> running_{false};
    HANDLE h_process_ = nullptr;
    HANDLE h_pipe_read_  = nullptr;
    HANDLE h_pipe_write_ = nullptr;
    int    pid_ = 0;

    std::thread pipe_thread_;
    std::thread wait_thread_;

    OutputCb on_line_;
    ExitCb   on_exit_;
};
