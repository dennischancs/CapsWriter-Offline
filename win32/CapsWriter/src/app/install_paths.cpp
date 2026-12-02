#include "app/install_paths.h"

namespace fs = std::filesystem;

namespace {
bool FileExists(const fs::path& path) {
    std::error_code error;
    return fs::is_regular_file(path, error);
}
}

InstallCheck CheckInstallation(const fs::path& requested) {
    InstallCheck result;
    std::error_code error;
    const fs::path root = requested.empty() ? fs::path{} : fs::absolute(requested, error).lexically_normal();
    if (error || root.empty() || !fs::is_directory(root, error)) {
        result.missing.emplace_back(L"可访问的安装目录");
        return result;
    }

    result.tools.root_dir = root.native();
    for (const auto* file : {L"start_server.exe", L"config_client.py", L"config_server.py", L"core/server/app.py"}) {
        if (!FileExists(root / file)) result.missing.emplace_back(file);
    }
    return result;
}
