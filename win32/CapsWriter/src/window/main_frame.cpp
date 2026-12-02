// main_frame.cpp — native Win32++ main window with standard common controls.
// Uses CWnd (not CFrame) to avoid CFrame's hard dependency on .rc resources
// that cause 0xC000041D on startup when resources are missing.

#include "window/main_frame.h"
#include "app/capswriter_app.h"
#include "shellcore/shellcore.h"
#include "tray/tray_controller.h"
#include "tray/tray_menu.h"
#include "capswriter_version.h"
#include "app_icon.h"
#include <shellapi.h>
#include <shobjidl.h>
#include <wrl/implements.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>

// ---------------------------------------------------------------------------
// Helpers.
// ---------------------------------------------------------------------------

// 现代视觉常量 — 柔和浅灰背景 + 深灰文字，避免原生纯白的生硬感。
namespace {
constexpr COLORREF kBgColor   = RGB(247, 248, 250);
constexpr COLORREF kTextColor = RGB(52, 56, 64);
constexpr wchar_t kGuiSettingsKey[] = L"Software\\CapsWriter";
constexpr wchar_t kCloseBehaviorValue[] = L"CloseBehavior";
constexpr DWORD kAskOnClose = 0;
constexpr DWORD kHideOnClose = 1;
constexpr DWORD kQuitOnClose = 2;
constexpr int kCloseToTrayButton = 100;
constexpr int kQuitAppButton = 101;

std::optional<CloseChoice> ReadCloseChoice() {
    DWORD choice = kAskOnClose;
    DWORD size = sizeof(choice);
    if (RegGetValueW(HKEY_CURRENT_USER, kGuiSettingsKey, kCloseBehaviorValue,
                     RRF_RT_REG_DWORD, nullptr, &choice, &size) == ERROR_SUCCESS) {
        if (choice == kHideOnClose) return CloseChoice::Tray;
        if (choice == kQuitOnClose) return CloseChoice::Quit;
    }
    return std::nullopt;
}

int CloseChoiceIndex(std::optional<CloseChoice> choice) {
    if (!choice) return static_cast<int>(kAskOnClose);
    return *choice == CloseChoice::Tray ? kHideOnClose : kQuitOnClose;
}

bool WriteCloseChoice(DWORD choice) {
    return RegSetKeyValueW(HKEY_CURRENT_USER, kGuiSettingsKey, kCloseBehaviorValue,
                           REG_DWORD, &choice, sizeof(choice)) == ERROR_SUCCESS;
}

std::optional<ClosePrompt> PromptForClose(HWND owner) {
    const TASKDIALOG_BUTTON actions[] = {
        {kCloseToTrayButton, L"最小化到托盘\n在后台继续运行，可从托盘恢复窗口。"},
        {kQuitAppButton, L"退出应用\n结束当前转录，并关闭此窗口启动的后台服务。"},
    };
    TASKDIALOGCONFIG dialog{};
    dialog.cbSize = sizeof(dialog);
    dialog.hwndParent = owner;
    dialog.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION |
                     TDF_POSITION_RELATIVE_TO_WINDOW;
    dialog.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    dialog.pszWindowTitle = L"CapsWriter";
    dialog.pszMainInstruction = L"关闭窗口时要怎么做？";
    dialog.cButtons = static_cast<UINT>(std::size(actions));
    dialog.pButtons = actions;
    dialog.nDefaultButton = kCloseToTrayButton;
    dialog.pszVerificationText = L"记住这次选择，下次不再询问";

    int clicked = IDCANCEL;
    BOOL remember = FALSE;
    if (FAILED(TaskDialogIndirect(&dialog, &clicked, nullptr, &remember))) {
        ::MessageBoxW(owner, L"无法打开关闭选项。可以从系统托盘菜单退出。",
                      L"CapsWriter", MB_OK | MB_ICONWARNING);
        return std::nullopt;
    }
    if (clicked == kCloseToTrayButton) return ClosePrompt{CloseChoice::Tray, remember != FALSE};
    if (clicked == kQuitAppButton) return ClosePrompt{CloseChoice::Quit, remember != FALSE};
    return std::nullopt;
}

HBRUSH UiBgBrush() {
    static HBRUSH s_brush = CreateSolidBrush(kBgColor);
    return s_brush;
}
const UINT kTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

void SetWindowIcons(HWND window, UINT dpi) {
    SendMessageW(window, WM_SETICON, ICON_BIG,
        reinterpret_cast<LPARAM>(LoadAppIcon(dpi, false)));
    SendMessageW(window, WM_SETICON, ICON_SMALL,
        reinterpret_cast<LPARAM>(LoadAppIcon(dpi, true)));
}
}

static HWND MakeChild(Win32xx::CWnd& wnd, LPCTSTR cls, LPCTSTR text,
    DWORD style, int x, int y, int w, int h, Win32xx::CWnd& parent, UINT id) {
    return wnd.CreateEx(0, cls, text, style, x, y, w, h,
        parent.GetHwnd(), reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)));
}

