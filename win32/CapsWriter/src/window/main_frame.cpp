// main_frame.cpp — native Win32++ main window with standard common controls.
// Uses CWnd (not CFrame) to avoid CFrame's hard dependency on .rc resources
// that cause 0xC000041D on startup when resources are missing.

#include "window/main_frame.h"
#include "app/capswriter_app.h"
#include "tray/tray_controller.h"
#include "wxx_commondlg.h"
#include <unordered_map>
#include <regex>
#include <fstream>
#include <string>
#include <tuple>

// Tray menu command IDs — no conflict with resource.h (120-122).
static constexpr int TRY_OPEN_LOG     = 2000;
static constexpr int TRY_SHOW_WINDOW  = 2001;
static constexpr int TRY_OPEN_HOTWORDS = 2002;
static constexpr int TRY_EXIT          = 2003;

// ---------------------------------------------------------------------------
// Helpers.
// ---------------------------------------------------------------------------

// 现代视觉常量 — 柔和浅灰背景 + 深灰文字，避免原生纯白的生硬感。
namespace {
constexpr COLORREF kBgColor   = RGB(247, 248, 250);
constexpr COLORREF kTextColor = RGB(52, 56, 64);
HBRUSH UiBgBrush() {
    static HBRUSH s_brush = CreateSolidBrush(kBgColor);
    return s_brush;
}
}

static HWND MakeChild(Win32xx::CWnd& wnd, LPCTSTR cls, LPCTSTR text,
    DWORD style, int x, int y, int w, int h, Win32xx::CWnd& parent, UINT id) {
    return wnd.CreateEx(0, cls, text, style, x, y, w, h,
        parent.GetHwnd(), reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)));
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
    wc.hIcon         = LoadIconW(nullptr, IDI_APPLICATION);  // OnCreate replaces with real icon
}

