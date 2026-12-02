#pragma once

// MainFrame — top-level CWnd with native Win32++ common controls.
// Uses CWnd (not CFrame) to avoid CFrame's hard dependency on .rc resources
// (icon, menu, accelerator) that cause 0xC000041D on startup.

#include "wxx_setup.h"
#include "wxx_wincore.h"
#include "wxx_stdcontrols.h"   // CButton, CEdit, CStatic
#include "wxx_controls.h"      // CComboBox, CProgressBar
#include "wxx_tab.h"           // CTab
#include "window/log_view.h"

// Need Lamp enum and message constants from capswriter_app.h.
#include "app/capswriter_app.h"
#include "config/config_bridge.h"
#include "shellcore/progress.h"

#include <future>

// Icon resource ID — matches resource.rc.
#include "resource.h"

// ---------------------------------------------------------------------------
// CPlainTab — CTab used as a bare tab strip (no AddTabPage view pages).
//
// CRITICAL: CTab::OnTCNSelChange does `m_allTabPageInfo[page]` — an OOB access
// on an empty vector — because we manage page visibility ourselves instead of
// calling AddTabPage. Win32++ reflects WM_NOTIFY to the child BEFORE the
// parent's OnNotify, so overriding OnNotify in CMainFrame cannot prevent the
// crash. Neutralizing reflection here is the only reliable fix.
// ---------------------------------------------------------------------------
class CPlainTab : public Win32xx::CTab {
public:
    virtual LRESULT OnNotifyReflect(WPARAM, LPARAM) override { return 0; }
};

class CPathEdit : public Win32xx::CEdit {
    LRESULT WndProc(UINT msg, WPARAM wparam, LPARAM lparam) override;
};

// ---------------------------------------------------------------------------
// CMainFrame — inherits CWnd, NOT CFrame.
// ---------------------------------------------------------------------------
class CMainFrame : public Win32xx::CWnd {
public:
    CMainFrame();
    virtual ~CMainFrame() override = default;

    // Win32++ overrides — CWnd base.
    virtual int OnCreate(CREATESTRUCT& cs) override;
    virtual void OnClose() override;
    virtual void OnDestroy() override;
    virtual BOOL OnCommand(WPARAM wparam, LPARAM lparam) override;
    virtual LRESULT OnNotify(WPARAM wparam, LPARAM lparam) override;
    virtual LRESULT OnSize(UINT msg, WPARAM wparam, LPARAM lparam) override;
    virtual BOOL PreTranslateMessage(MSG& msg) override;
    virtual LRESULT WndProc(UINT msg, WPARAM wparam, LPARAM lparam) override;

    // Window class registration + CREATESTRUCT customization.
    virtual void PreRegisterClass(WNDCLASS& wc) override;
    virtual void PreCreate(CREATESTRUCT& cs) override;

    // Lamp color set from UI thread.
    void SetLamp(Lamp color, const wchar_t* status = nullptr);
    void BeginModelWarmup();

private:
    // Layout helpers.
    void CreateBatchPage();
    void CreateSettingsPage();
    void DoLayout();
    void UpdateFonts(UINT dpi);
    void ApplyTabVisibility();  // Called on TCN_SELCHANGE + DoLayout.
    void ApplyFonts();          // Segoe UI 统一应用到所有子控件。

    // Message handlers.
    LRESULT HandleTrayMessage(WPARAM wparam, LPARAM lparam);
    void HandleAppMessage(UINT msg, WPARAM wparam, LPARAM lparam);
    void AppendLogLine(const std::string& line);
    void FlushLogProgress();
    void ShowBatchCount(const BatchCount& count);
    void SyncModelCombos();          // Rebuild model + settings combos from app state.
    void HandleModelSelection();
    void TryBeginModelSwitch();
    void HandleModelRefreshTimer();  // WM_TIMER: rescan models, sync UI when changed.
    void UpdateButtonStates(bool running);
    void BeginConfigOperation(std::optional<ConfigFields> edited);
    void PollConfigOperation();
    void UpdateConfigControls();
    void SaveSettings();
    void SyncSettingsModels();

    // Tray menu popup.
    void ShowTrayMenu(POINT anchor);