namespace {
constexpr DWORD kChooseFolderButton = 1;

using Microsoft::WRL::ComPtr;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;
using Microsoft::WRL::ClassicCom;

bool IsFileSystemDirectory(IShellItem* item) {
    constexpr SFGAOF folder = SFGAO_FOLDER | SFGAO_FILESYSTEM;
    SFGAOF attributes{};
    return item && SUCCEEDED(item->GetAttributes(folder | SFGAO_STREAM, &attributes)) &&
           attributes == folder;
}

// The normal Open action navigates into folders. Keep that behavior and offer
// an explicit way to accept a folder in the same native dialog.
class TargetDialogEvents final :
    public RuntimeClass<RuntimeClassFlags<ClassicCom>, IFileDialogEvents, IFileDialogControlEvents> {
public:
    IFACEMETHODIMP OnButtonClicked(IFileDialogCustomize* controls, DWORD id) override {
        if (id != kChooseFolderButton) return S_OK;

        ComPtr<IFileDialog> dialog;
        HRESULT result = controls->QueryInterface(IID_PPV_ARGS(dialog.GetAddressOf()));
        if (FAILED(result)) return result;

        folder_ = GetFolderTarget(dialog.Get());
        if (!folder_) return S_OK;
        result = dialog->Close(S_OK);
        if (FAILED(result)) folder_.Reset();
        return result;
    }

    IFACEMETHODIMP OnFolderChange(IFileDialog* dialog) override { return UpdateFolderButton(dialog); }
    IFACEMETHODIMP OnSelectionChange(IFileDialog* dialog) override { return UpdateFolderButton(dialog); }
    IFACEMETHODIMP OnFileOk(IFileDialog*) override { return S_OK; }
    IFACEMETHODIMP OnFolderChanging(IFileDialog*, IShellItem*) override { return S_OK; }
    IFACEMETHODIMP OnShareViolation(IFileDialog*, IShellItem*, FDE_SHAREVIOLATION_RESPONSE* response) override {
        *response = FDESVR_DEFAULT;
        return S_OK;
    }
    IFACEMETHODIMP OnTypeChange(IFileDialog*) override { return S_OK; }
    IFACEMETHODIMP OnOverwrite(IFileDialog*, IShellItem*, FDE_OVERWRITE_RESPONSE* response) override {
        *response = FDEOR_DEFAULT;
        return S_OK;
    }
    IFACEMETHODIMP OnItemSelected(IFileDialogCustomize*, DWORD, DWORD) override { return S_OK; }
    IFACEMETHODIMP OnCheckButtonToggled(IFileDialogCustomize*, DWORD, BOOL) override { return S_OK; }
    IFACEMETHODIMP OnControlActivating(IFileDialogCustomize*, DWORD) override { return S_OK; }

    const ComPtr<IShellItem>& folder() const { return folder_; }

private:
    static ComPtr<IShellItem> GetFolderTarget(IFileDialog* dialog) {
        ComPtr<IShellItem> item;
        if (SUCCEEDED(dialog->GetCurrentSelection(item.GetAddressOf())) && IsFileSystemDirectory(item.Get())) {
            return item;
        }
        if (SUCCEEDED(dialog->GetFolder(item.ReleaseAndGetAddressOf())) && IsFileSystemDirectory(item.Get())) {
            return item;
        }
        return {};
    }

    static HRESULT UpdateFolderButton(IFileDialog* dialog) {
        ComPtr<IFileDialogCustomize> controls;
        const HRESULT result = dialog->QueryInterface(IID_PPV_ARGS(controls.GetAddressOf()));
        if (FAILED(result)) return result;
        return controls->SetControlState(kChooseFolderButton,
            GetFolderTarget(dialog) ? CDCS_ENABLEDVISIBLE : CDCS_VISIBLE);
    }

    ComPtr<IShellItem> folder_;
};

bool SetTargetDialogFolder(IFileDialog* dialog, std::filesystem::path folder) {
    if (folder.empty()) return false;
    ComPtr<IShellItem> item;
    const HRESULT result = ::SHCreateItemFromParsingName(folder.make_preferred().c_str(), nullptr,
        IID_PPV_ARGS(item.GetAddressOf()));
    return SUCCEEDED(result) && SUCCEEDED(dialog->SetFolder(item.Get()));
}

HRESULT ChooseTarget(HWND owner, const std::wstring& root, const std::wstring& previous_target,
                     std::wstring& path) {
    ComPtr<IFileOpenDialog> dialog;
    HRESULT hr = ::CoCreateInstance(__uuidof(FileOpenDialog), nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(dialog.GetAddressOf()));
    if (FAILED(hr)) return hr;

    FILEOPENDIALOGOPTIONS options{};
    if (FAILED(hr = dialog->GetOptions(&options))) return hr;
    options |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_FILEMUSTEXIST | FOS_NOCHANGEDIR;
    if (FAILED(hr = dialog->SetOptions(options))) return hr;
    if (FAILED(hr = dialog->SetTitle(L"打开转录文件或文件夹"))) return hr;

    auto initial_folder = std::filesystem::path(previous_target);
    std::error_code error;
    if (std::filesystem::is_regular_file(initial_folder, error)) initial_folder = initial_folder.parent_path();
    // SetFolder uses this path even after Windows has saved the last visited folder.
    if (!SetTargetDialogFolder(dialog.Get(), initial_folder)) SetTargetDialogFolder(dialog.Get(), root);

    ComPtr<IFileDialogCustomize> controls;
    if (FAILED(hr = dialog.As(&controls))) return hr;
    if (FAILED(hr = controls->AddPushButton(kChooseFolderButton, L"使用文件夹"))) return hr;
    if (FAILED(hr = controls->MakeProminent(kChooseFolderButton))) return hr;

    const auto events = Microsoft::WRL::Make<TargetDialogEvents>();
    if (!events) return E_OUTOFMEMORY;
    DWORD cookie{};
    if (FAILED(hr = dialog->Advise(events.Get(), &cookie))) return hr;
    hr = dialog->Show(owner);
    dialog->Unadvise(cookie);
    if (FAILED(hr)) return hr;

    ComPtr<IShellItem> item = events->folder();
    if (!item && FAILED(hr = dialog->GetResult(item.GetAddressOf()))) return hr;
    PWSTR value = nullptr;
    hr = item->GetDisplayName(SIGDN_FILESYSPATH, &value);
    std::unique_ptr<wchar_t, decltype(&::CoTaskMemFree)> text(value, ::CoTaskMemFree);
    if (SUCCEEDED(hr) && text) path = text.get();
    return hr;
}

std::wstring ResolveTarget(std::wstring input, const std::wstring& working_dir) {
    const auto first = input.find_first_not_of(L" \t\r\n");
    if (first == std::wstring::npos) return {};
    input = input.substr(first, input.find_last_not_of(L" \t\r\n") - first + 1);
    // Windows Explorer's “Copy as path” includes a pair of double quotes.
    if (input.size() >= 2 && input.front() == L'"' && input.back() == L'"') {
        input = input.substr(1, input.size() - 2);
    }
    if (input.empty()) return {};

    namespace fs = std::filesystem;
    fs::path path(input);
    if (!path.is_absolute() && !working_dir.empty()) path = fs::path(working_dir) / path;
    std::error_code error;
    path = fs::absolute(path, error);
    if (error) return {};
    const auto status = fs::status(path, error);
    if (error || (!fs::is_directory(status) && !fs::is_regular_file(status))) return {};
    return path.native();
}
} // namespace

LRESULT CPathEdit::WndProc(UINT msg, WPARAM wparam, LPARAM lparam) {
    if (msg != WM_DROPFILES) return CEdit::WndProc(msg, wparam, lparam);

    struct Drop {
        HDROP handle;
        ~Drop() { ::DragFinish(handle); }
    } drop{reinterpret_cast<HDROP>(wparam)};
    const UINT count = ::DragQueryFileW(drop.handle, 0xFFFFFFFF, nullptr, 0);
    if (count > 1) {
        ::MessageBoxW(::GetParent(GetHwnd()), L"请一次拖入一个文件或文件夹。", L"选择转录目标",
            MB_OK | MB_ICONINFORMATION);
        return 0;
    }
    if (count == 1) {
        const UINT length = ::DragQueryFileW(drop.handle, 0, nullptr, 0);
        std::wstring path(static_cast<size_t>(length) + 1, L'\0');
        if (length && ::DragQueryFileW(drop.handle, 0, path.data(), length + 1) == length) {
            SetWindowText(path.c_str());
        }
    }
    return 0;
}

// ---------------------------------------------------------------------------
// Construction + window class registration.
// ---------------------------------------------------------------------------

CMainFrame::CMainFrame() {}

void CMainFrame::PreRegisterClass(WNDCLASS& wc) {
    wc.lpszClassName = L"CapsWriterMainWnd";
    wc.hbrBackground = UiBgBrush();  // 柔和浅灰，替代刺眼的 COLOR_WINDOW
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.hInstance     = GetModuleHandleW(nullptr);
    wc.hIcon         = LoadAppIcon(GetDpiForSystem(), false);
}

void CMainFrame::PreCreate(CREATESTRUCT& cs) {
    cs.style = WS_OVERLAPPEDWINDOW;
    const UINT dpi = GetDpiForSystem();
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    cs.cx = std::min(MulDiv(960, dpi, 96), static_cast<int>(work.right - work.left));
    cs.cy = std::min(MulDiv(660, dpi, 96), static_cast<int>(work.bottom - work.top));
    cs.x  = CW_USEDEFAULT;
    cs.y  = CW_USEDEFAULT;
}

// ---------------------------------------------------------------------------
// OnCreate.
// ---------------------------------------------------------------------------

int CMainFrame::OnCreate(CREATESTRUCT& cs) {
    int rc = CWnd::OnCreate(cs);
    if (rc == -1) return -1;

    SetWindowText(L"CapsWriter");

    SetWindowIcons(GetHwnd(), GetDpiForWindow(GetHwnd()));

    CreateBatchPage();
    CreateSettingsPage();

    UpdateFonts(GetDpiForWindow(GetHwnd()));

    if (auto* pApp = CapsWriterApp::GetInstance()) {
        pApp->SetMsgTarget(GetHwnd());
        pApp->AttachTray(GetHwnd());
    }

    SyncModelCombos();
    SetLamp(Lamp::Red);

    // 模型自动刷新 — 周期性重扫 models/ 目录，列表变化时同步下拉框。
    SetTimer(kModelRefreshTimerId, kModelRefreshIntervalMs, nullptr);

    DoLayout();
    return rc;
}

// ---------------------------------------------------------------------------
// CreateBatchPage.
// ---------------------------------------------------------------------------