void CMainFrame::PreCreate(CREATESTRUCT& cs) {
    cs.style = WS_OVERLAPPEDWINDOW;
    cs.cx = 960;
    cs.cy = 680;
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

    // Load icon — try bundled icon.ico, fallback to resource, fallback to system.
    wchar_t exe_path[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
    std::wstring icon_path = exe_path;
    size_t slash = icon_path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) icon_path.resize(slash);
    icon_path += L"\\assets\\icon.ico";

    HICON hIcon = nullptr;
    DWORD fa = GetFileAttributesW(icon_path.c_str());
    if (fa != INVALID_FILE_ATTRIBUTES) {
        hIcon = static_cast<HICON>(LoadImageW(nullptr, icon_path.c_str(),
            IMAGE_ICON, 0, 0, LR_DEFAULTSIZE | LR_LOADFROMFILE));
    }
    if (!hIcon) hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    if (hIcon) {
        SetClassLongPtr(GCLP_HICONSM, reinterpret_cast<LONG_PTR>(hIcon));
        SetClassLongPtr(GCLP_HICON,   reinterpret_cast<LONG_PTR>(hIcon));
    }

    CreateBatchPage();
    CreateSettingsPage();

    // 现代字体 — Segoe UI 替代系统默认 MS Shell Dlg，观感立刻现代化。
    // -13px ≈ 10pt；标题/状态灯用 -15px 半粗体。
    font_ = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    font_bold_ = CreateFontW(-15, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    ApplyFonts();

    if (auto* pApp = CapsWriterApp::GetInstance()) {
        pApp->SetMsgTarget(GetHwnd());
        pApp->AttachTray(GetHwnd());
    }

    SyncModelCombos();
    header_text_.SetWindowText(L"待转录 0 个");
    SetLamp(Lamp::Yellow);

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
        WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
        0, 0, 0, 0, *this, 0);

    TCITEMW tie = {};
    tie.mask = TCIF_TEXT;
    wchar_t tab0[] = L"批量转录"; tie.pszText = tab0;
    tab_.InsertItem(0, &tie);
    wchar_t tab1[] = L"设置"; tie.pszText = tab1;
    tab_.InsertItem(1, &tie);

    // Row 0.
    MakeChild(path_edit_, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL,
        0, 0, 0, 0, *this, 0);
    MakeChild(browse_btn_, L"BUTTON", L"打开",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        0, 0, 0, 0, *this, IDC_BROWSE);
    MakeChild(model_label_, L"STATIC", L"模型",
        WS_CHILD | WS_VISIBLE | SS_LEFT, 0, 0, 0, 0, *this, 0);
    MakeChild(model_refresh_btn_, L"BUTTON", L"刷新",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        0, 0, 0, 0, *this, IDC_REFRESH_MODEL);
    MakeChild(model_cb_, L"COMBOBOX", L"",
        WS_CHILD | WS_VISIBLE | WS_BORDER | CBS_DROPDOWNLIST,
        0, 0, 0, 0, *this, 0);
    MakeChild(log_label_, L"STATIC", L"日志",
        WS_CHILD | WS_VISIBLE | SS_LEFT, 0, 0, 0, 0, *this, 0);
    MakeChild(log_level_cb_, L"COMBOBOX", L"",
        WS_CHILD | WS_VISIBLE | WS_BORDER | CBS_DROPDOWNLIST,
        0, 0, 0, 0, *this, 0);
    log_level_cb_.AddString(L"所有日志");
    log_level_cb_.AddString(L"INFO");
    log_level_cb_.AddString(L"WARNING");
    log_level_cb_.AddString(L"ERROR");
    log_level_cb_.SetCurSel(0);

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

    // Start / stop buttons.
    MakeChild(start_btn_, L"BUTTON", L"开始转录",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP, 0,0,0,0,*this,IDC_START);
    MakeChild(stop_btn_, L"BUTTON", L"停止转录",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP, 0,0,0,0,*this,IDC_STOP);
    stop_btn_.EnableWindow(FALSE);

    // Header + lamp.
    MakeChild(header_text_, L"STATIC", L"待转录 0 个",
        WS_CHILD | WS_VISIBLE | SS_LEFT, 0,0,0,0,*this,0);
    MakeChild(lamp_static_, L"STATIC", L"●",
        WS_CHILD | WS_VISIBLE | SS_LEFT, 0,0,0,0,*this,0);

    // Progress bar.
    MakeChild(progress_bar_, PROGRESS_CLASSW, L"",
        WS_CHILD | WS_VISIBLE | PBS_SMOOTH, 0,0,0,0,*this,0);
    progress_bar_.SetRange(0, 1000);
    progress_bar_.SetPos(0);

    // Log list view — single column width is flexible (auto-sized in DoLayout).
    log_view_.CreateEx(0, WC_LISTVIEWW, L"",
        WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOCOLUMNHEADER,
        0, 0, 0, 0, *this, 0);
    log_view_.InsertColumn(0, L"日志", LVCFMT_LEFT, -2);  // -2 = fill available width
}

// ---------------------------------------------------------------------------
// CreateSettingsPage — simple form (address, port, threshold, model select).
// ---------------------------------------------------------------------------

void CMainFrame::CreateSettingsPage() {
    MakeChild(settings_label_addr_, L"STATIC", L"服务端地址：",
        WS_CHILD | SS_LEFT, 0, 0, 0, 0, *this, 0);
    MakeChild(settings_edit_addr_, L"EDIT", L"",
        WS_CHILD | WS_BORDER | ES_AUTOHSCROLL, 0,0,0,0,*this,0);
    settings_edit_addr_.SetWindowText(L"127.0.0.1");

    MakeChild(settings_label_port_, L"STATIC", L"端口：",
        WS_CHILD | SS_LEFT, 0,0,0,0,*this,0);
    MakeChild(settings_edit_port_, L"EDIT", L"",
        WS_CHILD | WS_BORDER | ES_AUTOHSCROLL | ES_NUMBER, 0,0,0,0,*this,0);
    settings_edit_port_.SetWindowText(L"6016");

    MakeChild(settings_label_threshold_, L"STATIC", L"音量阈值：",
        WS_CHILD | SS_LEFT, 0,0,0,0,*this,0);
    MakeChild(settings_edit_threshold_, L"EDIT", L"",
        WS_CHILD | WS_BORDER | ES_AUTOHSCROLL, 0,0,0,0,*this,0);
    settings_edit_threshold_.SetWindowText(L"0.3");

    MakeChild(settings_label_model_, L"STATIC", L"默认模型：",
        WS_CHILD | SS_LEFT, 0,0,0,0,*this,0);
    MakeChild(settings_cb_model_, L"COMBOBOX", L"",
        WS_CHILD | WS_BORDER | CBS_DROPDOWNLIST, 0,0,0,0,*this,0);

    MakeChild(settings_save_btn_, L"BUTTON", L"写入配置",
        WS_CHILD | BS_PUSHBUTTON, 0,0,0,0,*this,IDC_SETTINGS_SAVE);

    // Initially hidden — DoLayout controls visibility via Tab selection.
}

