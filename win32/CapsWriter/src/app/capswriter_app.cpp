#include "app/capswriter_app.h"
#include "shellcore/shellcore.h"
#include "process/process_manager.h"
#include "tray/tray_controller.h"
#include "tray/tray_menu.h"

#include <shellapi.h>
#include <shlobj.h>
#include <filesystem>
#include <thread>
#include <chrono>
#include <sstream>
#include <fstream>
#include <algorithm>
#include <regex>

namespace fs = std::filesystem;

static constexpr uint16_t kDefaultPort = 6016;

CapsWriterApp::CapsWriterApp() = default;
CapsWriterApp::~CapsWriterApp() = default;

// ---------------------------------------------------------------------------
// Tray
// ---------------------------------------------------------------------------

void CapsWriterApp::AttachTray(HWND owner_hwnd) {
    tray_ = std::make_unique<TrayController>();
    tray_->Create(owner_hwnd);
}

void CapsWriterApp::DetachTray() {
    tray_.reset();
}

// ---------------------------------------------------------------------------
// Tool path resolution
// ---------------------------------------------------------------------------

std::wstring CapsWriterApp::ParseCommandLineRoot() {
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::wstring result;
    for (int i = 1; i < argc; ++i) {
        if (_wcsicmp(argv[i], L"--root") == 0 && i + 1 < argc) {
            result = argv[i + 1];
            break;
        }
    }
    LocalFree(argv);
    return result;
}

std::wstring CapsWriterApp::ProjectRoot() const {
    wchar_t exe_path[MAX_PATH] = {};
    DWORD len = GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
    if (len == 0) return L".";
    fs::path p(exe_path);
    auto parent = p.parent_path();
    fs::path cur = parent;
    for (int i = 0; i < 5; ++i) {
        if (fs::exists(cur / L"config_server.py") ||
            fs::exists(cur / L"models")) {
            return cur.wstring();
        }
        auto prev = cur;
        cur = cur.parent_path();
        if (cur == prev) break;
    }
    return parent.wstring();
}

void CapsWriterApp::ResolveToolPaths() {
    ToolPaths tp;

    std::wstring explicit_root = ParseCommandLineRoot();
    if (!explicit_root.empty()) {
        fs::path p(explicit_root);
        tp.root_dir = p.wstring();
    } else {
        tp.root_dir = ProjectRoot();
    }

    fs::path root(tp.root_dir);

    auto try_exe = [&](const wchar_t* filename, std::wstring& out_exe) -> bool {
        fs::path candidate = root / filename;
        if (fs::exists(candidate)) {
            out_exe = candidate.wstring();
            return true;
        }
        fs::path parent_candidate = root.parent_path() / filename;
        if (fs::exists(parent_candidate)) {
            out_exe = parent_candidate.wstring();
            return true;
        }
        return false;
    };

    if (!try_exe(L"start_server.exe", tp.server_exe)) {
        tp.server_exe = L"python.exe";
        tp.use_python_for_server = true;
    }

    if (!try_exe(L"batch_transcribe.exe", tp.batch_exe)) {
        tp.batch_exe = L"python.exe";
        tp.use_python_for_batch = true;
    }

    if (!try_exe(L"config_form.exe", tp.config_exe)) {
        tp.config_exe = L"python.exe";
        tp.use_python_for_config = true;
    }

    paths_ = tp;
}

// ---------------------------------------------------------------------------
// Model refresh
// ---------------------------------------------------------------------------

void CapsWriterApp::RefreshModels() {
    auto models = installed_model_choices(paths_.root_dir);
    current_models.clear();
    for (auto& m : models) {
        current_models.push_back({m.id, m.label});
    }

    // 解析默认模型：config 当前选择 → qwen auto 按内存/已装目录解析 → 优先级第一项。
    MEMORYSTATUSEX ms = {};
    ms.dwLength = sizeof(ms);
    GlobalMemoryStatusEx(&ms);
    default_model_id = resolve_default_model(paths_.root_dir, models, ms.ullTotalPhys);
}

// ---------------------------------------------------------------------------
// Helper to PostMessage to MainFrame (if available)
// ---------------------------------------------------------------------------
#define POST_MSG(msg, wp, lp) \
    if (msg_target_) { PostMessageW(msg_target_, msg, wp, lp); }

// ---------------------------------------------------------------------------
// Start server subprocess
// ---------------------------------------------------------------------------

ProcessManager* CapsWriterApp::StartServerProcess() {
    server_proc_ = std::make_unique<ProcessManager>();
    ProcessConfig spcfg;
    spcfg.exe = paths_.server_exe;
    spcfg.working_dir = paths_.root_dir;
    if (paths_.use_python_for_server) {
        spcfg.args = { L"-u", L"start_server.py" };
    }
    // exe variant — PyInstaller may accept no args, reads config_server.py.

    if (!server_proc_->Start(spcfg,
        // on_line — PostMessage to UI thread
        [this](std::string line) {
            auto* s = new std::string(std::move(line));
            POST_MSG(WM_APP_LOG, reinterpret_cast<WPARAM>(s), 0);
        },
        // on_exit — signal lamp
        [this](int code) {
            POST_MSG(WM_APP_EXIT, 0, static_cast<LPARAM>(code));
        })) {
        server_proc_.reset();
        return nullptr;
    }
    return server_proc_.get();
}

