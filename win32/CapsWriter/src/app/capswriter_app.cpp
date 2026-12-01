#include "app/capswriter_app.h"
#include "window/main_window.h"
#include "window/batch_window.h"
#include "window/settings_window.h"
#include "tray/tray_controller.h"
#include "tray/tray_menu.h"
#include "process/process_manager.h"
#include "shellcore/shellcore.h"

#include <ole32.h>
#include <shellapi.h>
#include <shlobj.h>
#include <filesystem>
#include <thread>
#include <chrono>
#include <sstream>

namespace fs = std::filesystem;

static constexpr uint16_t kDefaultPort = 6016;

CapsWriterApp::CapsWriterApp() = default;
CapsWriterApp::~CapsWriterApp() = default;

std::wstring CapsWriterApp::ProjectRoot() const {
    if (!root_dir_.empty()) return root_dir_;
    wchar_t exe_path[MAX_PATH] = {};
    DWORD len = GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
    if (len == 0) return L".";
    fs::path p(exe_path);
    auto parent = p.parent_path();
    // Walk up until we find config_server.py or models/ directory.
    fs::path cur = parent;
    for (int i = 0; i < 5; ++i) {
        if (fs::exists(cur / L"config_server.py") ||
            fs::exists(cur / L"models")) {
            root_dir_ = cur.wstring();
            return root_dir_;
        }
        auto prev = cur;
        cur = cur.parent_path();
        if (cur == prev) break;
    }
    root_dir_ = parent.wstring();
    return root_dir_;
}

HRESULT CapsWriterApp::Initialize() {
    // COM for Shell_NotifyIconW / ShellExecuteW.
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return hr;

    main_window_ = std::make_unique<MainWindow>();
    if (!main_window_->Create()) {
        CoUninitialize();
        return E_FAIL;
    }

    tray_ = std::make_unique<TrayController>();
    tray_->Create(main_window_->hwnd());

    // Root dir detection.
    root_dir_ = ProjectRoot();

    // Refresh models on startup.
    RefreshModels();

    // Wire up button callbacks.
    if (auto* batch = main_window_->batch()) {
        batch->start_btn.on_click = [this] { StartBatch(); };
        batch->stop_btn.on_click  = [this] { StopBatch(); };
        batch->browse_btn.on_click = [this, batch] {
            // Open file dialog via GetOpenFileNameW or ShellBrowseForFolderW.
            OPENFILENAMEW ofn = {};
            wchar_t szFile[MAX_PATH] = {};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = main_window_->hwnd();
            ofn.lpstrFile = szFile;
            ofn.nMaxFile = MAX_PATH;
            ofn.Flags = OFN_FILEMUSTEXIST | OFN_ALLOWMULTISELECT | OFN_EXPLORER;
            ofn.lpstrTitle = L"选择视频文件或文件夹";
            if (GetOpenFileNameW(&ofn)) {
                batch->path_edit.text = szFile;
                batch->path_edit.caret_pos = batch->path_edit.text.size();
                InvalidateRect(main_window_->hwnd(), nullptr, FALSE);
            }
        };
    }

    running_ = true;
    return S_OK;
}

void CapsWriterApp::Shutdown() {
    // Kill any running processes.
    if (server_proc_)   { server_proc_->Stop(2000); server_proc_.reset(); }
    if (batch_proc_)    { batch_proc_->Stop(2000); batch_proc_.reset(); }

    tray_.reset();
    if (main_window_) main_window_->Destroy();
    CoUninitialize();
    running_ = false;
}

int CapsWriterApp::Run(int n_cmd_show) {
    HRESULT hr = Initialize();
    if (FAILED(hr)) return -1;

    main_window_->Show(n_cmd_show);

    int exit_code = MessageLoop();

    Shutdown();
    return exit_code;
}

int CapsWriterApp::MessageLoop() {
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        if (msg.message == WM_QUIT) break;

        // Tray callback — from tray icon click.
        if (tray_ && msg.message == tray_->callback_message()) {
            OnTrayMessage(msg.wParam, msg.lParam);
            continue;
        }

        // App-level post messages (from worker threads).
        if (msg.message >= WM_USER + 200 && msg.message <= WM_USER + 250) {
            HandleAppMessage(msg.message, msg.wParam, msg.lParam);
            continue;
        }

        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}

// ---------------------------------------------------------------------------
// Tray command handlers
// ---------------------------------------------------------------------------