// ---------------------------------------------------------------------------
// DoLayout — 现代留白布局：大边距、分行分组、充足行高。
// ---------------------------------------------------------------------------

void CMainFrame::DoLayout() {
    CRect client = GetClientRect();
    int W = client.Width();
    int H = client.Height();

    // Tab strip at top.
    int tab_h = 36;
    tab_.MoveWindow(0, 0, W, tab_h);

    int page_top = tab_h;
    int y = page_top + 24;

    // ---- Batch page ----
    // Row A — 目标路径 + 打开（右侧对齐）。
    const int btn_w = 92, row_h = 34;
    int browse_x = W - kMargin - btn_w;
    path_edit_.MoveWindow(kMargin, y, std::max(120, browse_x - kMargin - 12), row_h);
    browse_btn_.MoveWindow(browse_x, y, btn_w, row_h);
    y += row_h + 18;

    // Row B — 选项复选框（等分六列，行高加大到 30）。
    int per_cb = (W - 2 * kMargin) / 6;
    recursive_cb_.MoveWindow(kMargin + 0 * per_cb, y, per_cb, 30);
    force_cb_.MoveWindow(kMargin + 1 * per_cb, y, per_cb, 30);
    split_cb_.MoveWindow(kMargin + 2 * per_cb, y, per_cb, 30);
    hidden_cb_.MoveWindow(kMargin + 3 * per_cb, y, per_cb, 30);
    start_server_cb_.MoveWindow(kMargin + 4 * per_cb, y, per_cb, 30);
    stop_server_cb_.MoveWindow(kMargin + 5 * per_cb, y, per_cb, 30);
    y += 30 + 18;

    // Row C — 模型（左）+ 日志级别（右）。带小标签，语义更清晰。
    int label_w = 46;
    model_label_.MoveWindow(kMargin, y + 6, label_w, 24);
    model_cb_.MoveWindow(kMargin + label_w + 6, y, 240, 34);
    model_refresh_btn_.MoveWindow(kMargin + label_w + 6 + 252, y, 76, 34);
    int log_cb_w = 150;
    int log_cb_x = W - kMargin - log_cb_w;
    log_label_.MoveWindow(log_cb_x - label_w - 6, y + 6, label_w, 24);
    log_level_cb_.MoveWindow(log_cb_x, y, log_cb_w, 34);
    y += 34 + 22;

    // Row D — 操作区：开始/停止 + 状态灯 + 标题 + 进度条。
    start_btn_.MoveWindow(kMargin, y, 140, 40);
    stop_btn_.MoveWindow(kMargin + 152, y, 140, 40);
    int lamp_x = kMargin + 152 + 140 + 18;
    lamp_static_.MoveWindow(lamp_x, y + 8, 36, 26);
    int header_x = lamp_x + 50;
    header_text_.MoveWindow(header_x, y + 8, 230, 26);
    int progress_x = header_x + 242;
    int progress_w = W - kMargin - progress_x;
    if (progress_w > 60) progress_bar_.MoveWindow(progress_x, y + 10, progress_w, 24);
    else header_text_.MoveWindow(header_x, y + 8, std::max(80, W - kMargin - header_x), 26);
    y += 40 + 20;

    // 日志视图 — 占满剩余空间。
    int log_h = H - y - kMargin;
    if (log_h < 60) log_h = 60;
    log_view_.MoveWindow(kMargin, y, std::max(200, W - 2 * kMargin), log_h);
    log_view_.SetColumnWidth(0, std::max(180, W - 2 * kMargin - 24));

    // ---- Settings page ----
    int label_sw = 120, field_sw = 300, gap_y = 56;
    int sy = page_top + 32;
    auto settings_row = [&](Win32xx::CStatic& label, Win32xx::CWnd& field, int field_h) {
        label.MoveWindow(kMargin, sy + 4, label_sw, 26);
        field.MoveWindow(kMargin + label_sw + 12, sy, field_sw, field_h);
        sy += gap_y;
    };
    settings_row(settings_label_addr_, settings_edit_addr_, 30);
    settings_row(settings_label_port_, settings_edit_port_, 30);
    settings_row(settings_label_threshold_, settings_edit_threshold_, 30);
    settings_label_model_.MoveWindow(kMargin, sy + 4, label_sw, 26);
    settings_cb_model_.MoveWindow(kMargin + label_sw + 12, sy, field_sw, 34);
    sy += gap_y + 8;
    settings_save_btn_.MoveWindow(kMargin + label_sw + 12, sy, 140, 40);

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
    header_text_.ShowWindow(show);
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
}

