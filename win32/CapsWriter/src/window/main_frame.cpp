// main_frame.cpp — native Win32++ main window with standard common controls.
// CRITICAL: OnCreate must call CWnd::OnCreate, NOT CFrame::OnCreate — CFrame needs
// .rc resources (icon, menu, accelerator) that we don't have. CWnd base is fine.

#include "window/main_frame.h"
#include "app/capswriter_app.h"
#include "tray/tray_controller.h"
#include "wxx_commondlg.h"
#include <unordered_map>
#include <regex>
#include <fstream>
#include <string>

// ---------------------------------------------------------------------------
// Constants.
// ---------------------------------------------------------------------------

static constexpr int ID_CAPSWITER_OPEN_LOG     = 1200;
static constexpr int ID_CAPSWITER_SHOW_WINDOW  = 1201;
static constexpr int ID_CAPSWITER_OPEN_HOTWORDS = 1202;
static constexpr int ID_CAPSWITER_EXIT          = 1203;

// ---------------------------------------------------------------------------
// Helpers — Create child controls with Win32++ CreateEx.
// ---------------------------------------------------------------------------

static HWND MakeChild(Win32xx::CWnd& wnd, LPCTSTR cls, LPCTSTR text,
    DWORD style, int x, int y, int w, int h, Win32xx::CWnd& parent, UINT id) {
    return wnd.CreateEx(0, cls, text, style, x, y, w, h,
        parent.GetHwnd(), reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)));
}

// ---------------------------------------------------------------------------
// CMainFrame construction.
// ---------------------------------------------------------------------------

CMainFrame::CMainFrame() {
    UseReBar(FALSE);
    UseToolBar(FALSE);
    UseMenuStatus(FALSE);
    UseIndicatorStatus(FALSE);
    UseStatusBar(FALSE);
    UseThemes(TRUE);
}

// ---------------------------------------------------------------------------
// OnCreate.
// ---------------------------------------------------------------------------

int CMainFrame::OnCreate(CREATESTRUCT& cs) {
    // IMPORTANT: call CWnd::OnCreate, NOT CFrame::OnCreate.
    int rc = CWnd::OnCreate(cs);
    if (rc == -1) return -1;

    SetWindowText(L"CapsWriter");

    CreateBatchPage();
    CreateSettingsPage();

    if (auto* pApp = CapsWriterApp::GetInstance()) {
        pApp->SetMsgTarget(GetHwnd());
        pApp->AttachTray(GetHwnd());
    }

    RefreshModelComboBox();
    header_text_.SetWindowText(L"待转录 0 个");
    SetLamp(Lamp::Yellow);

    DoLayout();
    return rc;
}

// ---------------------------------------------------------------------------
// CreateBatchPage — create all child controls.
// ---------------------------------------------------------------------------

