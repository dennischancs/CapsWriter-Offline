#include "app/install_paths.h"

namespace fs = std::filesystem;

namespace {
bool FileExists(const fs::path& path) {
    std::error_code error;
    return fs::is_regular_file(path, error);
}
}

fs::path FindPathPython(std::wstring_view path) {
    while (!path.empty()) {
        const auto end = path.find(L';');
        auto entry = path.substr(0, end);
        path = end == std::wstring_view::npos ? std::wstring_view{} : path.substr(end + 1);
        if (entry.size() >= 2 && entry.front() == L'"' && entry.back() == L'"') {
            entry.remove_prefix(1);
            entry.remove_suffix(1);
        }
        if (entry.empty()) continue;
        std::error_code error;
        auto candidate = fs::absolute(fs::path(entry) / L"python.exe", error).lexically_normal();
        // Windows exposes an App Installer alias here even when Python is not installed.
        const auto directory = candidate.parent_path().filename().native();
        if (!error && _wcsicmp(directory.c_str(), L"WindowsApps") != 0 && FileExists(candidate)) {
            return candidate;
        }
    }
    return {};
}

InstallCheck CheckInstallation(const fs::path& requested, const fs::path& path_python) {
    InstallCheck result;
    std::error_code error;
    const fs::path root = requested.empty() ? fs::path{} : fs::absolute(requested, error).lexically_normal();
    if (error || root.empty() || !fs::is_directory(root, error)) {
        result.missing.emplace_back(L"可访问的安装目录");
        return result;
    }

    result.tools.root_dir = root.native();
    const auto local_python = root / L".venv" / L"Scripts" / L"python.exe";
    const auto& python = FileExists(local_python) ? local_python : path_python;
    result.tools.python_exe = python.native();
    for (const auto* file : {L"config_client.py", L"config_server.py", L"core/server/app.py"}) {
        if (!FileExists(root / file)) result.missing.emplace_back(file);
    }
    if (!FileExists(root / L"start_server.exe") &&
        (python.empty() || !FileExists(root / L"start_server.py"))) {
        result.missing.emplace_back(L"start_server.exe（或 start_server.py 和 Python）");
    }
    result.backend_ready = result.missing.empty();
    for (const auto* script : {L"batch_transcribe.py", L"core/tools/config_form.py"}) {
        if (!FileExists(root / script)) result.missing.emplace_back(script);
    }
    if (python.empty()) result.missing.emplace_back(L"Python（安装目录的 .venv 或 PATH 中的 python.exe）");
    return result;
}