// ---------------------------------------------------------------------------
// Lamp.
// ---------------------------------------------------------------------------

void CMainFrame::SetLamp(Lamp color) {
    lamp_ = color;
    ::InvalidateRect(lamp_static_.GetHwnd(), nullptr, TRUE);
}

// ---------------------------------------------------------------------------
// OnSize.
// ---------------------------------------------------------------------------

LRESULT CMainFrame::OnSize(UINT msg, WPARAM wparam, LPARAM lparam) {
    LRESULT r = CWnd::OnSize(msg, wparam, lparam);
    DoLayout();
    return r;
}

// ---------------------------------------------------------------------------
// OnClose / OnDestroy.
// ---------------------------------------------------------------------------

void CMainFrame::OnClose() {
    if (auto* pApp = CapsWriterApp::GetInstance()) pApp->DetachTray();
    CWnd::OnClose();
}

void CMainFrame::OnDestroy() {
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
    case IDC_BROWSE: {
        Win32xx::CFileDialog dlg(TRUE, L"", L"", OFN_FILEMUSTEXIST | OFN_HIDEREADONLY, L"All Files (*.*)|*.*||");
        if (dlg.DoModal(GetHwnd()) == IDOK) path_edit_.SetWindowText(dlg.GetPathName());
        return TRUE;
    }
    case IDC_REFRESH_MODEL:
        if (auto* pApp = CapsWriterApp::GetInstance()) pApp->RefreshModels();
        SyncModelCombos();
        return TRUE;

    case IDC_START: {
        auto* pApp = CapsWriterApp::GetInstance();
        if (!pApp) return TRUE;
        CStringW target_str = path_edit_.GetWindowText();
        std::wstring target = target_str.GetString();

        // 以当前下拉框选中项为准（combo_ids_ 与下拉框内容一一对应）。
        int sel = model_cb_.GetCurSel();
        std::wstring model_w;
        if (sel >= 0 && static_cast<size_t>(sel) < combo_ids_.size())
            model_w = combo_ids_[sel];
        selected_model_id_ = model_w;
        std::string model_id(model_w.begin(), model_w.end());  // 模型 ID 均为 ASCII

        bool recursive    = (recursive_cb_.GetCheck() == BST_CHECKED);
        bool split_long   = (split_cb_.GetCheck() == BST_CHECKED);
        bool force        = (force_cb_.GetCheck() == BST_CHECKED);
        bool hidden       = (hidden_cb_.GetCheck() == BST_CHECKED);
        bool start_server = (start_server_cb_.GetCheck() == BST_CHECKED);
        bool stop_server  = (stop_server_cb_.GetCheck() == BST_CHECKED);

        pApp->StartBatch(target, model_id, recursive, split_long, force,
                         hidden, start_server, stop_server);
        UpdateButtonStates(true);
        return TRUE;
    }
    case IDC_STOP:
        if (auto* pApp = CapsWriterApp::GetInstance()) pApp->StopBatch();
        UpdateButtonStates(false);
        return TRUE;

    case IDC_SETTINGS_SAVE:
        // Settings save — read values from form, write via ConfigBridge (future).
        ::MessageBoxW(nullptr, L"写入配置 (ConfigBridge 待实现)", L"设置", MB_OK);
        return TRUE;

    case TRY_SHOW_WINDOW:   ShowWindow(SW_SHOW); SetForegroundWindow(); return TRUE;
    case TRY_EXIT:          Close(); return TRUE;
    case TRY_OPEN_LOG:      if (auto* p = CapsWriterApp::GetInstance()) p->OpenLogDir(); return TRUE;
    case TRY_OPEN_HOTWORDS: if (auto* p = CapsWriterApp::GetInstance()) p->OpenHotwordsFile(); return TRUE;
    }
    return CWnd::OnCommand(wparam, lparam);
}