    // Lamp state.
    Lamp lamp_ = Lamp::Red;

    // 现代视觉 — Segoe UI 字体（OnCreate 创建，OnDestroy 释放）。
    HFONT font_ = nullptr;        // 常规 10pt
    HFONT font_bold_ = nullptr;   // 半粗体，用于状态标题和状态灯

    // ---- Native Win32++ controls (all owned by MainFrame) ----
    CPlainTab              tab_;
    CPathEdit              path_edit_;
    Win32xx::CButton       browse_btn_;
    Win32xx::CStatic       model_label_;
    Win32xx::CButton       model_refresh_btn_;
    Win32xx::CComboBox     model_cb_;
    Win32xx::CStatic       log_label_;
    Win32xx::CComboBox     log_level_cb_;
    Win32xx::CButton       recursive_cb_;
    Win32xx::CButton       force_cb_;
    Win32xx::CButton       split_cb_;
    Win32xx::CButton       hidden_cb_;
    Win32xx::CButton       start_server_cb_;
    Win32xx::CButton       stop_server_cb_;
    Win32xx::CButton       start_btn_;
    Win32xx::CButton       stop_btn_;
    Win32xx::CProgressBar  progress_bar_;
    Win32xx::CStatic       header_text_;
    Win32xx::CStatic       batch_status_;
    Win32xx::CStatic       lamp_static_;
    Win32xx::CStatic       ready_text_;
    CLogView               log_view_;

    // Settings page controls — row of label + edit pairs.
    Win32xx::CStatic       settings_label_addr_;
    Win32xx::CEdit         settings_edit_addr_;
    Win32xx::CStatic       settings_label_port_;
    Win32xx::CEdit         settings_edit_port_;
    Win32xx::CStatic       settings_label_threshold_;
    Win32xx::CEdit         settings_edit_threshold_;
    Win32xx::CStatic       settings_label_model_;
    Win32xx::CComboBox     settings_cb_model_;
    Win32xx::CButton       settings_save_btn_;
    Win32xx::CButton       settings_reload_btn_;
    Win32xx::CStatic       settings_status_;
    Win32xx::CStatic       settings_label_close_;
    Win32xx::CComboBox     settings_cb_close_;
    bool close_prompt_open_ = false;
    bool config_requested_ = false;
    bool config_saving_ = false;
    bool warming_up_ = false;
    bool batch_running_ = false;
    std::optional<ConfigFields> config_fields_;
    std::future<ConfigResult> config_operation_;
    std::vector<std::wstring> settings_model_ids_;

    // Row layout constants.
    static constexpr int kMargin = 24;  // 现代留白边距

    // Command IDs for buttons.
    static constexpr int IDC_BROWSE        = 1001;
    static constexpr int IDC_REFRESH_MODEL = 1002;
    static constexpr int IDC_START         = 1003;
    static constexpr int IDC_STOP          = 1004;
    static constexpr int IDC_SETTINGS_SAVE = 1005;
    static constexpr int IDC_MODEL         = 1006;
    static constexpr int IDC_CLOSE_BEHAVIOR = 1007;
    static constexpr int IDC_SETTINGS_RELOAD = 1008;
    static constexpr int IDC_LOG_LEVEL     = 1009;

    // Model state.
    std::vector<std::wstring> combo_ids_;   // Model ids parallel to model_cb_ items.
    std::wstring selected_model_id_;       // Id of the combo selection (ASCII).
    std::wstring switching_model_id_;
    bool model_switch_pending_ = false;
    bool model_switch_failed_ = false;
    ProgressLog progress_log_;
    std::optional<size_t> send_log_row_;
    std::optional<size_t> transcribe_log_row_;
    std::wstring pending_send_log_;
    std::wstring pending_transcribe_log_;
    bool log_progress_timer_ = false;
    bool batch_stopping_ = false;

    // Auto model-refresh timer (rescans models/ every few seconds).
    static constexpr UINT_PTR kModelRefreshTimerId = 1;
    static constexpr UINT     kModelRefreshIntervalMs = 5000;
    static constexpr UINT_PTR kConfigTimerId = 2;
    static constexpr UINT_PTR kLogProgressTimerId = 3;
};
