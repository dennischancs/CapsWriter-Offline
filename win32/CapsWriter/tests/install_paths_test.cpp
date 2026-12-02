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
        const auto gui = base / L"图形界面";
        const auto separate = base / L"已有 安装";
        put(gui / L"CapsWriter.exe");
        Require(!CheckInstallation(gui).ready(), "GUI without a backend was accepted");
        for (const auto* name : {L"start_server.exe", L"start_client.exe", L"config_client.py",
                                 L"config_server.py", L"core/server/app.py"}) {
            put(separate / name);
        }
        const auto installed = CheckInstallation(separate);
        Require(installed.ready() && installed.tools.root_dir == separate,
                "the untouched official installation should be accepted");
        fs::remove(separate / L"start_server.exe");
        put(separate / L"start_server.py");
        const auto source = CheckInstallation(separate);
        Require(!source.ready() && source.missing.size() == 1 && source.missing.front() == L"start_server.exe",
                "missing official server was accepted");
        put(separate / L"start_server.exe");
        fs::remove(separate / L"config_client.py");
        Require(!CheckInstallation(separate).ready(), "partial or stale installation was accepted");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