void CMainFrame::CreateBatchPage() {
    // Tab — uses CreateEx with WC_TABCONTROLW class.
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
    MakeChild(model_refresh_btn_, L"BUTTON", L"刷新",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        0, 0, 0, 0, *this, IDC_REFRESH_MODEL);
    MakeChild(model_cb_, L"COMBOBOX", L"",
        WS_CHILD | WS_VISIBLE | WS_BORDER | CBS_DROPDOWNLIST,
        0, 0, 0, 0, *this, 0);
    MakeChild(log_level_cb_, L"COMBOBOX", L"",
        WS_CHILD | WS_VISIBLE | WS_BORDER | CBS_DROPDOWNLIST,
        0, 0, 0, 0, *this, 0);

    log_level_cb_.AddString(L"所有日志");
    log_level_cb_.AddString(L"INFO");
    log_level_cb_.AddString(L"WARNING");
    log_level_cb_.AddString(L"ERROR");
    log_level_cb_.SetCurSel(0);

    // Checkboxes (BS_AUTOCHECKBOX).
    MakeChild(recursive_cb_, L"BUTTON", L"递归搜索",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP,
        0, 0, 0, 0, *this, 0);
    recursive_cb_.SetCheck(BST_CHECKED);

    MakeChild(force_cb_, L"BUTTON", L"强制重新转录",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP,
        0, 0, 0, 0, *this, 0);

    MakeChild(split_cb_, L"BUTTON", L"长音频分段",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP,
        0, 0, 0, 0, *this, 0);
    split_cb_.SetCheck(BST_CHECKED);

    MakeChild(hidden_cb_, L"BUTTON", L"后台运行",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP,
        0, 0, 0, 0, *this, 0);

    MakeChild(start_server_cb_, L"BUTTON", L"自动启动服务端",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP,
        0, 0, 0, 0, *this, 0);
    start_server_cb_.SetCheck(BST_CHECKED);

    MakeChild(stop_server_cb_, L"BUTTON", L"完成后停止服务",
        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP,
        0, 0, 0, 0, *this, 0);

    // Start / stop buttons.
    MakeChild(start_btn_, L"BUTTON", L"开始转录",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP,
        0, 0, 0, 0, *this, IDC_START);
    MakeChild(stop_btn_, L"BUTTON", L"停止转录",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP,
        0, 0, 0, 0, *this, IDC_STOP);
    stop_btn_.EnableWindow(FALSE);

    // Header + lamp.
    MakeChild(header_text_, L"STATIC", L"待转录 0 个",
        WS_CHILD | WS_VISIBLE | SS_LEFT,
        0, 0, 0, 0, *this, 0);
    MakeChild(lamp_static_, L"STATIC", L"●",
        WS_CHILD | WS_VISIBLE | SS_LEFT,
        0, 0, 0, 0, *this, 0);

    // Progress bar (PROGRESS_CLASSW).
    MakeChild(progress_bar_, PROGRESS_CLASSW, L"",
        WS_CHILD | WS_VISIBLE | PBS_SMOOTH,
        0, 0, 0, 0, *this, 0);
    progress_bar_.SetRange(0, 1000);
    progress_bar_.SetPos(0);

    // Log list view.
    log_view_.CreateEx(0, WC_LISTVIEWW, L"",
        WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP |
        LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_NOCOLUMNHEADER,
        0, 0, 0, 0, *this, 0);
    log_view_.InsertColumn(0, L"日志", LVCFMT_LEFT, 800);
}

void CMainFrame::CreateSettingsPage() {
    MakeChild(settings_placeholder_, L"STATIC",
        L"设置页面 — 待完善\n\n(config_server.py addr / port / threshold)",
        WS_CHILD | WS_VISIBLE | SS_LEFT | SS_WORDELLIPSIS,
        0, 0, 0, 0, *this, 0);
}

// ---------------------------------------------------------------------------
// DoLayout.
// ---------------------------------------------------------------------------