void CMainFrame::CreateBatchPage() {
    tab_.CreateEx(0, WC_TABCONTROLW, L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS,
        0, 0, 0, 0, *this, 0);

    TCITEMW tie = {};
    tie.mask = TCIF_TEXT;
    wchar_t tab0[] = L"批量转录"; tie.pszText = tab0;
    tab_.InsertItem(0, &tie);
    wchar_t tab1[] = L"设置"; tie.pszText = tab1;
    tab_.InsertItem(1, &tie);

    // Row 0.
    path_edit_.CreateEx(WS_EX_CLIENTEDGE, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
        0, 0, 0, 0, *this, 0);
    path_edit_.SetLimitText(32767);
    path_edit_.SendMessage(EM_SETCUEBANNER, TRUE,
        reinterpret_cast<LPARAM>(L"输入、粘贴或拖入文件或文件夹路径"));
    ::DragAcceptFiles(path_edit_.GetHwnd(), TRUE);
    MakeChild(browse_btn_, L"BUTTON", L"打开…",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        0, 0, 0, 0, *this, IDC_BROWSE);

    // Checkboxes.
    MakeChild(recursive_cb_, L"BUTTON", L"递归搜索",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP, 0,0,0,0,*this,0);
    recursive_cb_.SetCheck(BST_CHECKED);
    MakeChild(force_cb_, L"BUTTON", L"强制重新转录",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP, 0,0,0,0,*this,0);
    MakeChild(split_cb_, L"BUTTON", L"长音频分段",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP, 0,0,0,0,*this,0);
    split_cb_.SetCheck(BST_CHECKED);
    MakeChild(hidden_cb_, L"BUTTON", L"后台运行",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP, 0,0,0,0,*this,0);
    MakeChild(start_server_cb_, L"BUTTON", L"自动启动服务端",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP, 0,0,0,0,*this,0);
    start_server_cb_.SetCheck(BST_CHECKED);
    MakeChild(stop_server_cb_, L"BUTTON", L"完成后停止服务",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP, 0,0,0,0,*this,0);
    stop_server_cb_.SetCheck(BST_UNCHECKED);

    // Model and log filters follow the options in the visual and keyboard order.
    MakeChild(model_label_, L"STATIC", L"模型",
        WS_CHILD | WS_VISIBLE | SS_LEFT, 0, 0, 0, 0, *this, 0);
    MakeChild(model_cb_, L"COMBOBOX", L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | CBS_DROPDOWNLIST,
        0, 0, 0, 0, *this, IDC_MODEL);
    MakeChild(model_refresh_btn_, L"BUTTON", L"刷新",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        0, 0, 0, 0, *this, IDC_REFRESH_MODEL);
    MakeChild(log_label_, L"STATIC", L"日志",
        WS_CHILD | WS_VISIBLE | SS_LEFT, 0, 0, 0, 0, *this, 0);
    MakeChild(log_level_cb_, L"COMBOBOX", L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | CBS_DROPDOWNLIST,
        0, 0, 0, 0, *this, IDC_LOG_LEVEL);
    log_level_cb_.AddString(L"DEBUG");
    log_level_cb_.AddString(L"INFO");
    log_level_cb_.AddString(L"WARNING");
    log_level_cb_.AddString(L"ERROR");
    log_level_cb_.SetCurSel(1);

    // Start / stop buttons.
    MakeChild(start_btn_, L"BUTTON", L"开始转录",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP, 0,0,0,0,*this,IDC_START);
    MakeChild(stop_btn_, L"BUTTON", L"停止转录",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP, 0,0,0,0,*this,IDC_STOP);
    stop_btn_.EnableWindow(FALSE);

    // The file count, task status, and server status each have their own label.
    MakeChild(header_text_, L"STATIC", L"当前 0 / 总计 0",
        WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE, 0,0,0,0,*this,0);
    MakeChild(batch_status_, L"STATIC", L"空闲",
        WS_CHILD | WS_VISIBLE | SS_RIGHT | SS_CENTERIMAGE, 0,0,0,0,*this,0);
    MakeChild(lamp_static_, L"STATIC", L"●",
        WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE, 0,0,0,0,*this,0);
    MakeChild(ready_text_, L"STATIC", L"还没准备好",
        WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE, 0,0,0,0,*this,0);

    // Progress bar.
    MakeChild(progress_bar_, PROGRESS_CLASSW, L"",
        WS_CHILD | WS_VISIBLE | PBS_SMOOTH, 0,0,0,0,*this,0);
    progress_bar_.SetRange(0, 1000);
    progress_bar_.SetPos(0);

    log_view_.CreateLog(GetHwnd());
}

// ---------------------------------------------------------------------------
// CreateSettingsPage — simple form (address, port, threshold, model select).
// ---------------------------------------------------------------------------

void CMainFrame::CreateSettingsPage() {
    MakeChild(settings_label_addr_, L"STATIC", L"服务端地址：",
        WS_CHILD | SS_LEFT, 0, 0, 0, 0, *this, 0);
    MakeChild(settings_edit_addr_, L"EDIT", L"",
        WS_CHILD | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL, 0,0,0,0,*this,0);
    settings_edit_addr_.LimitText(253);

    MakeChild(settings_label_port_, L"STATIC", L"端口：",
        WS_CHILD | SS_LEFT, 0,0,0,0,*this,0);
    MakeChild(settings_edit_port_, L"EDIT", L"",
        WS_CHILD | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL | ES_NUMBER, 0,0,0,0,*this,0);
    settings_edit_port_.LimitText(5);

    MakeChild(settings_label_threshold_, L"STATIC", L"长按阈值（秒）：",
        WS_CHILD | SS_LEFT, 0,0,0,0,*this,0);
    MakeChild(settings_edit_threshold_, L"EDIT", L"",
        WS_CHILD | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL, 0,0,0,0,*this,0);
    settings_edit_threshold_.LimitText(16);

    MakeChild(settings_label_model_, L"STATIC", L"默认模型：",
        WS_CHILD | SS_LEFT, 0,0,0,0,*this,0);
    MakeChild(settings_cb_model_, L"COMBOBOX", L"",
        WS_CHILD | WS_TABSTOP | CBS_DROPDOWNLIST, 0,0,0,0,*this,0);

    MakeChild(settings_save_btn_, L"BUTTON", L"写入配置",
        WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, 0,0,0,0,*this,IDC_SETTINGS_SAVE);
    MakeChild(settings_reload_btn_, L"BUTTON", L"重新读取",
        WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, 0,0,0,0,*this,IDC_SETTINGS_RELOAD);
    MakeChild(settings_status_, L"STATIC", L"",
        WS_CHILD | SS_LEFT | SS_NOPREFIX, 0,0,0,0,*this,0);

    MakeChild(settings_label_close_, L"STATIC", L"关闭窗口时：",
        WS_CHILD | SS_LEFT, 0,0,0,0,*this,0);
    MakeChild(settings_cb_close_, WC_COMBOBOXW, L"",
        WS_CHILD | WS_TABSTOP | CBS_DROPDOWNLIST, 0,0,0,0,*this,IDC_CLOSE_BEHAVIOR);
    settings_cb_close_.AddString(L"每次询问");
    settings_cb_close_.AddString(L"最小化到托盘");
    settings_cb_close_.AddString(L"退出应用");
    settings_cb_close_.SetCurSel(CloseChoiceIndex(ReadCloseChoice()));
    UpdateConfigControls();

    // Initially hidden — DoLayout controls visibility via Tab selection.
}

// ---------------------------------------------------------------------------
// DoLayout — 现代留白布局：大边距、分行分组、充足行高。
// ---------------------------------------------------------------------------

