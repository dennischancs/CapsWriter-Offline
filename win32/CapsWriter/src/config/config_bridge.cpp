#include "config/config_bridge.h"
#include <windows.h>
#include <sstream>
#include <string>

ConfigBridge::ConfigBridge(std::wstring root_dir, std::wstring config_exe, bool use_python)
    : root_dir_(std::move(root_dir))
    , config_exe_(std::move(config_exe))
    , use_python_(use_python) {}

ConfigBridge::RunResult ConfigBridge::Run(std::vector<std::wstring> args, const std::string& stdin_data) {
    RunResult result;

    // Pipe for stdout.
    SECURITY_ATTRIBUTES sa = {};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE read_out = nullptr, write_out = nullptr;
    if (!CreatePipe(&read_out, &write_out, &sa, 0)) return result;
    SetHandleInformation(read_out, HANDLE_FLAG_INHERIT, 0);

    HANDLE read_err = nullptr, write_err = nullptr;
    if (!CreatePipe(&read_err, &write_err, &sa, 0)) {
        CloseHandle(read_out); CloseHandle(write_out);
        return result;
    }
    SetHandleInformation(read_err, HANDLE_FLAG_INHERIT, 0);

    // stdin pipe — only if we have stdin_data.
    HANDLE read_in = nullptr, write_in = nullptr;
    if (!stdin_data.empty()) {
        if (!CreatePipe(&read_in, &write_in, &sa, 0)) {
            CloseHandle(read_out); CloseHandle(write_out);
            CloseHandle(read_err); CloseHandle(write_err);
            return result;
        }
        SetHandleInformation(write_in, HANDLE_FLAG_INHERIT, 0);
    }

    // Build command line.
    // python.exe: "python.exe -m core.tools.config_form <args>..."
    // config_form.exe: "config_form.exe <args>..."
    std::wstring cmd = config_exe_;
    if (use_python_) {
        cmd += L" -m core.tools.config_form";
    }
    for (auto& a : args) {
        cmd += L" \"" + a + L"\"";
    }

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput  = read_in  ? read_in  : GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = write_out;
    si.hStdError  = write_err;

    PROCESS_INFORMATION pi = {};
    bool created = CreateProcessW(
        nullptr, cmd.data(),
        nullptr, nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        root_dir_.empty() ? nullptr : root_dir_.c_str(),
        &si, &pi
    ) != FALSE;

    // Close our write ends — child must close its read ends to signal EOF.
    CloseHandle(write_out); CloseHandle(write_err);
    if (write_in) CloseHandle(write_in);

    if (!created) {
        CloseHandle(read_out); CloseHandle(read_err);
        if (read_in) CloseHandle(read_in);
        return result;
    }

    // Write stdin data (if any).
    if (!stdin_data.empty() && read_in) {
        DWORD written = 0;
        WriteFile(read_in, stdin_data.data(),
                  static_cast<DWORD>(stdin_data.size()), &written, nullptr);
        CloseHandle(read_in);  // send EOF
    }

    // Read stdout + stderr.
    auto drain = [](HANDLE h, std::string& out) {
        char buf[4096];
        DWORD read = 0;
        while (ReadFile(h, buf, sizeof(buf), &read, nullptr) && read > 0) {
            out.append(buf, read);
        }
    };
    drain(read_out, result.stdout_text);
    drain(read_err, result.stderr_text);

    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, reinterpret_cast<LPDWORD>(&result.code));

    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(read_out);
    CloseHandle(read_err);
    return result;
}

std::optional<std::string> ConfigBridge::DumpConfig() {
    std::vector<std::wstring> args = { L"dump" };
    auto r = Run(args);
    if (r.code != 0) return std::nullopt;
    return r.stdout_text;
}

bool ConfigBridge::ApplyConfig(const std::string& json_updates) {
    auto r = Run({ L"apply" }, json_updates);
    return r.code == 0;
}

bool ConfigBridge::DumpClientServer(std::string& out_client_json, std::string& out_server_json) {
    auto dump = DumpConfig();
    if (!dump) return false;
    // Split into two JSON blobs — Swift ConfigStore.swift gets one JSON with
    // top-level {"client": {...}, "server": {...}}. We return the raw string;
    // caller parses.
    out_client_json = *dump;
    out_server_json.clear();
    return true;
}