void CMainFrame::DoLayout() {
    CRect client = GetClientRect();  // Win32++ returns CRect by value
    int W = client.Width();
    int H = client.Height();
    int tab_h = 32;
    tab_.MoveWindow(0, 0, W, tab_h);

    int page_top = tab_h;
    int y = page_top + kMargin;
    int row_h = 28;

    // Row 0.
    path_edit_.MoveWindow(kMargin, y, 480, row_h);
    browse_btn_.MoveWindow(kMargin + 490, y, 70, row_h);
    model_refresh_btn_.MoveWindow(kMargin + 570, y, 60, row_h);
    model_cb_.MoveWindow(kMargin + 640, y, 210, row_h + 4);
    log_level_cb_.MoveWindow(kMargin + 860, y, 200, row_h + 4);
    y += row_h + 12;

    // Row 1 — checkboxes.
    recursive_cb_.MoveWindow(kMargin, y, 140, 20);
    force_cb_.MoveWindow(kMargin + 150, y, 150, 20);
    split_cb_.MoveWindow(kMargin + 310, y, 120, 20);
    hidden_cb_.MoveWindow(kMargin + 440, y, 110, 20);
    start_server_cb_.MoveWindow(kMargin + 560, y, 160, 20);
    stop_server_cb_.MoveWindow(kMargin + 730, y, 150, 20);
    y += 28;

    // Row 2 — buttons + lamp + header + progress.
    start_btn_.MoveWindow(kMargin, y, 110, 32);
    stop_btn_.MoveWindow(kMargin + 120, y, 110, 32);
    lamp_static_.MoveWindow(kMargin + 240, y, 30, 32);
    header_text_.MoveWindow(kMargin + 275, y, 300, 32);
    progress_bar_.MoveWindow(kMargin + 590, y, W - kMargin - 590 - kMargin, 20);
    y += 40;

    // Log view — fills rest.
    log_view_.MoveWindow(kMargin, y, W - 2 * kMargin, H - y - kMargin);

    // Settings placeholder.
    settings_placeholder_.MoveWindow(kMargin, page_top + 20, W - 2 * kMargin, H - page_top - 40);

    // Tab page visibility.
    bool show_batch = (tab_.GetCurSel() == 0);
    UINT show = show_batch ? SW_SHOW : SW_HIDE;
    UINT hide = show_batch ? SW_HIDE : SW_SHOW;
    log_view_.ShowWindow(show);
    path_edit_.ShowWindow(show);
    browse_btn_.ShowWindow(show);
    model_cb_.ShowWindow(show);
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
    model_refresh_btn_.ShowWindow(show);
    settings_placeholder_.ShowWindow(hide);
}

// ---------------------------------------------------------------------------
// Lamp color.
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
// OnCommand.
// ---------------------------------------------------------------------------