void CMainFrame::DoLayout() {
    if (!tab_.GetHwnd()) return;
    const UINT dpi = GetDpiForWindow(GetHwnd());
    const CRect client = GetClientRect();
    const int width = MulDiv(client.Width(), 96, dpi);
    const int height = MulDiv(client.Height(), 96, dpi);
    if (width <= 0 || height <= 0) return;
    const auto px = [dpi](int value) { return MulDiv(value, dpi, 96); };
    const auto move = [&](Win32xx::CWnd& control, int x, int y, int w, int h) {
        control.MoveWindow(px(x), px(y), px(w), px(h));
    };

    const int page_top = 36;
    tab_.SetItemSize(px(104), px(page_top - 4));
    move(tab_, 0, 0, width, page_top);
    const int right = width - kMargin;
    int y = page_top + 22;

    const int browse_x = right - 88;
    move(path_edit_, kMargin, y, browse_x - kMargin - 8, 32);
    move(browse_btn_, browse_x, y, 88, 32);
    y += 47;

    Win32xx::CButton* options[] = { &recursive_cb_, &force_cb_, &split_cb_,
                                    &hidden_cb_, &start_server_cb_, &stop_server_cb_ };
    const int columns = width >= 880 ? 6 : 3;
    const int column_width = (width - 2 * kMargin) / columns;
    for (int i = 0; i < 6; ++i) {
        move(*options[i], kMargin + (i % columns) * column_width, y + (i / columns) * 28,
             column_width, 28);
    }
    y += (6 / columns) * 28 + 14;

    const int model_x = kMargin + 48;
    const int log_x = right - 128;
    const int refresh_x = std::min(model_x + 228, log_x - 134);
    move(model_label_, kMargin, y + 4, 42, 24);
    move(model_cb_, model_x, y, refresh_x - model_x - 8, 160);
    move(model_refresh_btn_, refresh_x, y, 68, 30);
    move(log_label_, log_x - 48, y + 4, 42, 24);
    move(log_level_cb_, log_x, y, 128, 150);
    y += 46;

    move(start_btn_, kMargin, y, 108, 36);
    move(stop_btn_, kMargin + 116, y, 108, 36);
    const int count_x = kMargin + 240;
    const int progress_x = count_x + 148;
    const int status_x = right - 108;
    move(header_text_, count_x, y, progress_x - count_x - 8, 36);
    move(progress_bar_, progress_x, y + 12, status_x - progress_x - 8, 12);
    move(batch_status_, status_x, y, right - status_x, 36);
    move(lamp_static_, kMargin, y + 42, 16, 24);
    move(ready_text_, kMargin + 22, y + 42, 200, 24);
    y += 76;

    move(log_view_, kMargin, y, width - 2 * kMargin, std::max(60, height - y - kMargin));

    // ---- Settings page ----
    int label_sw = 120, field_sw = 300, gap_y = 56;
    int sy = page_top + 32;
    auto settings_row = [&](Win32xx::CStatic& label, Win32xx::CWnd& field, int field_h) {
        move(label, kMargin, sy + 4, label_sw, 26);
        move(field, kMargin + label_sw + 12, sy, field_sw, field_h);
        sy += gap_y;
    };
    settings_row(settings_label_addr_, settings_edit_addr_, 30);
    settings_row(settings_label_port_, settings_edit_port_, 30);
    settings_row(settings_label_threshold_, settings_edit_threshold_, 30);
    move(settings_label_model_, kMargin, sy + 4, label_sw, 26);
    move(settings_cb_model_, kMargin + label_sw + 12, sy, field_sw, 164);
    sy += gap_y + 8;
    move(settings_save_btn_, kMargin + label_sw + 12, sy, 140, 40);
    move(settings_reload_btn_, kMargin + label_sw + 164, sy, 140, 40);
    sy += gap_y;
    settings_row(settings_label_close_, settings_cb_close_, 144);
    move(settings_status_, kMargin, sy - 12, width - 2 * kMargin, 44);

    // NOTE: combo contents are managed by SyncModelCombos(), not layout —
    // repopulating here used to reset the selection on every resize.

    // ---- Apply tab visibility ----
    ApplyTabVisibility();
}

// ---------------------------------------------------------------------------
// ApplyTabVisibility — show/hide batch vs settings page.
// ---------------------------------------------------------------------------

void CMainFrame::ApplyTabVisibility() {
    bool batch = (tab_.GetCurSel() == 0);
    UINT show = batch ? SW_SHOW : SW_HIDE;
    UINT hide = batch ? SW_HIDE : SW_SHOW;

    // Batch page.
    path_edit_.ShowWindow(show);
    browse_btn_.ShowWindow(show);
    model_label_.ShowWindow(show);
    model_refresh_btn_.ShowWindow(show);
    model_cb_.ShowWindow(show);
    log_label_.ShowWindow(show);
    log_level_cb_.ShowWindow(show);
    recursive_cb_.ShowWindow(show);
    force_cb_.ShowWindow(show);
    split_cb_.ShowWindow(show);
    hidden_cb_.ShowWindow(show);
    start_server_cb_.ShowWindow(show);
    stop_server_cb_.ShowWindow(show);
    start_btn_.ShowWindow(show);
    stop_btn_.ShowWindow(show);
    lamp_static_.ShowWindow(show);
    ready_text_.ShowWindow(show);
    header_text_.ShowWindow(show);
    batch_status_.ShowWindow(show);
    progress_bar_.ShowWindow(show);
    log_view_.ShowWindow(show);

    // Settings page (inverse).
    settings_label_addr_.ShowWindow(hide);
    settings_edit_addr_.ShowWindow(hide);
    settings_label_port_.ShowWindow(hide);
    settings_edit_port_.ShowWindow(hide);
    settings_label_threshold_.ShowWindow(hide);
    settings_edit_threshold_.ShowWindow(hide);
    settings_label_model_.ShowWindow(hide);
    settings_cb_model_.ShowWindow(hide);
    settings_save_btn_.ShowWindow(hide);
    settings_reload_btn_.ShowWindow(hide);
    settings_status_.ShowWindow(hide);
    settings_label_close_.ShowWindow(hide);
    settings_cb_close_.ShowWindow(hide);
}

// ---------------------------------------------------------------------------
// Lamp.
// ---------------------------------------------------------------------------

void CMainFrame::SetLamp(Lamp color, const wchar_t* status) {
    lamp_ = color;
    const auto* text = color == Lamp::Green ? L"Ready"
        : color == Lamp::Yellow ? L"正在准备"
        : color == Lamp::Stopped ? L"服务端已停止" : L"还没准备好";
    ready_text_.SetWindowText(status ? status : text);
    ::InvalidateRect(lamp_static_.GetHwnd(), nullptr, TRUE);
}

// ---------------------------------------------------------------------------
// OnSize.
// ---------------------------------------------------------------------------

LRESULT CMainFrame::OnSize(UINT msg, WPARAM wparam, LPARAM lparam) {
    LRESULT r = CWnd::OnSize(msg, wparam, lparam);
    if (wparam != SIZE_MINIMIZED) DoLayout();
    return r;
}

// ---------------------------------------------------------------------------
// OnClose / OnDestroy.
// ---------------------------------------------------------------------------

void CMainFrame::OnClose() {
    if (close_prompt_open_) return;
    const auto saved = ReadCloseChoice();
    std::optional<ClosePrompt> prompt;
    if (!saved) {
        close_prompt_open_ = true;
        prompt = PromptForClose(GetHwnd());
        close_prompt_open_ = false;
    }

    const auto resolution = resolve_close(saved, prompt);
    if (resolution == CloseResolution::Stay) return;
    if (resolution == CloseResolution::Tray) {
        auto* app = CapsWriterApp::GetInstance();
        if (app && (!app->tray() || !app->tray()->created())) app->AttachTray(GetHwnd());
        if (!app || !app->tray() || !app->tray()->created()) {
            ::MessageBoxW(GetHwnd(), L"托盘图标暂时不可用，窗口已保留。",
                          L"CapsWriter", MB_OK | MB_ICONWARNING);
            return;
        }
    }

    if (prompt && prompt->remember) {
        const int choice = CloseChoiceIndex(prompt->choice);
        if (WriteCloseChoice(static_cast<DWORD>(choice))) settings_cb_close_.SetCurSel(choice);
        else ::MessageBoxW(GetHwnd(), L"未能保存关闭偏好，下次关闭时会再次询问。",
                          L"CapsWriter", MB_OK | MB_ICONWARNING);
    }
    if (resolution == CloseResolution::Tray) ShowWindow(SW_HIDE);
    else CWnd::OnClose();
}

void CMainFrame::OnDestroy() {
    KillTimer(kConfigTimerId);
    KillTimer(kLogProgressTimerId);
    if (auto* app = CapsWriterApp::GetInstance()) app->Shutdown();
    MSG pending{};
    while (PeekMessageW(&pending, GetHwnd(), CapsWriterApp::WM_APP_LOG,
                       CapsWriterApp::WM_APP_LOG, PM_REMOVE)) {
        delete reinterpret_cast<std::string*>(pending.wParam);
    }
    KillTimer(kModelRefreshTimerId);
    if (font_)      { DeleteObject(font_); font_ = nullptr; }
    if (font_bold_) { DeleteObject(font_bold_); font_bold_ = nullptr; }
    CWnd::OnDestroy();
    PostQuitMessage(0);
}

// ---------------------------------------------------------------------------
// OnCommand.
// ---------------------------------------------------------------------------

