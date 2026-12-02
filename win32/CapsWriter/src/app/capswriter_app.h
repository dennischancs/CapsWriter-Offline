#pragma once

// CapsWriterApp — UI-independent business logic layer.
// Owns: ProcessManager instances, ToolPaths, tray controller.
// The MainFrame owns all GUI controls and calls into this class for actions.

#include <windows.h>
#include <memory>
#include <string>
#include <vector>
#include <functional>

class TrayController;
class TrayMenu;
class ProcessManager;

// Resolved executable paths — auto-detected or user-specified via --root.
struct ToolPaths {
    std::wstring root_dir;          // Project root containing config files and models/
    std::wstring server_exe;        // Full path to start_server.exe, or "python.exe" + script
    std::wstring batch_exe;         // Full path to batch_transcribe.exe, or "python.exe" + script
    std::wstring config_exe;        // Full path to config_form.exe, or "python.exe"
    bool use_python_for_server = false;
    bool use_python_for_batch  = false;
    bool use_python_for_config = false;
};

// Lamp color state (for the colored CStatic indicator).
enum class Lamp { Red = 1, Yellow = 2, Green = 3 };

class CapsWriterApp {
public:
    CapsWriterApp();
    ~CapsWriterApp();

    // Initialize tray + process state — MainFrame calls these after Create().
    void AttachTray(HWND owner_hwnd);
    void DetachTray();

    // Resolve exe paths + refresh models on startup.
    void ResolveToolPaths();
    void RefreshModels();

    // Start / Stop batch transcription — called by MainFrame button handlers.
    void StartBatch(const std::wstring& target,
                    const std::string& model_id,
                    bool recursive, bool split_long, bool force,
                    bool hidden, bool start_server, bool stop_server);
    void StopBatch();

    // Port probe — non-blocking, runs on own thread.
    bool WaitForPort(uint16_t port, int timeout_ms = 180000);

    // Open helper (uses ShellExecuteW).
    void OpenLogDir() const;
    void OpenHotwordsFile() const;
    void OpenLicense() const;

    // Shutdown — called on app exit.
    void Shutdown();

    // Accessors.
    const ToolPaths& paths() const { return paths_; }
    TrayController* tray() { return tray_.get(); }
    ProcessManager* server_proc() { return server_proc_.get(); }
    ProcessManager* batch_proc() { return batch_proc_.get(); }

    // UI-independent message constants (duplicated from original, still used).
    static constexpr UINT WM_APP_LOG      = WM_USER + 200;
    static constexpr UINT WM_APP_EXIT     = WM_USER + 201;
    static constexpr UINT WM_APP_PROGRESS = WM_USER + 202;
    static constexpr UINT WM_APP_LAMP     = WM_USER + 203;
    static constexpr UINT WM_APP_HEADER   = WM_USER + 204;
    static constexpr UINT WM_APP_STATUS   = WM_USER + 205;
    static constexpr UINT WM_APP_REFRESH_MODELS = WM_USER + 206;
    static constexpr UINT WM_APP_OPEN_LICENSE   = WM_USER + 207;
    static constexpr UINT WM_APP_OPEN_LOG_DIR   = WM_USER + 208;
    static constexpr UINT WM_APP_OPEN_HOTWORDS  = WM_USER + 209;
    static constexpr UINT WM_APP_START_BATCH    = WM_USER + 210;
    static constexpr UINT WM_APP_STOP_BATCH     = WM_USER + 211;
    static constexpr UINT WM_APP_BATCH_STARTED  = WM_USER + 220;
    static constexpr UINT WM_APP_BATCH_DONE     = WM_USER + 221;
    static constexpr UINT WM_APP_BATCH_FAILED   = WM_USER + 222;

    // Lamp command helper.
    static Lamp IntToLamp(int v) {
        if (v == 1) return Lamp::Yellow;
        if (v == 2) return Lamp::Red;
        return Lamp::Green;
    }

    // PostMessage target HWND — MainFrame sets this after creation.
    void SetMsgTarget(HWND hwnd) { msg_target_ = hwnd; }

    // RefreshModels writes discovered models into this vector — MainFrame polls.
    std::vector<std::pair<std::wstring, std::wstring>> current_models;  // id, label

    // 默认模型 id：config_server.py 当前选择（qwen auto 按内存解析）→ 优先级第一项。
    std::wstring default_model_id;

    // Singleton accessor — CCapsWriterApp in main.cpp sets this at startup.
    static CapsWriterApp* GetInstance() { return s_instance; }
    static void SetInstance(CapsWriterApp* p) { s_instance = p; }

private:
    std::wstring ProjectRoot() const;
    static std::wstring ParseCommandLineRoot();
    ProcessManager* StartServerProcess();

    std::unique_ptr<TrayController> tray_;
    std::unique_ptr<ProcessManager> server_proc_;
    std::unique_ptr<ProcessManager> batch_proc_;
    ToolPaths paths_;
    HWND msg_target_ = nullptr;

    // Singleton pointer — static, not an instance member.
    inline static CapsWriterApp* s_instance = nullptr;
};
