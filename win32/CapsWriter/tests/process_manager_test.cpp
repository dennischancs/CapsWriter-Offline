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

    bool WaitForExit(int expected_code, const std::vector<std::string>& expected_lines) {
        std::unique_lock lock(mutex);
        return ready.wait_for(lock, 5s, [this] { return exit.has_value(); }) &&
               exit == expected_code && lines == expected_lines;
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
    Observation first, stopped, restarted, legacy_log;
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
}
