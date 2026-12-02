#pragma once

#include <optional>
#include <string>

struct ConfigFields {
    std::wstring address;
    std::wstring port;
    std::wstring threshold;
    std::wstring model;
    std::wstring qwen_gguf_variant;
};

struct ConfigResult {
    std::optional<ConfigFields> fields;
    std::wstring error;
};

// The config tool reads assignments without importing or executing the user's config files.
class ConfigBridge {
public:
    ConfigBridge(std::wstring root_dir, std::wstring config_exe, bool use_python);
    ConfigResult DumpConfig() const;
    ConfigResult ApplyConfig(const ConfigFields& original, const ConfigFields& edited) const;

private:
    struct RunResult {
        std::string output;
        std::wstring error;
    };
    RunResult Run(const wchar_t* command, const std::string& input = {}) const;

    std::wstring root_dir_;
    std::wstring config_exe_;
    bool use_python_;
};