BOOL CMainFrame::OnCommand(WPARAM wparam, LPARAM lparam) {
    UINT cmd = LOWORD(wparam);
    switch (cmd) {
    case IDC_LOG_LEVEL:
        if (HIWORD(wparam) == CBN_SELCHANGE) {
            const auto index = log_level_cb_.GetCurSel();
            if (index >= 0 && index <= static_cast<int>(LogLevel::Error)) {
                FlushLogProgress();
                log_view_.SetLevel(static_cast<LogLevel>(index));
            }
        }
        return TRUE;
    case IDC_BROWSE: {
        const auto* app = CapsWriterApp::GetInstance();
        const std::wstring root = app ? app->paths().root_dir : std::wstring{};
        const auto previous_target = ResolveTarget(path_edit_.GetWindowText().GetString(), root);
        std::wstring path;
        const auto result = ChooseTarget(GetHwnd(), root, previous_target, path);
        if (SUCCEEDED(result) && !path.empty()) {
            path_edit_.SetWindowText(path.c_str());
        } else if (FAILED(result) && result != HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
            ::MessageBoxW(GetHwnd(), L"无法打开选择窗口。可直接输入或拖入路径。", L"选择转录目标",
                MB_OK | MB_ICONWARNING);
        }
        return TRUE;
    }
    case IDC_REFRESH_MODEL:
        if (auto* pApp = CapsWriterApp::GetInstance()) pApp->RefreshModels();
        SyncModelCombos();
        return TRUE;

    case IDC_MODEL:
        if (HIWORD(wparam) == CBN_SELENDOK ||
            (HIWORD(wparam) == CBN_SELCHANGE && !model_cb_.GetDroppedState())) {
            HandleModelSelection();
        }
        return TRUE;

    case IDC_START: {
        auto* pApp = CapsWriterApp::GetInstance();
        if (!pApp || batch_running_ || config_saving_ || warming_up_) return TRUE;
        CStringW target_str = path_edit_.GetWindowText();
        std::wstring target = ResolveTarget(target_str.GetString(), pApp->paths().root_dir);
        if (target.empty()) {
            ::MessageBoxW(GetHwnd(), L"请输入或选择一个可访问的文件或文件夹路径。", L"检查转录路径",
                MB_OK | MB_ICONWARNING);
            path_edit_.SetFocus();
            path_edit_.SetSel(0, -1);
            return TRUE;
        }

        bool recursive    = (recursive_cb_.GetCheck() == BST_CHECKED);
        bool split_long   = (split_cb_.GetCheck() == BST_CHECKED);
        bool force        = (force_cb_.GetCheck() == BST_CHECKED);
        bool hidden       = (hidden_cb_.GetCheck() == BST_CHECKED);
        bool start_server = (start_server_cb_.GetCheck() == BST_CHECKED);
        bool stop_server  = (stop_server_cb_.GetCheck() == BST_CHECKED);

        batch_stopping_ = false;
        progress_log_ = {};
        send_log_row_.reset();
        transcribe_log_row_.reset();
        ShowBatchCount({});
        batch_status_.SetWindowText(L"转录中");
        UpdateButtonStates(true);
        pApp->StartBatch(target, selected_model_id_, recursive, split_long, force,
                         hidden, start_server, stop_server);
        return TRUE;
    }
    case IDC_STOP:
        if (!batch_running_ || batch_stopping_) return TRUE;
        batch_stopping_ = true;
        stop_btn_.EnableWindow(FALSE);
        batch_status_.SetWindowText(L"正在停止");
        AppendLogLine("正在停止");
        if (auto* pApp = CapsWriterApp::GetInstance()) pApp->StopBatch();
        return TRUE;

    case IDC_SETTINGS_SAVE:
        SaveSettings();
        return TRUE;

    case IDC_SETTINGS_RELOAD:
        BeginConfigOperation(std::nullopt);
        return TRUE;

    case IDC_CLOSE_BEHAVIOR:
        if (HIWORD(wparam) == CBN_SELCHANGE) {
            const int choice = settings_cb_close_.GetCurSel();
            if (choice != CB_ERR && !WriteCloseChoice(static_cast<DWORD>(choice))) {
                settings_cb_close_.SetCurSel(CloseChoiceIndex(ReadCloseChoice()));
                ::MessageBoxW(GetHwnd(), L"未能保存关闭偏好。", L"CapsWriter", MB_OK | MB_ICONWARNING);
            }
        }
        return TRUE;

    case TrayMenu::kShowMain:
        tab_.SetCurSel(0);
        ApplyTabVisibility();
        ShowWindow(IsIconic() ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow();
        return TRUE;
    case TrayMenu::kAbout: {
        TASKDIALOGCONFIG dialog{};
        dialog.cbSize = sizeof(dialog);
        dialog.hwndParent = IsWindowVisible() ? GetHwnd() : nullptr;
        dialog.dwFlags = TDF_USE_HICON_MAIN | TDF_ALLOW_DIALOG_CANCELLATION;
        dialog.hMainIcon = LoadAppIcon(GetDpiForWindow(GetHwnd()), false);
        dialog.dwCommonButtons = TDCBF_CLOSE_BUTTON;
        dialog.pszWindowTitle = L"关于 CapsWriter";
        dialog.pszMainInstruction = L"CapsWriter " CAPSWRITER_VERSION_WSTRING;
        dialog.pszContent = L"离线批量转录音视频。实时听写由 Windows 版 CapsWriter 客户端提供。";
        TaskDialogIndirect(&dialog, nullptr, nullptr, nullptr);
        return TRUE;
    }
    case TrayMenu::kOpenLogs:
        if (auto* app = CapsWriterApp::GetInstance(); app && !app->OpenLogDir(GetHwnd())) {
            ::MessageBoxW(GetHwnd(), L"无法打开日志目录，请检查安装目录是否可写。",
                          L"CapsWriter", MB_OK | MB_ICONWARNING);
        }
        return TRUE;
    case TrayMenu::kOpenHotwords:
        if (auto* app = CapsWriterApp::GetInstance(); app && !app->OpenHotwordsFile(GetHwnd())) {
            ::MessageBoxW(GetHwnd(), L"无法打开安装目录中的 hot.txt，请检查文件和默认文本编辑器。",
                          L"CapsWriter", MB_OK | MB_ICONWARNING);
        }
        return TRUE;
    case TrayMenu::kAskOnClose:
        if (WriteCloseChoice(kAskOnClose)) settings_cb_close_.SetCurSel(kAskOnClose);
        else ::MessageBoxW(GetHwnd(), L"未能保存关闭偏好。", L"CapsWriter", MB_OK | MB_ICONWARNING);
        return TRUE;
    case TrayMenu::kQuit:
        if (!close_prompt_open_) CWnd::OnClose();
        return TRUE;
    }
    return CWnd::OnCommand(wparam, lparam);
}

// ---------------------------------------------------------------------------
// Configuration form.
// ---------------------------------------------------------------------------

void CMainFrame::BeginConfigOperation(std::optional<ConfigFields> edited) {
    auto* app = CapsWriterApp::GetInstance();
    if (!app || config_operation_.valid()) return;
    const auto& paths = app->paths();
    ConfigBridge bridge(paths.root_dir, paths.runtime_exe);
    config_requested_ = true;
    config_saving_ = edited.has_value();
    if (!SetTimer(kConfigTimerId, 75, nullptr)) {
        config_saving_ = false;
        settings_status_.SetWindowText(L"无法启动配置任务。请重试。");
        return;
    }
    try {
        config_operation_ = std::async(std::launch::async,
            [bridge = std::move(bridge), original = config_fields_, edited = std::move(edited)] {
                if (original && edited) return bridge.ApplyConfig(*original, *edited);
                return bridge.DumpConfig();
            });
    } catch (const std::system_error&) {
        KillTimer(kConfigTimerId);
        config_saving_ = false;
        settings_status_.SetWindowText(L"无法启动配置任务。请重试。");
        return;
    }
    settings_status_.SetWindowText(config_saving_ ? L"正在写入配置…" : L"正在读取配置…");
    UpdateConfigControls();
}

void CMainFrame::PollConfigOperation() {
    if (!config_operation_.valid() || config_operation_.wait_for(std::chrono::seconds(0))
                                      != std::future_status::ready) return;
    KillTimer(kConfigTimerId);
    const bool saved = config_saving_;
    config_saving_ = false;
    ConfigResult result;
    try {
        result = config_operation_.get();
    } catch (const std::exception&) {
        result.error = L"配置工具运行失败。请重试。";
    }
    if (!result.fields) {
        if (!saved) config_fields_.reset();
        settings_status_.SetWindowText(result.error.c_str());
        UpdateConfigControls();
        return;
    }

    const bool model_changed = config_fields_ && (config_fields_->model != result.fields->model ||
        config_fields_->qwen_gguf_variant != result.fields->qwen_gguf_variant);
    config_fields_ = std::move(result.fields);
    settings_edit_addr_.SetWindowText(config_fields_->address.c_str());
    settings_edit_port_.SetWindowText(config_fields_->port.c_str());
    settings_edit_threshold_.SetWindowText(config_fields_->threshold.c_str());
    settings_cb_model_.SetCurSel(0);
    if (model_changed) {
        model_cb_.SetCurSel(-1);
        selected_model_id_.clear();
        model_switch_pending_ = false;
    }
    if (saved) {
        if (auto* app = CapsWriterApp::GetInstance()) app->RefreshModels();
        SyncModelCombos();
        settings_status_.SetWindowText(L"配置已写入。连接与按键设置在客户端下次启动后生效。");
    } else {
        SyncSettingsModels();
        settings_status_.SetWindowText(L"连接与按键设置在客户端下次启动后生效。");
    }
    UpdateConfigControls();
}

void CMainFrame::UpdateConfigControls() {
    const bool editable = config_fields_.has_value() && !config_operation_.valid();
    settings_edit_addr_.EnableWindow(editable);
    settings_edit_port_.EnableWindow(editable);
    settings_edit_threshold_.EnableWindow(editable);
    settings_cb_model_.EnableWindow(editable && settings_model_ids_.size() > 1);
    settings_save_btn_.EnableWindow(editable && !batch_running_ && !warming_up_);
    settings_reload_btn_.EnableWindow(!config_operation_.valid());
    model_cb_.EnableWindow(!config_saving_);
    start_btn_.EnableWindow(!batch_running_ && !config_saving_ && !warming_up_);
}

void CMainFrame::SaveSettings() {
    if (!config_fields_ || config_operation_.valid() || batch_running_ || warming_up_) return;
    auto edited = *config_fields_;
    edited.address = settings_edit_addr_.GetWindowText().GetString();
    edited.port = settings_edit_port_.GetWindowText().GetString();
    edited.threshold = settings_edit_threshold_.GetWindowText().GetString();
    if (edited.address.empty() || edited.address.find_first_of(L" \t\r\n") != std::wstring::npos) {
        settings_status_.SetWindowText(L"请输入有效的服务端地址。");
        settings_edit_addr_.SetFocus();
        return;
    }

    auto ascii = [](std::wstring_view value) {
        std::string result;
        result.reserve(value.size());
        for (wchar_t ch : value) result.push_back(ch <= 0x7f ? static_cast<char>(ch) : '\0');
        return result;
    };
    const auto port = ascii(edited.port);
    unsigned int port_number = 0;
    const auto port_parse = std::from_chars(port.data(), port.data() + port.size(), port_number);
    if (port_parse.ec != std::errc{} || port_parse.ptr != port.data() + port.size()
        || port_number == 0 || port_number > 65535) {
        settings_status_.SetWindowText(L"端口必须在 1 到 65535 之间。");
        settings_edit_port_.SetFocus();
        return;
    }

    const auto threshold = ascii(edited.threshold);
    double seconds = 0;
    const auto threshold_parse = std::from_chars(threshold.data(), threshold.data() + threshold.size(), seconds);
    if (threshold_parse.ec != std::errc{} || threshold_parse.ptr != threshold.data() + threshold.size()
        || !std::isfinite(seconds) || seconds < 0) {
        settings_status_.SetWindowText(L"长按阈值必须为非负秒数，例如 0.3。");
        settings_edit_threshold_.SetFocus();
        return;
    }

    const int index = settings_cb_model_.GetCurSel();
    if (index > 0 && static_cast<size_t>(index) < settings_model_ids_.size()) {
        const auto& selected = settings_model_ids_[index];
        const auto separator = selected.find(L':');
        edited.model = selected.substr(0, separator);
        if (separator != std::wstring::npos)
            edited.qwen_gguf_variant = selected.substr(separator + 1);
    }
    BeginConfigOperation(std::move(edited));
}

void CMainFrame::SyncSettingsModels() {
    std::wstring selected;
    const int previous = settings_cb_model_.GetCurSel();
    if (previous > 0 && static_cast<size_t>(previous) < settings_model_ids_.size())
        selected = settings_model_ids_[previous];
    settings_cb_model_.ResetContent();
    settings_model_ids_.clear();
    if (!config_fields_) return;

    auto display = config_fields_->model;
    const auto& variant = config_fields_->qwen_gguf_variant;
    if (display == L"qwen_asr")
        display = variant == L"auto" ? L"Qwen3-ASR（自动选规格）" : L"Qwen3-ASR / " + variant;
    if (auto* app = CapsWriterApp::GetInstance()) {
        for (const auto& [id, label] : app->current_models) {
            if (id == config_fields_->model || (config_fields_->model == L"qwen_asr"
                && id == L"qwen_asr:" + variant)) {
                display = label;
                break;
            }
        }
    }
    settings_cb_model_.AddString((L"当前配置  ·  " + display).c_str());
    settings_model_ids_.emplace_back();
    int index = 0;
    if (auto* app = CapsWriterApp::GetInstance()) {
        const auto add_model = [&](const std::wstring& id, const std::wstring& label) {
            const int inserted = settings_cb_model_.AddString(label.c_str());
            if (inserted == CB_ERR || inserted == CB_ERRSPACE) return;
            settings_model_ids_.push_back(id);
            if (id == selected) index = inserted;
        };
        bool added_qwen_auto = false;
        for (const auto& [id, label] : app->current_models) {
            if (!added_qwen_auto && id.starts_with(L"qwen_asr:")) {
                add_model(L"qwen_asr:auto", L"Qwen3-ASR（自动选规格）");
                added_qwen_auto = true;
            }
            add_model(id, label);
        }
    }
    settings_cb_model_.SetCurSel(index);
    UpdateConfigControls();
}

// ---------------------------------------------------------------------------
// OnNotify — handles TCN_SELCHANGE (tab switch), etc.
// ---------------------------------------------------------------------------

LRESULT CMainFrame::OnNotify(WPARAM wparam, LPARAM lparam) {
    auto* pNMH = reinterpret_cast<NMHDR*>(lparam);
    if (pNMH && pNMH->code == TCN_SELCHANGE) {
        ApplyTabVisibility();
        if (tab_.GetCurSel() == 1 && !config_requested_) BeginConfigOperation(std::nullopt);
        ::InvalidateRect(GetHwnd(), nullptr, TRUE);
        return 1;  // handled
    }
    return CWnd::OnNotify(wparam, lparam);
}

// ---------------------------------------------------------------------------
// WndProc.
// ---------------------------------------------------------------------------

BOOL CMainFrame::PreTranslateMessage(MSG& msg) {
    if (msg.message != WM_KEYDOWN) return FALSE;
    if (msg.wParam == VK_TAB) return IsDialogMessage(msg);

    // Enter activates the focused push button. Edits and combo boxes keep
    // their native handling, including Enter used to confirm IME composition.
    if (msg.wParam == VK_RETURN && msg.hwnd != GetHwnd()) {
        const LRESULT code = ::SendMessageW(msg.hwnd, WM_GETDLGCODE, msg.wParam,
                                           reinterpret_cast<LPARAM>(&msg));
        if (code & (DLGC_DEFPUSHBUTTON | DLGC_UNDEFPUSHBUTTON)) {
            ::SendMessageW(msg.hwnd, BM_CLICK, 0, 0);
            return TRUE;
        }
    }
    return FALSE;
}

LRESULT CMainFrame::WndProc(UINT msg, WPARAM wparam, LPARAM lparam) {
    try {
        if (msg == WM_GETMINMAXINFO) {
            const UINT dpi = GetDpiForWindow(GetHwnd());
            RECT min_frame{0, 0, MulDiv(620, dpi, 96), MulDiv(455, dpi, 96)};
            AdjustWindowRectExForDpi(&min_frame, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
            auto* bounds = reinterpret_cast<MINMAXINFO*>(lparam);
            bounds->ptMinTrackSize = { min_frame.right - min_frame.left,
                                       min_frame.bottom - min_frame.top };
            return 0;
        }
        if (msg == WM_DPICHANGED) {
            const UINT dpi = LOWORD(wparam);
            const auto* suggested = reinterpret_cast<const RECT*>(lparam);
            UpdateFonts(dpi);
            SetWindowIcons(GetHwnd(), dpi);
            ::SetWindowPos(GetHwnd(), nullptr, suggested->left, suggested->top,
                suggested->right - suggested->left, suggested->bottom - suggested->top,
                SWP_NOACTIVATE | SWP_NOZORDER);
            DoLayout();
            return 0;
        }
        // 统一控件配色 — 灰底 + 深灰文字；状态灯单独着色。
        // （Win32++ 会先把 WM_CTLCOLOR* 反射给子控件、CStatic 不处理才回落默认，
        //  故在父窗口这里直接拦截，保证所有 STATIC/BUTTON 一次配齐。）
        if (msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLORBTN) {
            HDC hdc = reinterpret_cast<HDC>(wparam);
            HWND ctl = reinterpret_cast<HWND>(lparam);
            if (ctl == log_view_.GetHwnd()) {
                SetBkColor(hdc, ::GetSysColor(COLOR_WINDOW));
                SetTextColor(hdc, ::GetSysColor(COLOR_WINDOWTEXT));
                return reinterpret_cast<LRESULT>(::GetSysColorBrush(COLOR_WINDOW));
            }
            SetBkMode(hdc, TRANSPARENT);
            SetBkColor(hdc, kBgColor);
            if (ctl == lamp_static_.GetHwnd()) {
                COLORREF lamp_color = RGB(230, 180, 20);
                switch (lamp_) {
                case Lamp::Red:    lamp_color = RGB(220, 76, 76); break;
                case Lamp::Yellow: lamp_color = RGB(235, 180, 32); break;
                case Lamp::Green:  lamp_color = RGB(46, 170, 100); break;
                case Lamp::Stopped: lamp_color = RGB(128, 136, 148); break;
                }
                SetTextColor(hdc, lamp_color);
            } else {
                SetTextColor(hdc, kTextColor);
            }
            return reinterpret_cast<LRESULT>(UiBgBrush());
        }
        if (msg == WM_TIMER && wparam == kModelRefreshTimerId) {
            HandleModelRefreshTimer();
            return 0;
        }
        if (msg == WM_TIMER && wparam == kConfigTimerId) {
            PollConfigOperation();
            return 0;
        }
        if (msg == WM_TIMER && wparam == kLogProgressTimerId) {
            FlushLogProgress();
            return 0;
        }
        if (auto* pApp = CapsWriterApp::GetInstance()) {
            if (kTaskbarCreated && msg == kTaskbarCreated) {
                pApp->DetachTray();
                pApp->AttachTray(GetHwnd());
                if ((!pApp->tray() || !pApp->tray()->created()) && !IsWindowVisible()) {
                    ShowWindow(SW_SHOW);
                }
                return 0;
            }
            if (auto* tray = pApp->tray(); tray && msg == tray->callback_message()) {
                return HandleTrayMessage(wparam, lparam);
            }
        }
        if (msg >= CapsWriterApp::WM_APP_LOG &&
            msg <= CapsWriterApp::WM_APP_PREPARE_EXIT) {
            HandleAppMessage(msg, wparam, lparam);
            return 0;
        }
        return CWnd::WndProc(msg, wparam, lparam);
    } catch (...) {}
    return 0;
}

// ---------------------------------------------------------------------------
// Tray.
// ---------------------------------------------------------------------------

LRESULT CMainFrame::HandleTrayMessage(WPARAM, LPARAM lparam) {
    auto* app = CapsWriterApp::GetInstance();
    if (!app || !app->tray()) return 0;

    const bool modern = app->tray()->version_four();
    const UINT event = LOWORD(lparam);
    if (event == NIN_SELECT || event == NIN_KEYSELECT || (!modern && event == WM_LBUTTONUP)) {
        OnCommand(TrayMenu::kShowMain, 0);
    } else if ((modern && event == WM_CONTEXTMENU) || (!modern && event == WM_RBUTTONUP)) {
        ShowTrayMenu(app->tray()->MenuAnchor());
    }
    return 0;
}

void CMainFrame::ShowTrayMenu(POINT anchor) {
    if (close_prompt_open_) return;
    const int cmd = TrayMenu::Show(GetHwnd(), anchor, ReadCloseChoice().has_value());
    if (cmd) OnCommand(static_cast<WPARAM>(cmd), 0);
}

// ---------------------------------------------------------------------------
// App messages.
// ---------------------------------------------------------------------------

void CMainFrame::BeginModelWarmup() {
    auto* app = CapsWriterApp::GetInstance();
    if (!app || warming_up_ || batch_running_) return;
    if (app->default_model_id.empty()) {
        AppendLogLine("INFO 未找到本机模型，正在检查后台服务端");
    } else {
        AppendLogLine("INFO 正在后台准备转录服务");
    }
    warming_up_ = true;
    SetLamp(Lamp::Yellow);
    UpdateConfigControls();
    app->PrepareModel(app->default_model_id, false, !app->default_model_id.empty());
}

void CMainFrame::HandleAppMessage(UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
    case CapsWriterApp::WM_APP_PREPARE_EXIT:
        warming_up_ = false;
        if (!switching_model_id_.empty()) {
            const auto model = std::exchange(switching_model_id_, std::wstring{});
            const bool ready = lparam == 0;
            model_switch_failed_ = !ready && selected_model_id_ == model;
            // If the user returns to the model that just loaded, it is already ready.
            if (ready && selected_model_id_ == model) model_switch_pending_ = false;
            SetLamp(ready ? Lamp::Green : Lamp::Red, ready ? L"模型已就绪" : L"模型切换失败");
            AppendLogLine((ready ? "INFO 模型已就绪 " : "ERROR 模型切换失败 ") +
                          std::string(model.begin(), model.end()));
        } else {
            SetLamp(lparam == 0 ? Lamp::Green : Lamp::Red);
            if (lparam == 0) AppendLogLine("INFO 后台服务端已就绪");
            else if (lparam == 3) AppendLogLine("INFO 已跳过后台加载");
            else AppendLogLine("ERROR 默认模型加载失败，可查看日志后重试转录");
        }
        TryBeginModelSwitch();
        UpdateConfigControls();
        break;
    case CapsWriterApp::WM_APP_LOG: {
        std::unique_ptr<std::string> line(reinterpret_cast<std::string*>(wparam));
        if (!line) return;
        AppendLogLine(*line);
        break;
    }
    case CapsWriterApp::WM_APP_EXIT: {
        FlushLogProgress();
        UpdateButtonStates(false);
        batch_status_.SetWindowText(batch_exit_label(static_cast<int>(lparam), batch_stopping_));
        if (lamp_ == Lamp::Yellow) SetLamp(Lamp::Red);
        batch_stopping_ = false;
        TryBeginModelSwitch();
        break;
    }
    case CapsWriterApp::WM_APP_BATCH_STARTED: UpdateButtonStates(true); break;
    case CapsWriterApp::WM_APP_BATCH_DONE:   UpdateButtonStates(false); break;
    case CapsWriterApp::WM_APP_BATCH_FAILED: UpdateButtonStates(false); break;
    }
}

void CMainFrame::AppendLogLine(const std::string& line) {
    const auto plain = plain_log_line(line);
    if (plain.find_first_not_of(" \t\n") == std::string::npos) return;
    if (batch_running_) {
        if (const auto count = batch_count_from_log(plain)) {
            ShowBatchCount(*count);
            // A short file can emit only one update, at the same duration as the previous file.
            if (count->current > 0) progress_log_ = {};
        }
        if (plain.starts_with("服务端已在 ") || plain.starts_with("服务端已就绪 ")) {
            SetLamp(Lamp::Green);
            if (!batch_stopping_) batch_status_.SetWindowText(L"转录中");
        } else if (plain.find("正在重启服务端") != std::string::npos ||
                   plain.find("正在换成") != std::string::npos ||
                   plain.find("正在重启后再用") != std::string::npos) {
            SetLamp(Lamp::Yellow);
            if (!batch_stopping_) batch_status_.SetWindowText(L"正在换成所选模型");
        } else if (plain.starts_with("正在启动服务端，")) {
            SetLamp(Lamp::Yellow);
        } else if (plain.starts_with("服务端已停止 ")) {
            SetLamp(Lamp::Stopped);
        } else if (plain.starts_with("服务端 ") && plain.find("没开。") != std::string::npos) {
            SetLamp(Lamp::Red);
        }
    }
    const auto edit = progress_log_.Ingest(plain);
    if (edit.action == ProgressAction::Drop) return;
    const auto stamped = stamp_log_line(plain);

    // 后端（Python）输出为 UTF-8；Win32++ AtoW 按 ANSI(GBK) 转码会产生乱码。
    // 先按 UTF-8 严格解码，失败再回退 ANSI。
    std::wstring w;
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                stamped.data(), static_cast<int>(stamped.size()), nullptr, 0);
    if (n > 0) {
        w.resize(n);
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                            stamped.data(), static_cast<int>(stamped.size()), w.data(), n);
    } else {
        n = MultiByteToWideChar(CP_ACP, 0, stamped.data(), static_cast<int>(stamped.size()), nullptr, 0);
        if (n > 0) {
            w.resize(n);
            MultiByteToWideChar(CP_ACP, 0, stamped.data(), static_cast<int>(stamped.size()), w.data(), n);
        }
    }
    if (edit.kind && edit.action == ProgressAction::Replace) {
        const bool sending = *edit.kind == ProgressKind::Send;
        auto& pending = sending ? pending_send_log_ : pending_transcribe_log_;
        pending = std::move(w);
        // Keep only the newest value of each progress line when updates arrive in a burst.
        if (!log_progress_timer_) {
            log_progress_timer_ = SetTimer(kLogProgressTimerId, 250, nullptr) != 0;
            if (!log_progress_timer_) FlushLogProgress();
        }
        return;
    }
    FlushLogProgress();
    const auto row = log_view_.AppendLine(w, log_line_level(plain));
    if (edit.kind == ProgressKind::Send) send_log_row_ = row;
    if (edit.kind == ProgressKind::Transcribe) transcribe_log_row_ = row;
}