// ---------------------------------------------------------------------------
// OnNotify — handles TCN_SELCHANGE (tab switch), etc.
// ---------------------------------------------------------------------------

LRESULT CMainFrame::OnNotify(WPARAM wparam, LPARAM lparam) {
    auto* pNMH = reinterpret_cast<NMHDR*>(lparam);
    if (pNMH && pNMH->code == TCN_SELCHANGE) {
        ApplyTabVisibility();
        ::InvalidateRect(GetHwnd(), nullptr, TRUE);
        return 1;  // handled
    }
    return CWnd::OnNotify(wparam, lparam);
}

// ---------------------------------------------------------------------------
// WndProc.
// ---------------------------------------------------------------------------

LRESULT CMainFrame::WndProc(UINT msg, WPARAM wparam, LPARAM lparam) {
    try {
        // 统一控件配色 — 灰底 + 深灰文字；状态灯单独着色。
        // （Win32++ 会先把 WM_CTLCOLOR* 反射给子控件、CStatic 不处理才回落默认，
        //  故在父窗口这里直接拦截，保证所有 STATIC/BUTTON 一次配齐。）
        if (msg == WM_CTLCOLORSTATIC || msg == WM_CTLCOLORBTN) {
            HDC hdc = reinterpret_cast<HDC>(wparam);
            HWND ctl = reinterpret_cast<HWND>(lparam);
            SetBkMode(hdc, TRANSPARENT);
            SetBkColor(hdc, kBgColor);
            if (ctl == lamp_static_.GetHwnd()) {
                COLORREF lamp_color = RGB(230, 180, 20);
                switch (lamp_) {
                case Lamp::Red:    lamp_color = RGB(220, 76, 76); break;
                case Lamp::Yellow: lamp_color = RGB(235, 180, 32); break;
                case Lamp::Green:  lamp_color = RGB(46, 170, 100); break;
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
        if (auto* pApp = CapsWriterApp::GetInstance()) {
            if (auto* tray = pApp->tray(); tray && msg == tray->callback_message()) {
                return HandleTrayMessage(wparam, lparam);
            }
        }
        if (msg >= CapsWriterApp::WM_APP_LOG &&
            msg <= CapsWriterApp::WM_APP_BATCH_FAILED) {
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
    UINT ev = LOWORD(lparam);
    if (ev == WM_LBUTTONDBLCLK) {
        if (IsWindowVisible()) ShowWindow(SW_HIDE);
        else { ShowWindow(SW_SHOW); SetForegroundWindow(); }
    } else if (ev == WM_RBUTTONUP) {
        ShowTrayMenu();
    }
    return 0;
}

void CMainFrame::ShowTrayMenu() {
    POINT pt; GetCursorPos(&pt);
    Win32xx::CMenu menu;
    menu.CreatePopupMenu();
    menu.AppendMenu(MF_STRING, TRY_SHOW_WINDOW, L"显示主窗口");
    menu.AppendMenu(MF_SEPARATOR);
    menu.AppendMenu(MF_STRING, TRY_OPEN_LOG, L"打开日志目录");
    menu.AppendMenu(MF_STRING, TRY_OPEN_HOTWORDS, L"打开热词文件");
    menu.AppendMenu(MF_SEPARATOR);
    menu.AppendMenu(MF_STRING, TRY_EXIT, L"退出");
    SetForegroundWindow();
    int cmd = menu.TrackPopupMenu(TPM_RETURNCMD | TPM_LEFTALIGN, pt.x, pt.y, GetHwnd());
    if (cmd == TRY_SHOW_WINDOW) { ShowWindow(SW_SHOW); SetForegroundWindow(); }
    else if (cmd == TRY_EXIT) { Close(); }
}

// ---------------------------------------------------------------------------
// App messages.
// ---------------------------------------------------------------------------

void CMainFrame::HandleAppMessage(UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
    case CapsWriterApp::WM_APP_LOG: {
        auto* line = reinterpret_cast<std::string*>(wparam);
        if (!line) return;
        AppendLogLine(*line);
        UpdateProgressFromLog(*line);
        delete line;
        break;
    }
    case CapsWriterApp::WM_APP_LAMP: {
        // CapsWriterApp 的约定：1=红, 2=黄, 3=绿（见 StartBatch 内 POST_MSG）。
        int v = static_cast<int>(wparam);
        if (v == 1)      SetLamp(Lamp::Red);
        else if (v == 2) SetLamp(Lamp::Yellow);
        else             SetLamp(Lamp::Green);
        break;
    }
    case CapsWriterApp::WM_APP_START_BATCH: {
        // 服务端端口就绪后，从等待线程转回 UI 线程启动批量转录。
        using BatchParams = std::tuple<std::wstring, std::string, bool, bool, bool, bool, bool, bool>;
        auto* t = reinterpret_cast<BatchParams*>(lparam);
        if (t) {
            auto* pApp = CapsWriterApp::GetInstance();
            if (pApp) pApp->StartBatch(std::get<0>(*t), std::get<1>(*t),
                                       std::get<2>(*t), std::get<3>(*t),
                                       std::get<4>(*t), std::get<5>(*t),
                                       std::get<6>(*t), std::get<7>(*t));
            delete t;
        }
        break;
    }
    case CapsWriterApp::WM_APP_EXIT: {
        // wparam: 0 = 服务端进程退出, 1 = 批量转录进程退出。
        if (wparam == 1) { UpdateButtonStates(false); SetLamp(Lamp::Green); }
        else             { SetLamp(Lamp::Yellow); }
        break;
    }
    case CapsWriterApp::WM_APP_BATCH_STARTED: UpdateButtonStates(true); SetLamp(Lamp::Green); break;
    case CapsWriterApp::WM_APP_BATCH_DONE:   UpdateButtonStates(false); break;
    case CapsWriterApp::WM_APP_BATCH_FAILED: UpdateButtonStates(false); SetLamp(Lamp::Red); break;
    }
}

void CMainFrame::AppendLogLine(const std::string& line) {
    // 后端（Python）输出为 UTF-8；Win32++ AtoW 按 ANSI(GBK) 转码会产生乱码。
    // 先按 UTF-8 严格解码，失败再回退 ANSI。
    std::wstring w;
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                line.data(), static_cast<int>(line.size()), nullptr, 0);
    if (n > 0) {
        w.resize(n);
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                            line.data(), static_cast<int>(line.size()), w.data(), n);
    } else {
        n = MultiByteToWideChar(CP_ACP, 0, line.data(), static_cast<int>(line.size()), nullptr, 0);
        if (n > 0) {
            w.resize(n);
            MultiByteToWideChar(CP_ACP, 0, line.data(), static_cast<int>(line.size()), w.data(), n);
        }
    }
    int idx = log_view_.GetItemCount();
    log_view_.InsertItem(idx, w.c_str());
    log_view_.EnsureVisible(idx, FALSE);
}

void CMainFrame::UpdateProgressFromLog(const std::string& line) {
    static const std::regex kBatchTotal(R"(待转录\s*(\d+)\s*个)");
    static const std::regex kProgress  (R"(\[(\d+)\s*/\s*(\d+)\])");
    static const std::regex kSend      (R"(发送进度[:：]\s*(\d+)\s*/\s*(\d+))");
    static const std::regex kTranscribe(R"(转录进度[:：]\s*(\d+)\s*/\s*(\d+))");

    std::smatch m;
    if (std::regex_search(line, m, kBatchTotal)) {
        batch_total_ = std::stoi(m[1].str());
        batch_current_ = 0;
        progress_bar_.SetPos(0);
        wchar_t buf[128]; swprintf_s(buf, L"当前 0 / 总计 %d", batch_total_);
        header_text_.SetWindowText(buf);
    }
    if (std::regex_search(line, m, kProgress)) {
        batch_current_ = std::stoi(m[1].str());
        batch_total_ = std::stoi(m[2].str());
        if (batch_total_ > 0) progress_bar_.SetPos(batch_current_ * 1000 / batch_total_);
        wchar_t buf[128]; swprintf_s(buf, L"当前 %d / 总计 %d", batch_current_, batch_total_);
        header_text_.SetWindowText(buf);
    }
    if (std::regex_search(line, m, kSend)) {
        int cur = std::stoi(m[1].str()), tot = std::stoi(m[2].str());
        if (tot > 0) progress_bar_.SetPos(cur * 1000 / tot);
    }
    if (std::regex_search(line, m, kTranscribe)) {
        int cur = std::stoi(m[1].str()), tot = std::stoi(m[2].str());
        if (tot > 0) progress_bar_.SetPos(cur * 1000 / tot);
    }
}

// ---------------------------------------------------------------------------
// Model combos sync.
// ---------------------------------------------------------------------------

void CMainFrame::SyncModelCombos() {
    auto* pApp = CapsWriterApp::GetInstance();
    if (!pApp) return;

    // 保留用户当前选择（按 id 匹配），刷新后尽量不跳变。
    int sel = model_cb_.GetCurSel();
    std::wstring keep = selected_model_id_;
    if (sel >= 0 && static_cast<size_t>(sel) < combo_ids_.size())
        keep = combo_ids_[sel];

    combo_ids_.clear();
    model_cb_.ResetContent();
    settings_cb_model_.ResetContent();
    for (auto& m : pApp->current_models) {
        combo_ids_.push_back(m.first);
        model_cb_.AddString(m.second.c_str());
        settings_cb_model_.AddString(m.second.c_str());
    }
    if (combo_ids_.empty()) {
        selected_model_id_.clear();
        return;
    }

    // 期望选择：用户原选择 → 应用默认模型（config 当前项，qwen auto 按内存解析，
    // 否则取优先级排序后的第一项）→ 优先级第一项。
    std::wstring want = keep;
    if (want.empty()) want = pApp->default_model_id;
    if (want.empty()) want = combo_ids_.front();

    int idx = -1;
    for (size_t i = 0; i < combo_ids_.size(); ++i) {
        if (_wcsicmp(combo_ids_[i].c_str(), want.c_str()) == 0) { idx = static_cast<int>(i); break; }
    }
    if (idx < 0) idx = 0;  // 原选择已不存在 → 默认/优先级第一项

    model_cb_.SetCurSel(idx);
    settings_cb_model_.SetCurSel(idx);
    selected_model_id_ = combo_ids_[idx];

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

void CMainFrame::ApplyFonts() {
    // 全部子控件统一切到 Segoe UI，立刻去掉 90 年代的 MS Shell Dlg 观感。
    Win32xx::CWnd* normal[] = {
        &tab_, &path_edit_, &browse_btn_, &model_label_, &model_refresh_btn_,
        &model_cb_, &log_label_, &log_level_cb_, &recursive_cb_, &force_cb_,
        &split_cb_, &hidden_cb_, &start_server_cb_, &stop_server_cb_,
        &start_btn_, &stop_btn_, &progress_bar_, &log_view_,
        &settings_label_addr_, &settings_edit_addr_, &settings_label_port_,
        &settings_edit_port_, &settings_label_threshold_, &settings_edit_threshold_,
        &settings_label_model_, &settings_cb_model_, &settings_save_btn_,
    };
    for (auto* c : normal) {
        if (c->GetHwnd()) c->SendMessage(WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    }
    Win32xx::CWnd* bold[] = { &header_text_, &lamp_static_ };
    for (auto* c : bold) {
        if (c->GetHwnd()) c->SendMessage(WM_SETFONT, reinterpret_cast<WPARAM>(font_bold_), TRUE);
    }
}

// ---------------------------------------------------------------------------
// Button states.
// ---------------------------------------------------------------------------

void CMainFrame::UpdateButtonStates(bool running) {
    start_btn_.EnableWindow(!running);
    stop_btn_.EnableWindow(running);
}