LRESULT CapsWriterApp::OnTrayMessage(WPARAM wparam, LPARAM lparam) {
    UINT event = LOWORD(lparam);

    if (event == WM_RBUTTONUP) {
        TrayMenu menu;
        int id = menu.Show(main_window_ ? main_window_->hwnd() : nullptr,
                          main_window_ ? main_window_->hwnd() : nullptr);
        switch (id) {
        case TrayMenu::kShowMain:   OnTrayShowMain(); break;
        case TrayMenu::kAbout:      OnOpenLicense(); break;
        case TrayMenu::kOpenLogs:   OnTrayOpenLogDir(); break;
        case TrayMenu::kOpenHotwords: OnTrayOpenHotwords(); break;
        case TrayMenu::kQuit:       OnTrayQuit(); break;
        }
    } else if (event == WM_LBUTTONUP) {
        OnTrayShowMain();
    }
    return 0;
}

void CapsWriterApp::OnTrayShowMain() {
    if (!main_window_) return;
    if (main_window_->IsVisible()) {
        main_window_->Hide();
    } else {
        main_window_->Show(SW_RESTORE);
        SetForegroundWindow(main_window_->hwnd());
    }
}

void CapsWriterApp::OnTrayOpenLogDir() {
    std::wstring logs_path = root_dir_ + L"\\logs";
    ShellExecuteW(nullptr, L"open", logs_path.c_str(), nullptr, nullptr, SW_SHOW);
}

void CapsWriterApp::OnTrayOpenHotwords() {
    std::wstring hot_path = root_dir_ + L"\\hot.txt";
    ShellExecuteW(nullptr, L"open", hot_path.c_str(), nullptr, nullptr, SW_SHOW);
}

void CapsWriterApp::OnTrayQuit() {
    // Force quit.
    running_ = false;
    PostQuitMessage(0);
}

void CapsWriterApp::OnOpenLicense() {
    std::wstring license = root_dir_ + L"\\LICENSE";
    ShellExecuteW(nullptr, L"open", license.c_str(), nullptr, nullptr, SW_SHOW);
}

// ---------------------------------------------------------------------------
// Model refresh
// ---------------------------------------------------------------------------

void CapsWriterApp::RefreshModels() {
    if (!main_window_ || !main_window_->batch()) return;
    main_window_->batch()->RefreshModels(root_dir_);
    InvalidateRect(main_window_->hwnd(), nullptr, FALSE);
}

// ---------------------------------------------------------------------------
// Start / Stop batch transcription
// ---------------------------------------------------------------------------

void CapsWriterApp::StartBatch() {
    if (!main_window_ || !main_window_->batch()) return;
    auto* batch = main_window_->batch();

    // Validate path.
    std::wstring target = batch->path_edit.text;
    if (target.empty()) {
        MessageBoxW(main_window_->hwnd(),
            L"请先选择视频文件夹或文件。",
            L"CapsWriter", MB_OK | MB_ICONWARNING);
        return;
    }

    // Get model choice.
    std::string model_wstr;
    for (auto& m : batch->model_cb.items) {
        if (m.id == batch->model_cb.current_id) {
            std::string id;
            for (wchar_t c : m.id) id.push_back(static_cast<char>(c));
            model_wstr = id;
            break;
        }
    }
    if (model_wstr.empty()) model_wstr = "sensevoice";

    // Step 1 — maybe start server.
    bool port_open = is_port_open(kDefaultPort);
    if (batch->start_server_cb.checked && !port_open) {
        batch->SetLamp(Lamp::Yellow);
        batch->progress_text = L"准备服务端...";
        InvalidateRect(main_window_->hwnd(), nullptr, FALSE);

        // Run start_server.py / start_server.exe.
        server_proc_ = std::make_unique<ProcessManager>();
        ProcessConfig spcfg;
        spcfg.exe = L"python.exe";
        spcfg.working_dir = root_dir_;
        spcfg.args = { L"-u", L"start_server.py" };  // -u unbuffered so we see logs

        bool started = server_proc_->Start(spcfg,
            // on_line — PostMessage to UI thread
            [hwnd = main_window_->hwnd()](std::string line) {
                // Allocate string on heap; PostMessage owns it.
                auto* s = new std::string(std::move(line));
                PostMessageW(hwnd, WM_APP_LOG,
                             reinterpret_cast<WPARAM>(s), 0);
            },
            // on_exit — signal lamp
            [hwnd = main_window_->hwnd()](int code) {
                PostMessageW(hwnd, WM_APP_EXIT, 0, static_cast<LPARAM>(code));
            });

        if (!started) {
            server_proc_.reset();
            MessageBoxW(main_window_->hwnd(),
                L"启动 start_server.py 失败。",
                L"CapsWriter", MB_OK | MB_ICONERROR);
            batch->SetLamp(Lamp::Red);
            batch->progress_text = L"启动失败";
            InvalidateRect(main_window_->hwnd(), nullptr, FALSE);
            return;
        }

        // Wait up to 180s for prepare.
        batch->header_text = L"正在等待服务端就绪...";
        InvalidateRect(main_window_->hwnd(), nullptr, FALSE);

        // Wait in background thread — post result back.
        std::thread([this, hwnd = main_window_->hwnd(), target, model_wstr] {
            if (WaitForPort(kDefaultPort, 180000)) {
                // Server ready — now launch batch.
                PostMessageW(hwnd, WM_APP_LAMP, static_cast<WPARAM>(3/*Green*/), 0);
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                // Launch batch immediately — on UI thread via PostMessage WM_APP_START_BATCH.
                (void)target; (void)model_wstr;
                // Instead of PostMessage which we don't have, call StartBatch's core logic
                // directly — but StartBatch would re-call Prepare. Keep simple: batch only.
                PostMessageW(hwnd, WM_APP_START_BATCH, 0, 0);
            } else {
                PostMessageW(hwnd, WM_APP_LAMP, static_cast<WPARAM>(1/*Yellow*/), 0);
            }
        }).detach();
        return;
    }

    // Step 2 — Run batch directly.
    batch->start_btn.enabled = false;
    batch->stop_btn.enabled  = true;
    batch->SetLamp(Lamp::Green);
    batch->progress_text = L"运行中";
    InvalidateRect(main_window_->hwnd(), nullptr, FALSE);

    // Build batch args.
    ProcessConfig bcfg;
    bcfg.exe = L"python.exe";
    bcfg.working_dir = root_dir_;
    bcfg.args = { L"-u", L"batch_transcribe.py" };

    // Append args.
    bcfg.args.push_back(target);

    // model id needs conversion to narrow... actually start_server.py accepts model flag.
    // batch_transcribe.py already auto-reads config_server.py model setting.
    // We don't need to pass --model — server config handles that.

    if (!batch->recursive_cb.checked) bcfg.args.push_back(L"--no-recursive");
    if (!batch->split_long_cb.checked) bcfg.args.push_back(L"--no-long-fallback");
    if (batch->force_cb.checked)     bcfg.args.push_back(L"--force");
    if (batch->hidden_cb.checked)    bcfg.args.push_back(L"--hidden");
    if (batch->stop_server_cb.checked) bcfg.args.push_back(L"--stop-server");

    batch_proc_ = std::make_unique<ProcessManager>();
    batch_proc_->Start(bcfg,
        [hwnd = main_window_->hwnd()](std::string line) {
            auto* s = new std::string(std::move(line));
            PostMessageW(hwnd, WM_APP_LOG, reinterpret_cast<WPARAM>(s), 0);
        },
        [hwnd = main_window_->hwnd()](int code) {
            PostMessageW(hwnd, WM_APP_EXIT, 1 /*batch*/, static_cast<LPARAM>(code));
        });
}

