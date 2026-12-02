#pragma once

#include <filesystem>
#include <string>
#include <vector>

struct ToolPaths {
    std::wstring root_dir;
    std::wstring batch_exe;
    std::wstring config_exe;
    bool use_python_for_batch = false;
    bool use_python_for_config = false;
    bool batch_needs_install_root = false;
};

struct InstallCheck {
    ToolPaths tools;
    std::vector<std::wstring> missing;
    bool backend_ready = false;
    bool ready() const { return missing.empty(); }
};

InstallCheck CheckInstallation(const std::filesystem::path& root,
                               const std::filesystem::path& gui_dir,
                               const std::filesystem::path& python);
