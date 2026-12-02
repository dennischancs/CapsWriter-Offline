#pragma once

// ConfigBridge launches python.exe (or config_form.exe) to dump/apply config.
//
// Command:  python -m core.tools.config_form dump   (produces JSON on stdout)
//           python -m core.tools.config_form apply  (JSON via stdin)
// Or:       config_form.exe dump / apply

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
    // config_exe is either a full path to config_form.exe, or "python.exe".
    // use_python tells whether to prepend "-m core.tools.config_form" to args.
    ConfigBridge(std::wstring root_dir, std::wstring config_exe = L"python.exe", bool use_python = true);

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
    std::wstring config_exe_;
    bool use_python_;
};