void CMainFrame::FlushLogProgress() {
    if (log_progress_timer_) {
        KillTimer(kLogProgressTimerId);
        log_progress_timer_ = false;
    }
    const auto update = [this](std::optional<size_t>& row, std::wstring& pending) {
        if (pending.empty()) return;
        if (!row || !log_view_.ReplaceLine(*row, pending)) row = log_view_.AppendLine(pending);
        pending.clear();
    };
    update(send_log_row_, pending_send_log_);
    update(transcribe_log_row_, pending_transcribe_log_);
}

void CMainFrame::ShowBatchCount(const BatchCount& count) {
    const std::wstring label = L"当前 " + std::to_wstring(count.current) +
        L" / 总计 " + std::to_wstring(count.total);
    header_text_.SetWindowText(label.c_str());
    progress_bar_.SetPos(count.ProgressBarPosition());
}

// ---------------------------------------------------------------------------
// Model combos sync.
// ---------------------------------------------------------------------------

void CMainFrame::HandleModelSelection() {
    const int index = model_cb_.GetCurSel();
    if (index < 0 || static_cast<size_t>(index) > combo_ids_.size()) return;
    auto model = index == 0 ? std::wstring{} : combo_ids_[index - 1];
    if (model == selected_model_id_ && !model_switch_failed_) return;

    selected_model_id_ = std::move(model);
    model_switch_failed_ = false;
    model_switch_pending_ = !selected_model_id_.empty();
    if (model_switch_pending_ && batch_running_) {
        AppendLogLine("INFO 当前任务结束后切换到所选模型");
    }
    TryBeginModelSwitch();
}

