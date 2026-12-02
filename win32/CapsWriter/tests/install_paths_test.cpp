#include <windows.h>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include "app/install_paths.h"

namespace fs = std::filesystem;

static void Require(bool condition, const char* reason) {
    if (!condition) throw std::runtime_error(reason);
}

int main() {
    try {
        const auto base = fs::temp_directory_path() /
            (L"CapsWriter 路径 " + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
        struct Scratch {
            fs::path path;
            ~Scratch() { std::error_code error; fs::remove_all(path, error); }
        } scratch{base};

        auto put = [](const fs::path& path) {
            fs::create_directories(path.parent_path());
            Require(static_cast<bool>(std::ofstream(path)), "could not create fixture");
        };
        auto backend = [](const fs::path& root, const wchar_t* server, const auto& write) {
            for (const auto* name : {L"config_client.py", L"config_server.py", L"core/server/app.py", server}) {
                write(root / name);
            }
        };
        const auto gui = base / L"图形界面";
        const auto separate = base / L"已有 安装";
        const auto python_dir = base / L"Python 安装";
        const auto python = python_dir / L"python.exe";
        const auto alias_dir = base / L"WindowsApps";
        put(python);
        put(alias_dir / L"python.exe");
        auto path = alias_dir.native() + L";;\"" + python_dir.native() + L"\"";
        Require(FindPathPython(path) == python, "PATH discovery should skip the Store alias");
        Require(FindPathPython(alias_dir.native()).empty(), "the Store alias is not a runtime");

        put(gui / L"CapsWriter.exe");
        const auto gui_only = CheckInstallation(gui, {});
        Require(!gui_only.ready() && !gui_only.backend_ready, "GUI without a backend was accepted");
        backend(separate, L"start_server.exe", put);
        put(separate / L"batch_transcribe.py");
        put(separate / L"batch_transcribe.exe");
        put(separate / L"config_form.exe");
        const auto missing_script = CheckInstallation(separate, python);
        Require(missing_script.backend_ready && !missing_script.ready() && missing_script.missing.size() == 1 &&
                missing_script.missing.front() == L"core/tools/config_form.py",
                "the obsolete executable should not substitute for the configuration script");
        put(separate / L"core/tools/config_form.py");
        const auto no_python = CheckInstallation(separate, {});
        Require(no_python.backend_ready && !no_python.ready() && no_python.tools.python_exe.empty(),
                "an existing backend and scripts should still require Python");
        const auto installed = CheckInstallation(separate, python);
        Require(installed.ready() && installed.tools.root_dir == separate && installed.tools.python_exe == python,
                "a selected installation should run its scripts with PATH Python");
        const auto local_python = separate / L".venv/Scripts/python.exe";
        put(local_python);
        const auto with_venv = CheckInstallation(separate, python);
        Require(with_venv.ready() && with_venv.tools.python_exe == local_python,
                "the installation's virtual environment should take priority over PATH");

        const auto source = base / L"源码 安装";
        backend(source, L"start_server.py", put);
        put(source / L"batch_transcribe.py");
        put(source / L"core/tools/config_form.py");
        Require(!CheckInstallation(source, {}).ready(), "script-only installation without Python was accepted");
        Require(CheckInstallation(source, python).ready(), "script installation with Python should be supported");
        fs::remove(separate / L"config_client.py");
        Require(!CheckInstallation(separate, python).ready(), "partial or stale installation was accepted");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
