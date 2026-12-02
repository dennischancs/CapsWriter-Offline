#pragma once

#include <filesystem>
#include <string>
#include <vector>

struct ToolPaths {
    std::wstring root_dir;
    std::wstring runtime_exe;
};

struct InstallCheck {
    ToolPaths tools;
    std::vector<std::wstring> missing;
    bool ready() const { return missing.empty(); }
};

InstallCheck CheckInstallation(const std::filesystem::path& root);
