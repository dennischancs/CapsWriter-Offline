#include "app/capswriter_app.h"
#include "app/bundled_runtime.h"
#include "shellcore/shellcore.h"
#include "process/process_manager.h"
#include "tray/tray_controller.h"
#include "tray/tray_menu.h"

#include <commctrl.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <utility>

namespace fs = std::filesystem;

namespace {
void PostLog(HWND window, std::string line) {
    auto text = std::make_unique<std::string>(std::move(line));
    if (PostMessageW(window, CapsWriterApp::WM_APP_LOG, reinterpret_cast<WPARAM>(text.get()), 0)) {
        text.release();
    }
}
}

CapsWriterApp::CapsWriterApp() = default;
CapsWriterApp::~CapsWriterApp() { Shutdown(); }

// ---------------------------------------------------------------------------
// Tray
// ---------------------------------------------------------------------------

void CapsWriterApp::AttachTray(HWND owner_hwnd) {
    if (!tray_) tray_ = std::make_unique<TrayController>();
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
    if (!argv) return result;
    for (int i = 1; i < argc; ++i) {
        if (_wcsicmp(argv[i], L"--root") == 0 && i + 1 < argc) {
            result = argv[i + 1];
            break;
        }
    }
    LocalFree(argv);
    return result;
}

namespace {
constexpr wchar_t kSettingsKey[] = L"Software\\CapsWriter";
constexpr wchar_t kInstallDirValue[] = L"InstallDirectory";

fs::path ExeDirectory() {
    std::wstring path(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length == path.size()) return {};
    path.resize(length);
    return fs::path(path).parent_path();
}

fs::path ReadInstallDirectory() {
    DWORD bytes = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, kInstallDirValue,
                     RRF_RT_REG_SZ, nullptr, nullptr, &bytes) != ERROR_SUCCESS ||
        bytes < sizeof(wchar_t) || bytes > 32768 * sizeof(wchar_t)) return {};
    std::wstring path(bytes / sizeof(wchar_t), L'\0');
    if (RegGetValueW(HKEY_CURRENT_USER, kSettingsKey, kInstallDirValue,
                     RRF_RT_REG_SZ, nullptr, path.data(), &bytes) != ERROR_SUCCESS) return {};
    path.resize(bytes / sizeof(wchar_t) - 1);
    return path;
}

bool SaveInstallDirectory(const std::wstring& path) {
    return RegSetKeyValueW(HKEY_CURRENT_USER, kSettingsKey, kInstallDirValue, REG_SZ,
                         path.c_str(), static_cast<DWORD>((path.size() + 1) * sizeof(wchar_t)))
                         == ERROR_SUCCESS;
}

bool OfferChooseFolder(const fs::path& path, const InstallCheck& check) {
    std::wstring description = L"请选择包含 start_server.exe 和配置文件的 CapsWriter 安装目录。"
                               L"有效的目录会在下次启动时自动使用。";
    if (!path.empty()) description += L"\n\n当前检查：" + path.native();
    if (!check.missing.empty()) {
        description += L"\n缺少以下组件：";
        for (const auto& item : check.missing) description += L"\n• " + item;
    }

    const TASKDIALOG_BUTTON choose{100, L"选择安装目录…"};
    TASKDIALOGCONFIG dialog{};
    dialog.cbSize = sizeof(dialog);
    dialog.pszWindowTitle = L"CapsWriter";
    dialog.pszMainInstruction = L"未找到完整的 CapsWriter 安装";
    dialog.pszContent = description.c_str();
    dialog.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_SIZE_TO_CONTENT;
    dialog.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    dialog.cButtons = 1;
    dialog.pButtons = &choose;
    dialog.nDefaultButton = choose.nButtonID;
    int button = IDCANCEL;
    return SUCCEEDED(TaskDialogIndirect(&dialog, &button, nullptr, nullptr)) && button == choose.nButtonID;
}