void CMainFrame::TryBeginModelSwitch() {
    auto* app = CapsWriterApp::GetInstance();
    if (!app || !model_switch_pending_ || warming_up_ || batch_running_ || config_saving_) return;

    model_switch_pending_ = false;
    switching_model_id_ = selected_model_id_;
    warming_up_ = true;
    SetLamp(Lamp::Yellow, L"正在切换模型…");
    AppendLogLine("INFO 正在后台切换到所选模型");
    UpdateConfigControls();
    app->PrepareModel(switching_model_id_, true, start_server_cb_.GetCheck() == BST_CHECKED);
}

void CMainFrame::SyncModelCombos() {
    auto* pApp = CapsWriterApp::GetInstance();
    if (!pApp) return;
    SyncSettingsModels();

    // 保留用户当前选择（按 id 匹配），刷新后尽量不跳变。
    combo_ids_.clear();
    model_cb_.ResetContent();
    model_cb_.AddString(L"自动（优先使用后台服务）");
    for (auto& m : pApp->current_models) {
        combo_ids_.push_back(m.first);
        model_cb_.AddString(m.second.c_str());
    }
    int idx = 0;
    for (size_t i = 0; i < combo_ids_.size(); ++i) {
        if (_wcsicmp(combo_ids_[i].c_str(), selected_model_id_.c_str()) == 0) {
            idx = static_cast<int>(i) + 1;
            break;
        }
    }

    model_cb_.SetCurSel(idx);
    if (idx == 0) {
        selected_model_id_.clear();
        model_switch_pending_ = false;
        model_switch_failed_ = false;
    }

    // ComboBox 状态变化后需主动重绘，否则可能没有视觉反馈。
    ::InvalidateRect(model_cb_.GetHwnd(), nullptr, TRUE);
    ::InvalidateRect(settings_cb_model_.GetHwnd(), nullptr, TRUE);
}