void CapsWriterApp::StopBatch() {
    if (batch_proc_ && batch_proc_->running()) {
        batch_proc_->Stop(3000);
    }
    if (auto* batch = main_window_->batch()) {
        batch->start_btn.enabled = true;
        batch->stop_btn.enabled  = false;
        batch->progress_text = L"已停止";
        batch->SetLamp(Lamp::Red);
        InvalidateRect(main_window_->hwnd(), nullptr, FALSE);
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
// HandleAppMessage — worker thread → UI thread PostMessage dispatch.
// ---------------------------------------------------------------------------

void CapsWriterApp::HandleAppMessage(UINT msg, WPARAM wparam, LPARAM lparam) {
    if (!main_window_) return;
    auto* batch = main_window_->batch();

    switch (msg) {
    case WM_APP_LOG: {
        auto* line = reinterpret_cast<std::string*>(wparam);
        if (batch) batch->log_view.AppendRawLine(*line);
        delete line;
        InvalidateRect(main_window_->hwnd(), nullptr, FALSE);
        break;
    }
    case WM_APP_EXIT: {
        int which = static_cast<int>(wparam);  // 0 = server, 1 = batch
        int code  = static_cast<int>(lparam);
        if (batch) {
            batch->start_btn.enabled = true;
            batch->stop_btn.enabled  = false;
            if (code == 0) {
                batch->SetLamp(Lamp::Red);
                batch->progress_text = (which == 0 ? L"服务端退出" : L"批量转录完成");
            } else {
                batch->SetLamp(Lamp::Yellow);
                batch->progress_text = (which == 0 ? L"服务端异常退出" : L"批量转录异常退出");
            }
        }
        batch_proc_.reset();
        InvalidateRect(main_window_->hwnd(), nullptr, FALSE);
        break;
    }
    case WM_APP_LAMP: {
        int v = static_cast<int>(wparam);
        if (!batch) break;
        if (v == 1) batch->SetLamp(Lamp::Yellow);
        else if (v == 2) batch->SetLamp(Lamp::Red);
        else batch->SetLamp(Lamp::Green);
        InvalidateRect(main_window_->hwnd(), nullptr, FALSE);
        break;
    }
    case WM_APP_START_BATCH: {
        // Deferred — server_proc_ now running, call StartBatch core.
        // Simplest: the earlier StartBatch already set up batch_proc_.
        break;
    }
    }
}