// ---------------------------------------------------------------------------
// StartBatch
// ---------------------------------------------------------------------------

void CapsWriterApp::StartBatch(const std::wstring& target,
                                const std::string& model_id,
                                bool recursive, bool split_long, bool force,
                                bool hidden, bool start_server, bool stop_server) {
    // Step 1 — maybe start server first.
    bool port_open = is_port_open(kDefaultPort);
    if (start_server && !port_open) {
        POST_MSG(WM_APP_LAMP, static_cast<WPARAM>(2/*Yellow*/), 0);

        if (!StartServerProcess()) {
            POST_MSG(WM_APP_LAMP, static_cast<WPARAM>(1/*Red*/), 0);
            return;
        }

        // Wait for port on detach thread, then post StartBatch.
        std::thread([this, target, model_id, recursive, split_long, force, hidden, stop_server] {
            if (WaitForPort(kDefaultPort, 180000)) {
                POST_MSG(WM_APP_LAMP, static_cast<WPARAM>(3/*Green*/), 0);
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                POST_MSG(WM_APP_START_BATCH, 0,
                    reinterpret_cast<LPARAM>(new std::tuple<std::wstring,std::string,bool,bool,bool,bool,bool,bool>(
                        target, model_id, recursive, split_long, force, hidden, true, stop_server)));
            } else {
                POST_MSG(WM_APP_LAMP, static_cast<WPARAM>(2/*Yellow*/), 0);
            }
        }).detach();
        return;
    }

    // Step 2 — Run batch directly (or deferred by WM_APP_START_BATCH above).
    // Note: if start_server was requested but port is already open, fall through here.
    // If deferred, we don't reach this point.
    {
        POST_MSG(WM_APP_LAMP, static_cast<WPARAM>(3/*Green*/), 0);

        batch_proc_ = std::make_unique<ProcessManager>();
        ProcessConfig bcfg;
        bcfg.exe = paths_.batch_exe;
        bcfg.working_dir = paths_.root_dir;
        if (paths_.use_python_for_batch) {
            bcfg.args = { L"-u", L"batch_transcribe.py" };
        } else {
            bcfg.args = {};
        }
        bcfg.args.push_back(target);

        // 传入所选模型 — batch_transcribe 负责：写入 config_server.py，
        // 配置或正在运行的模型不一致时先重启服务端（即"默认加载模型"）。
        if (!model_id.empty()) {
            bcfg.args.push_back(L"--model");
            bcfg.args.push_back(std::wstring(model_id.begin(), model_id.end()));  // ID 为 ASCII
        }

        if (!recursive) bcfg.args.push_back(L"--no-recursive");
        if (!split_long) bcfg.args.push_back(L"--no-long-fallback");
        if (force)     bcfg.args.push_back(L"--force");
        if (hidden)    bcfg.args.push_back(L"--hidden");
        if (!start_server) bcfg.args.push_back(L"--no-start-server");
        if (stop_server) bcfg.args.push_back(L"--stop-server");

        batch_proc_->Start(bcfg,
            [this](std::string line) {
                auto* s = new std::string(std::move(line));
                POST_MSG(WM_APP_LOG, reinterpret_cast<WPARAM>(s), 0);
            },
            [this](int code) {
                POST_MSG(WM_APP_EXIT, 1 /*batch*/, static_cast<LPARAM>(code));
            });
    }
}

void CapsWriterApp::StopBatch() {
    if (batch_proc_ && batch_proc_->running()) {
        batch_proc_->Stop(3000);
    }
}

bool CapsWriterApp::WaitForPort(uint16_t port, int timeout_ms) {
    using namespace std::chrono;
    auto start = steady_clock::now();
    while (duration_cast<milliseconds>(steady_clock::now() - start).count() < timeout_ms) {
        if (is_port_open(port)) return true;
        std::this_thread::sleep_for(milliseconds(500));
    }
    return false;
}

// ---------------------------------------------------------------------------
// Open helpers
// ---------------------------------------------------------------------------

void CapsWriterApp::OpenLogDir() const {
    std::wstring logs_path = paths_.root_dir + L"\\logs";
    ShellExecuteW(nullptr, L"open", logs_path.c_str(), nullptr, nullptr, SW_SHOW);
}

void CapsWriterApp::OpenHotwordsFile() const {
    std::wstring hot_path = paths_.root_dir + L"\\hot.txt";
    ShellExecuteW(nullptr, L"open", hot_path.c_str(), nullptr, nullptr, SW_SHOW);
}

void CapsWriterApp::OpenLicense() const {
    std::wstring license = paths_.root_dir + L"\\LICENSE";
    ShellExecuteW(nullptr, L"open", license.c_str(), nullptr, nullptr, SW_SHOW);
}

// ---------------------------------------------------------------------------
// Shutdown
// ---------------------------------------------------------------------------

void CapsWriterApp::Shutdown() {
    if (server_proc_)   { server_proc_->Stop(2000); server_proc_.reset(); }
    if (batch_proc_)    { batch_proc_->Stop(2000); batch_proc_.reset(); }
    tray_.reset();
}
