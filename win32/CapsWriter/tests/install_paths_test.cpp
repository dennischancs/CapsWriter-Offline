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
        put(gui / L"batch_transcribe.exe");
        put(gui / L"config_form.exe");
        const auto gui_only = CheckInstallation(gui, gui, {});
        Require(!gui_only.ready() && !gui_only.backend_ready, "GUI without a backend was accepted");
        const auto incomplete_update = base / L"缺配置助手";
        backend(incomplete_update, L"start_server.exe", put);
        put(incomplete_update / L"batch_transcribe.exe");
        const auto missing_helper = CheckInstallation(incomplete_update, incomplete_update, {});
        Require(missing_helper.backend_ready && !missing_helper.ready() && missing_helper.missing.size() == 1 &&
                missing_helper.missing.front().starts_with(L"config_form.exe"),
                "the missing configuration helper should be distinguished from a missing backend");
        backend(separate, L"start_server.exe", put);
        put(separate / L"batch_transcribe.exe");
        put(separate / L"config_form.exe");
        const auto split = CheckInstallation(separate, gui, {});
        Require(split.ready() && split.tools.root_dir == separate &&
                split.tools.batch_exe == gui / L"batch_transcribe.exe" &&
                split.tools.config_exe == gui / L"config_form.exe" &&
                split.tools.batch_needs_install_root, "separate install did not prefer GUI helpers over old copies");

        backend(gui, L"start_server.exe", put);
        const auto local = CheckInstallation(gui, gui, {});
        Require(local.ready() && !local.tools.batch_needs_install_root,
                "complete same-directory installation should use its own root");
        const auto source = base / L"源码 安装";
        backend(source, L"start_server.py", put);
        put(source / L"batch_transcribe.py");
        put(source / L"core/tools/config_form.py");
        Require(!CheckInstallation(source, source, {}).ready(), "script-only installation without Python was accepted");
        const auto tools = CheckInstallation(source, source, base / L"python.exe");
        Require(tools.ready() && tools.tools.use_python_for_batch && tools.tools.use_python_for_config,
                "script installation with Python should be supported");
        fs::remove(separate / L"config_client.py");
        Require(!CheckInstallation(separate, gui, {}).ready(), "partial or stale installation was accepted");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