fs::path ChooseInstallDirectory(const fs::path& start) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(__uuidof(FileOpenDialog), nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(dialog.GetAddressOf())))) return {};
    FILEOPENDIALOGOPTIONS options{};
    if (FAILED(dialog->GetOptions(&options)) ||
        FAILED(dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM |
                                  FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR))) return {};
    dialog->SetTitle(L"选择 CapsWriter 安装目录");
    dialog->SetOkButtonLabel(L"使用此目录");
    ComPtr<IShellItem> initial;
    if (!start.empty() && SUCCEEDED(SHCreateItemFromParsingName(
            start.c_str(), nullptr, IID_PPV_ARGS(initial.GetAddressOf())))) {
        dialog->SetFolder(initial.Get());
    }
    if (FAILED(dialog->Show(nullptr))) return {};
    ComPtr<IShellItem> selected;
    if (FAILED(dialog->GetResult(selected.GetAddressOf()))) return {};
    PWSTR name = nullptr;
    const HRESULT hr = selected->GetDisplayName(SIGDN_FILESYSPATH, &name);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> value(name, CoTaskMemFree);
    return SUCCEEDED(hr) && value ? fs::path(value.get()) : fs::path{};
}
} // namespace

bool CapsWriterApp::ResolveToolPaths() {
    const auto accept = [this](InstallCheck& check) {
        std::wstring error;
        const auto runtime = EnsureBundledRuntime(error);
        if (runtime.empty()) {
            MessageBoxW(nullptr, error.c_str(), L"CapsWriter", MB_OK | MB_ICONERROR);
            return false;
        }
        paths_ = std::move(check.tools);
        paths_.runtime_exe = runtime.native();
        return true;
    };
    const auto gui_dir = ExeDirectory();
    const fs::path explicit_root = ParseCommandLineRoot();
    auto root = explicit_root.empty() ? gui_dir : explicit_root;
    auto check = CheckInstallation(root);
    if (check.ready()) return accept(check);

    if (explicit_root.empty()) {
        const auto saved = ReadInstallDirectory();
        if (!saved.empty()) {
            auto remembered = CheckInstallation(saved);
            if (remembered.ready()) return accept(remembered);
            root = saved;
            check = std::move(remembered);
        }
    }

    while (OfferChooseFolder(root, check)) {
        root = ChooseInstallDirectory(root);
        if (root.empty()) return false;
        check = CheckInstallation(root);
        if (check.ready()) {
            if (!accept(check)) return false;
            if (!SaveInstallDirectory(paths_.root_dir)) {
                MessageBoxW(nullptr, L"安装目录已找到，但未能保存。下次启动时可能需要重新选择。",
                            L"CapsWriter", MB_OK | MB_ICONWARNING);
            }
            return true;
        }
    }
    return false;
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

    default_model_id = resolve_default_model(paths_.root_dir, models);
}

ProcessConfig CapsWriterApp::BatchHelperCommand() const {
    ProcessConfig cfg;
    cfg.exe = paths_.runtime_exe;
    cfg.working_dir = paths_.root_dir;
    cfg.args = {L"batch", L"--install-root", paths_.root_dir};
    cfg.parent_job = service_lifetime_.get();
    return cfg;
}

void CapsWriterApp::ForwardHelperLog(HWND window, std::string line) {
    constexpr std::string_view owner_prefix = "prepared-server ";
    if (line.starts_with(owner_prefix)) {
        owned_server_ = line.substr(owner_prefix.size());
        return;
    }
    PostLog(window, std::move(line));
}

void CapsWriterApp::PrepareModel(const std::wstring& model_id, bool switch_model, bool start_server) {
    const HWND window = msg_target_;
    const auto on_exit = [window](int code) {
        PostMessageW(window, WM_APP_PREPARE_EXIT, 0, static_cast<LPARAM>(code));
    };
    if (!service_lifetime_.Open()) {
        PostLog(window, "ERROR 无法初始化后台服务进程管理。");
        on_exit(1);
        return;
    }
    auto command = BatchHelperCommand();
    command.args.push_back(L"--prepare");
    if (!model_id.empty()) command.args.insert(command.args.end(), {L"--model", model_id});
    if (switch_model) command.args.push_back(L"--switch-model");
    if (!start_server) command.args.push_back(L"--no-start-server");
    prepare_proc_ = std::make_unique<ProcessManager>();
    if (!prepare_proc_->Start(command, [this, window](std::string line) {
            ForwardHelperLog(window, std::move(line));
        }, on_exit)) {
        PostLog(window, "ERROR 无法启动模型准备程序。");
        on_exit(1);
    }
}

