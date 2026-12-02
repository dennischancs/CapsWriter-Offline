#include "app/install_paths.h"

namespace fs = std::filesystem;

namespace {
bool FileExists(const fs::path& path) {
    std::error_code error;
    return fs::is_regular_file(path, error);
}
}

InstallCheck CheckInstallation(const fs::path& requested, const fs::path& gui_dir,
                               const fs::path& python) {
    InstallCheck result;
    std::error_code error;
    const fs::path root = requested.empty() ? fs::path{} : fs::absolute(requested, error).lexically_normal();
    if (error || root.empty() || !fs::is_directory(root, error)) {
        result.missing.emplace_back(L"可访问的安装目录");
        return result;
    }

    result.tools.root_dir = root.native();
    for (const auto* file : {L"config_client.py", L"config_server.py", L"core/server/app.py"}) {
        if (!FileExists(root / file)) result.missing.emplace_back(file);
    }
    if (!FileExists(root / L"start_server.exe") &&
        (python.empty() || !FileExists(root / L"start_server.py"))) {
        result.missing.emplace_back(L"start_server.exe（或 start_server.py 和 Python）");
    }
    result.backend_ready = result.missing.empty();

    const auto find_helper = [&](const wchar_t* file, const wchar_t* script,
                                 const wchar_t* label, std::wstring& executable, bool& source) {
        const auto gui_helper = gui_dir / file;
        // Keep the GUI and its packaged helpers together when using an older backend.
        if (!gui_dir.empty() && gui_helper != root / file && FileExists(gui_helper)) {
            executable = gui_helper.native();
            return true;
        }
        if (FileExists(root / file)) {
            executable = (root / file).native();
        } else if (!python.empty() && FileExists(root / script)) {
            executable = python.native();
            source = true;
        } else {
            result.missing.emplace_back(label);
        }
        return false;
    };
    result.tools.batch_needs_install_root = find_helper(L"batch_transcribe.exe", L"batch_transcribe.py",
                L"batch_transcribe.exe（或 batch_transcribe.py 和 Python）",
                result.tools.batch_exe, result.tools.use_python_for_batch);
    find_helper(L"config_form.exe", L"core/tools/config_form.py",
                L"config_form.exe（或 core/tools/config_form.py 和 Python）",
                result.tools.config_exe, result.tools.use_python_for_config);
    return result;
}
