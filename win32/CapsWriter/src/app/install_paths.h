#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

struct ToolPaths {
    std::wstring root_dir;
    std::wstring python_exe;
};

struct InstallCheck {
    ToolPaths tools;
    std::vector<std::wstring> missing;
    bool backend_ready = false;
    bool ready() const { return missing.empty(); }
};

std::filesystem::path FindPathPython(std::wstring_view path);
InstallCheck CheckInstallation(const std::filesystem::path& root,
                               const std::filesystem::path& path_python);