// The batch CLI owns the configured endpoint and the lifetime of any server it starts.
void CapsWriterApp::StartBatch(const std::wstring& target,
                                const std::wstring& model_id,
                                bool recursive, bool split_long, bool force,
                                bool hidden, bool start_server, bool stop_server) {
    if ((prepare_proc_ && prepare_proc_->running()) || (batch_proc_ && batch_proc_->running())) return;

    if (!service_lifetime_.Open()) {
        PostLog(msg_target_, "ERROR 无法初始化后台服务进程管理。");
        PostMessageW(msg_target_, WM_APP_EXIT, 0, 2);
        return;
    }

    batch_proc_ = std::make_unique<ProcessManager>();
    ProcessConfig cfg = BatchHelperCommand();
    // The option terminator keeps paths distinct from command switches.
    if (!model_id.empty()) {
        cfg.args.push_back(L"--model");
        cfg.args.push_back(model_id);
    } else if (!default_model_id.empty()) {
        cfg.args.insert(cfg.args.end(), {L"--model", default_model_id, L"--use-running-model"});
    }
    if (!recursive) cfg.args.push_back(L"--no-recursive");
    if (!split_long) cfg.args.push_back(L"--no-long-fallback");
    if (force) cfg.args.push_back(L"--force");
    if (hidden) cfg.args.push_back(L"--hidden");
    if (!start_server) cfg.args.push_back(L"--no-start-server");
    cfg.args.push_back(L"--notify-server");
    if (stop_server) {
        cfg.args.push_back(L"--stop-server");
        // A completed helper's pipe reader has already written the identity.
        // The next helper checks it against the current listener before stopping it.
        if (!owned_server_.empty()) {
            cfg.args.push_back(L"--prepared-server");
            cfg.args.emplace_back(owned_server_.begin(), owned_server_.end());
        }
    }
    cfg.args.push_back(L"--");
    cfg.args.push_back(target);

    const HWND target_window = msg_target_;
    auto show_log = [this, target_window](std::string line) {
        ForwardHelperLog(target_window, std::move(line));
    };
    if (!batch_proc_->Start(cfg, show_log, [target_window](int code) {
            PostMessageW(target_window, WM_APP_EXIT, 0, static_cast<LPARAM>(code));
        })) {
        show_log("ERROR 无法启动批量转录程序。");
        PostMessageW(target_window, WM_APP_EXIT, 0, 2);
    }
}

void CapsWriterApp::StopBatch() {
    if (batch_proc_ && batch_proc_->running()) batch_proc_->Kill();
}

// ---------------------------------------------------------------------------
// Open helpers
// ---------------------------------------------------------------------------

bool CapsWriterApp::OpenLogDir(HWND owner) const {
    const auto folder = fs::path(paths_.root_dir) / L"logs";
    std::error_code error;
    fs::create_directories(folder, error);
    return !error && reinterpret_cast<INT_PTR>(
        ShellExecuteW(owner, L"open", folder.c_str(), nullptr, paths_.root_dir.c_str(), SW_SHOW)) > 32;
}

bool CapsWriterApp::OpenHotwordsFile(HWND owner) const {
    const auto path = fs::path(paths_.root_dir) / L"hot.txt";
    std::error_code error;
    if (!fs::exists(path, error) && !error) {
        const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                        nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        CloseHandle(file);
    }
    if (!fs::is_regular_file(path, error)) return false;
    return reinterpret_cast<INT_PTR>(
        ShellExecuteW(owner, L"open", path.c_str(), nullptr, paths_.root_dir.c_str(), SW_SHOW)) > 32;
}

// ---------------------------------------------------------------------------
// Shutdown
// ---------------------------------------------------------------------------

void CapsWriterApp::Shutdown() {
    if (prepare_proc_) { prepare_proc_->Stop(2000); prepare_proc_.reset(); }
    if (batch_proc_)    { batch_proc_->Stop(2000); batch_proc_.reset(); }
    service_lifetime_.Close();
    tray_.reset();
}