void CMainFrame::HandleModelRefreshTimer() {
    auto* pApp = CapsWriterApp::GetInstance();
    if (!pApp) return;

    auto before = pApp->current_models;  // (id, label) 快照
    pApp->RefreshModels();
    const auto& after = pApp->current_models;

    bool changed = (before.size() != after.size());
    if (!changed) {
        for (size_t i = 0; i < before.size(); ++i) {
            if (before[i].first != after[i].first || before[i].second != after[i].second) {
                changed = true; break;
            }
        }
    }
    if (changed) SyncModelCombos();
}

// ---------------------------------------------------------------------------
// Fonts.
// ---------------------------------------------------------------------------

void CMainFrame::UpdateFonts(UINT dpi) {
    const auto make = [dpi](int size, int weight) {
        return CreateFontW(-MulDiv(size, dpi, 96), 0, 0, 0, weight, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    };
    const HFONT old_font = font_;
    const HFONT old_bold = font_bold_;
    font_ = make(14, FW_NORMAL);
    font_bold_ = make(15, FW_SEMIBOLD);
    ApplyFonts();
    if (old_font) DeleteObject(old_font);
    if (old_bold) DeleteObject(old_bold);
}

void CMainFrame::ApplyFonts() {
    // 全部子控件统一切到 Segoe UI，立刻去掉 90 年代的 MS Shell Dlg 观感。
    Win32xx::CWnd* normal[] = {
        &tab_, &path_edit_, &browse_btn_, &model_label_, &model_refresh_btn_,
        &model_cb_, &log_label_, &log_level_cb_, &recursive_cb_, &force_cb_,
        &split_cb_, &hidden_cb_, &start_server_cb_, &stop_server_cb_,
        &start_btn_, &stop_btn_, &progress_bar_, &log_view_, &ready_text_,
        &settings_label_addr_, &settings_edit_addr_, &settings_label_port_,
        &settings_edit_port_, &settings_label_threshold_, &settings_edit_threshold_,
        &settings_label_model_, &settings_cb_model_, &settings_save_btn_,
        &settings_reload_btn_, &settings_status_,
        &settings_label_close_, &settings_cb_close_,
    };
    for (auto* c : normal) {
        if (c->GetHwnd()) c->SendMessage(WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    }
    Win32xx::CWnd* bold[] = { &header_text_, &batch_status_, &lamp_static_ };
    for (auto* c : bold) {
        if (c->GetHwnd()) c->SendMessage(WM_SETFONT, reinterpret_cast<WPARAM>(font_bold_), TRUE);
    }
}

// ---------------------------------------------------------------------------
// Button states.
// ---------------------------------------------------------------------------

void CMainFrame::UpdateButtonStates(bool running) {
    batch_running_ = running;
    stop_btn_.EnableWindow(running);
    UpdateConfigControls();
}