BOOL CMainFrame::OnCommand(WPARAM wparam, LPARAM lparam) {
    UINT cmd = LOWORD(wparam);
    switch (cmd) {
    case IDC_BROWSE: {
        Win32xx::CFileDialog dlg(TRUE, L"", L"", OFN_FILEMUSTEXIST | OFN_HIDEREADONLY,
            L"All Files (*.*)|*.*||");
        if (dlg.DoModal(GetHwnd()) == IDOK)
            path_edit_.SetWindowText(dlg.GetPathName());
        return TRUE;
    }
    case IDC_REFRESH_MODEL:
        if (auto* pApp = CapsWriterApp::GetInstance()) pApp->RefreshModels();
        RefreshModelComboBox();
        return TRUE;
    case IDC_START: {
        auto* pApp = CapsWriterApp::GetInstance();
        if (!pApp) return TRUE;

        CStringW target_str = path_edit_.GetWindowText();
        std::wstring target = target_str.GetString();

        int sel = model_cb_.GetCurSel();
        std::string model_id;
        if (sel >= 0 && static_cast<size_t>(sel) < pApp->current_models.size()) {
            model_id = WtoA(pApp->current_models[sel].first.c_str()).c_str();
        }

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
    }
    return CWnd::OnCommand(wparam, lparam);
}

// ---------------------------------------------------------------------------
// OnMessageReflect — lamp WM_CTLCOLORSTATIC.
// ---------------------------------------------------------------------------

LRESULT CMainFrame::OnMessageReflect(UINT msg, WPARAM wparam, LPARAM lparam) {
    if (msg == WM_CTLCOLORSTATIC &&
        reinterpret_cast<HWND>(lparam) == lamp_static_.GetHwnd()) {
        HDC hdc = reinterpret_cast<HDC>(wparam);
        COLORREF color = RGB(200, 200, 200);
        switch (lamp_) {
        case Lamp::Red:    color = RGB(220, 60, 60); break;
        case Lamp::Yellow: color = RGB(230, 180, 20); break;
        case Lamp::Green:  color = RGB(60, 180, 80); break;
        }
        SetTextColor(hdc, color);
        SetBkMode(hdc, TRANSPARENT);
        static HBRUSH brush = CreateSolidBrush(color);
        return reinterpret_cast<LRESULT>(brush);
    }
    return CWnd::OnMessageReflect(msg, wparam, lparam);
}

// ---------------------------------------------------------------------------
// WndProc.
// ---------------------------------------------------------------------------

LRESULT CMainFrame::WndProc(UINT msg, WPARAM wparam, LPARAM lparam) {
    try {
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
        return CFrame::WndProc(msg, wparam, lparam);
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
    menu.AppendMenu(MF_STRING, ID_CAPSWITER_SHOW_WINDOW, L"显示主窗口");
    menu.AppendMenu(MF_SEPARATOR);
    menu.AppendMenu(MF_STRING, ID_CAPSWITER_OPEN_LOG, L"打开日志目录");
    menu.AppendMenu(MF_STRING, ID_CAPSWITER_OPEN_HOTWORDS, L"打开热词文件");
    menu.AppendMenu(MF_SEPARATOR);
    menu.AppendMenu(MF_STRING, ID_CAPSWITER_EXIT, L"退出");

    SetForegroundWindow();
    int cmd = menu.TrackPopupMenu(TPM_RETURNCMD | TPM_LEFTALIGN, pt.x, pt.y, GetHwnd());
    if (cmd == ID_CAPSWITER_SHOW_WINDOW) { ShowWindow(SW_SHOW); SetForegroundWindow(); }
    else if (cmd == ID_CAPSWITER_EXIT) { SendMessage(WM_CLOSE); }
}

// ---------------------------------------------------------------------------
// App messages.
// ---------------------------------------------------------------------------

void CMainFrame::HandleAppMessage(UINT msg, WPARAM wparam, LPARAM) {
    switch (msg) {
    case CapsWriterApp::WM_APP_LOG: {
        auto* line = reinterpret_cast<std::string*>(wparam);
        if (!line) return;
        AppendLogLine(*line);
        UpdateProgressFromLog(*line);
        delete line;
        break;
    }
    case CapsWriterApp::WM_APP_BATCH_STARTED: UpdateButtonStates(true); SetLamp(Lamp::Green); break;
    case CapsWriterApp::WM_APP_BATCH_DONE:   UpdateButtonStates(false); break;
    case CapsWriterApp::WM_APP_BATCH_FAILED: UpdateButtonStates(false); SetLamp(Lamp::Red); break;
    }
}

void CMainFrame::AppendLogLine(const std::string& line) {
    Win32xx::AtoW wconv(line.c_str());
    std::wstring w = wconv.c_str();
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
        wchar_t buf[128];
        swprintf_s(buf, L"当前 0 / 总计 %d", batch_total_);
        header_text_.SetWindowText(buf);
    }
    if (std::regex_search(line, m, kProgress)) {
        batch_current_ = std::stoi(m[1].str());
        batch_total_ = std::stoi(m[2].str());
        if (batch_total_ > 0) progress_bar_.SetPos(batch_current_ * 1000 / batch_total_);
        wchar_t buf[128];
        swprintf_s(buf, L"当前 %d / 总计 %d", batch_current_, batch_total_);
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
// RefreshModelComboBox.
// ---------------------------------------------------------------------------

void CMainFrame::RefreshModelComboBox() {
    model_cb_.ResetContent();
    current_model_index_ = 0;
    auto* pApp = CapsWriterApp::GetInstance();
    if (!pApp) return;
    for (auto& m : pApp->current_models) {
        model_cb_.AddString(m.second.c_str());
    }
    if (!pApp->current_models.empty()) model_cb_.SetCurSel(0);
}

// ---------------------------------------------------------------------------
// Button states.
// ---------------------------------------------------------------------------

void CMainFrame::UpdateButtonStates(bool running) {
    start_btn_.EnableWindow(!running);
    stop_btn_.EnableWindow(running);
}

// ---------------------------------------------------------------------------
// OnClose.
// ---------------------------------------------------------------------------

void CMainFrame::OnClose() {
    if (auto* pApp = CapsWriterApp::GetInstance()) pApp->DetachTray();
    CWnd::OnClose();
}
