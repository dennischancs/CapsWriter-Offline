#pragma once

// ConfigBridge launches python.exe to dump/apply config via config_form.py.
//
// Command:  python -m core.tools.config_form dump   (produces JSON on stdout)
//           python -m core.tools.config_form apply  (JSON via stdin)

#include <string>
#include <optional>
#include <vector>

struct ConfigDump {
    std::string client_json;
    std::string server_json;
    std::string error;
    bool ok = false;
};

class ConfigBridge {
public:
    // root_dir is the project root containing config_client.py / config_server.py.
    ConfigBridge(std::wstring root_dir, std::wstring python_exe = L"python.exe");

    // Synchronous — returns JSON string on success.
    std::optional<std::string> DumpConfig();
    bool ApplyConfig(const std::string& json_updates);

    // Quick versions with minimal parsing.
    bool DumpClientServer(std::string& out_client_json, std::string& out_server_json);

private:
    // Run a short command, capture its stdout/stderr, exit code.
    struct RunResult {
        int code = -1;
        std::string stdout_text;
        std::string stderr_text;
    };
    RunResult Run(std::vector<std::wstring> args, const std::string& stdin_data = "");

    std::wstring root_dir_;
    std::wstring python_exe_;
};
