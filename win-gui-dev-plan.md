# CapsWriter Windows 原生 GUI 开发计划

> **更新日期**：2026-12-03
> **当前架构**：Win32++ 框架 + Windows 标准 Common Controls（零自绘）
> **验收状态**：Windows GUI v2.9 候选包已完成本机验证。第九节记录了候选版验收结果和剩余实机点验项目。

---

## 〇、技术选型说明

| 项目 | 方案 | 原因 |
|---|---|---|
| UI 框架 | **Win32++** (DavidNash2024/Win32xx) | C++ 头文件库，直接封装 CreateWindowExW，**所有控件都是系统原生 Common Controls**，无自绘 |
| 业务层 | 纯 C++20 函数库（shellcore + process_manager） | 无 UI 绑定，Swift ShellCore 逐行翻译 |
| 进程管理 | CreateProcessW + 匿名管道 + CreateToolhelp32Snapshot | Windows 原生 API |
| 托盘 | Shell_NotifyIconW + TrackPopupMenuW | Windows 原生 API |
| 配置桥接 | 内置运行组件执行 `config dump` 或 `config apply` | stdin/stdout JSON |
| Windows 发布 | 一个 `CapsWriter.exe`，首次运行将内置 Python 组件解包到用户缓存 | 继续使用原版 `start_server.exe`、配置、模型和同目录 `FFmpeg.exe` |

**为什么放弃 Direct2D 自绘**：
- 自绘控件开发量大（10 个控件都要手写 Draw、Layout、Hit-test、Scroll）
- DPI 处理复杂（每个坐标都要 DIP ↔ 物理像素换算）
- 用户明确说 **"不要自己绘，使用最原生的 UI 开源项目"**
- Win32++ 直接用系统 WC_TABCONTROLW / WC_LISTVIEWW / PROGRESS_CLASSW 等原生控件，零自绘

---

## 一、macOS Swift UI 架构（移植蓝图）

### 1.1 项目结构

```
macos/CapsWriterShell/
├── Package.swift                        ← Swift Package Manager 配置
├── Sources/
│   ├── CapsWriterCore/                  ← 纯函数库（无 UI，可独立测试）
│   │   └── ShellCore.swift              ← 839 行，工具函数全集
│   └── CapsWriter/                      ← 可执行目标
│       ├── main.swift                   ← AppDelegate + NSStatusItem + NSWindow
│       ├── BatchModel.swift             ← ObservableObject，进程/日志状态机
│       ├── BatchWindowView.swift        ← SwiftUI 批量转录窗口视图
│       ├── SettingsPage.swift           ← SwiftUI 设置页面视图
│       ├── ConfigStore.swift            ← Process() 调 config_form.py
│       ├── DictationController.swift    ← AVFoundation 采集 + WebSocket 发送
│       └── Permissions.swift            ← 麦克风/辅助功能/输入监控状态
└── Tests/
    └── CapsWriterCoreTests/
        └── ShellCoreTests.swift         ← ShellCore 单元测试
```

### 1.2 AppDelegate 生命周期（main.swift）

```
applicationDidFinishLaunching
  ├── BatchModel()                      ← 根目录探测 + 模型列表刷新
  ├── ConfigStore(root, python)          ← 读写 config_client.py / config_server.py
  ├── DictationController()              ← 麦克风 + WebSocket 听写
  ├── buildStatusItem()                  ← NSStatusBar + NSMenu
  ├── buildMainMenu()                    ← NSApp.mainMenu (CapsWriter / 编辑)
  ├── buildWindow()                      ← NSWindow 860×620 + NSHostingController(RootView)
  │   └── window.delegate = self         ← windowShouldClose 弹关闭对话框
  ├── model.beginPrepare()               ← 自动准备服务端（端口探测 + start_server）
  ├── Permissions.promptAll()            ← 首次弹权限提示
  └── dictation.startMonitoring()        ← 监听 CapsLock 按下
```

### 1.3 SwiftUI 视图树

```
NSWindow (860×620, min 760×520, titled/closable/miniaturizable/resizable)
└── RootView (TabView)
    ├── Tab 0: 批量转录
    │   └── BatchWindowView
    │       ├── 地址输入 (TextField + Browse Button → NSOpenPanel)
    │       ├── 参数区 (GroupBox "参数")
    │       │   ├── ☑ 包含子文件夹 (recursive)
    │       │   ├── ☑ 长文件先切开 (splitLong)
    │       │   ├── ☐ 已有字幕也重做 (force)
    │       │   ├── ☐ 输出隐藏字幕 (hidden)
    │       │   ├── ☐ 启动时准备服务端 (startServer)
    │       │   └── ☐ 结束时停掉后台服务 (stopServer)
    │       ├── 模型 + 日志级别行
    │       │   ├── Picker (model) → modelCatalog.filter { installed }
    │       │   ├── Button (刷新) → model.refreshModels()
    │       │   └── Picker (logLevel) → ["DEBUG", "INFO", "WARNING", "ERROR"]
    │       ├── 控制 + 进度行
    │       │   ├── Button (开始转录) → model.start()
    │       │   ├── Button (停止转录) → model.stop()
    │       │   ├── ProgressView → progressValue
    │       │   └── Text (status) → "空闲"/"转录中"/"正在停止"/"完成"
    │       ├── 信号灯 + 准备状态行
    │       │   ├── Circle fill lamp (.red/.yellow/.green)
    │       │   └── Text readyText → "还没准备好"/"正在准备"/"Ready"
    │       └── 滚动日志区
    │           └── TerminalLogView → model.logSink 实时推送
    │
    └── Tab 1: 设置
        └── SettingsPage (Form)
            ├── Tab 0: Client 设置页
            │   ├── addr TextField → "127.0.0.1"
            │   ├── port TextField → "6016"
            │   ├── threshold TextField → "0.3"
            │   ├── ...
            │   └── Button (写入配置)
            └── ...
```

### 1.4 系统托盘（main.swift）

```
NSStatusItem (squareLength, 模板图像 "Cw")
├── 左键  → showWindow()
├── 右键  → 弹出菜单
└── 菜单内容 (menuWillOpen 动态生成)
    ├── 显示批量转录    → showWindow()
    ├── 关于 CapsWriter  → showAbout()
    ├──────────────────────
    ├── 听写：按住右 Option  (只读)
    ├── 麦克风：已允许/未允许  (只读)
    ├── 辅助功能：已允许/未允许 (只读)
    ├── 输入监控：已允许/未允许 (只读)
    ├──────────────────────
    ├── 打开日志目录    → NSWorkspace.open()
    ├── 打开热词文件    → NSWorkspace.open()
    ├── 下次关闭再询问   → Toggle，enabled = readChoice() != nil
    ├──────────────────────
    └── 退出            → model.stop() + NSApp.terminate()
```

---

## 二、SwiftUI → Win32 C++ 类映射

| Swift 模块 | C++ 对应 (win32/CapsWriter/) | 实现方式 |
|---|---|---|
| `CapsWriterMain main.swift` | `WinMain → CCapsWriterWinApp` | Win32++ CWinApp 入口 |
| `AppDelegate` | `CCapsWriterWinApp::InitInstance()` | 创建 CMainFrame + 启动循环 |
| `BatchModel` (Observable) | `CapsWriterApp` | 进程管理、端口探测、状态机 |
| `BatchWindowView` (SwiftUI) | `CMainFrame` 里的 Batch 页 | **全部 Win32++ 原生控件**（CEdit/CButton/CComboBox/CProgressBar/CListView） |
| `SettingsPage` (SwiftUI) | `CMainFrame` 里的 Settings 页 | Win32++ 原生表单，配置通过 ConfigBridge 读写 |
| `ConfigStore` | `ConfigBridge` | CreateProcessW 调 config_form dump/apply |
| `DictationController` | **不动** | Python 端已有 |
| `CapsWriterCore/ShellCore` | `shellcore/*` | 22 个纯函数 |
| `TerminalLogView` | `CListView (report view)` | 原生 ListView 控件，WM_APP_LOG 驱动 |
| `AppDelegate 托盘` | `TrayController` | Shell_NotifyIconW + TrackPopupMenuEx |
| `NSWindow 关闭逻辑` | `CMainFrame::OnClose()` | 原生 Task Dialog，支持托盘、退出、取消及记住选择 |

---

## 三、BatchModel 状态机（必须精确移植）

### 3.1 准备服务端流程（beginPrepare → launchPrepare → finishPrepare）

```
Window 启动
  └─ beginPrepare()
       ├── probePort (is_port_open 400ms timeout)
       │   └── 端口已开？
       │       ├── YES → loadedServerModel = stamped or "unknown"
       │       └── NO  → launchPrepare()
       │
       └── launchPrepare()
            ├── 内置运行组件：batch --install-root <安装目录> --prepare
            ├── 匿名管道 Redirected stdout → ReadFile 异步线程
            │   └── WM_APP_LOG → MainFrame::HandleAppMessage
            │        ├── plain_log_line() → 去 ANSI 转义码
            │        ├── stamp_line_now() → 加 ISO8601 时间戳
            │        ├── log_line_visible() → 按 logLevel 过滤
            │        └── update_batch_count() → 正则抓进度
            └── 进程退出 → prepare_succeeded()
                 ├── YES → lamp=.green, readyText="Ready"
                 └── NO  → lamp=.red, readyText="还没准备好"
```

### 3.2 批量转录流程（start → launchBatch → finishBatch）

```
用户点"开始转录"
  └─ CapsWriterApp::StartBatch()
       ├── 参数校验（target 非空 + model 有效）
       ├── serverMustRestart？ (loadedServerModel != selected)
       │   └── YES → stopBackground → probePort 循环 40×0.5s (20s) → launchBatch
       │
       └── ProcessManager::Start(batchArguments(...))
            ├── busy = true, 发 WM_APP_BATCH_STARTED
           ├── CreateProcessW (CapsWriterRuntime.exe batch --install-root <安装目录>, args)
            ├── 同上异步管道读 stdout
            └── 进程退出 → WM_APP_BATCH_DONE / WM_APP_BATCH_FAILED
```

### 3.3 停止流程（stop → GenerateConsoleCtrlEvent → CreateToolhelp32Snapshot 兜底）

```
用户点"停止"
  └─ CapsWriterApp::StopBatch() → ProcessManager::Stop()
       ├── GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, pid)  ← 优雅信号
       ├── WaitForSingleObject(hProcess, timeout_ms)
       │   └── 自然退出？(WAIT_OBJECT_0) → return
       │
       └── 超时 → 强制杀进程树
            ├── CreateToolhelp32Snapshot + Process32First/Next
            │   → 递归收集所有 descendant PIDs
            ├── 过滤：跳过 exe name 含 "start_server" 的进程
            ├── TerminateProcess(child, 1) × N
            └── TerminateProcess(root, 1)  ← 最后杀 batch 本身
```

**对应 Swift ShellCore**：`transcriptionStopPids()` + `keepsServerProcess()`

### 3.4 模型切换流程（beginModelSwitch → probePort 循环）

```
用户选新模型点"开始转录"
  └── beginModelSwitch()
       ├── ProcessManager::Start(batch_transcribe --stop-background)
       ├── probePort 循环 (最多 40 次 × 0.5s = 20s)
       │   └── 端口关了 → launchBatch()
       └── 超时 → "服务端还在用原来的模型"
```

---

## 四、Python CLI 完整签名

以下示例保留源码及 macOS CLI 签名。Windows 发布版通过内置组件承载相同 CLI，并把 `FFmpeg.exe` 的路径固定到原安装目录。

### 4.1 prepare

```python
# Swift ShellCore.prepareLaunch()
python -c "import batch_transcribe as b; print(b.prepare_server(start=True, timeout=180))"
# 或 bundled:
./batch_transcribe --prepare [--no-start-server]
```
**成功标志**：stdout 最后一行 `hasPrefix("ready ")`

### 4.2 batch

```bash
python batch_transcribe.py <target> \
    --model <sensevoice|qwen_asr:1.7b|fun_asr_nano|...> \
    [--no-recursive] [--no-long-fallback] [--force] [--hidden] \
    [--no-start-server] [--stop-server]
# 或 bundled:
./batch_transcribe <target> --model <id> ...
```

### 4.3 stop

```bash
./batch_transcribe --stop-background
python -c "import batch_transcribe as b; b.stop_background_servers(...)"
```

### 4.4 config_form

```bash
python -m core.tools.config_form dump   → stdout JSON
python -m core.tools.config_form apply < JSONstdin
```

### 4.5 输出日志协议

```
原始 stdout 行
  → plain_log_line()    去 ANSI 转义 / \r / \x08
  → stamp_line_now()    加 ISO8601 时间戳
  → log_line_visible()   按 logLevel 过滤
  → update_batch_count() 正则抓 "待转录 N 个" / "[i/t]" / "发送进度: N/T" / "转录进度: N/T"
  → WM_APP_LOG → MainFrame::UpdateProgressFromLog()
      ├── 匹配到 "待转录 N 个" → 更新 header_text
      ├── 匹配到 "[i/t]" → SetPos(i*1000/t)
      ├── 匹配到 "发送/转录进度" → SetPos(cur*1000/tot)
      └── AppendLogLine → CListView::InsertItem
```

---

## 五、ShellCore 22 函数 Swift → C++ 翻译清单

### 5.1 实现位置

全部在 `src/shellcore/` 下：
- `shellcore.{h,cpp}` — 工具函数（1-17）
- `progress.{h,cpp}` — 进度解析（4, 5）

### 5.2 函数列表

| # | Swift 函数 | C++ 函数 | 状态 |
|---|---|---|---|
| 1 | `tcpPortOpen` | `is_port_open()` | ✅ |
| 2 | `prepareSucceeded` | `prepare_succeeded()` | ✅ |
| 3 | `plainLogLine` | `plain_log_line()` | ✅ |
| 4 | `ProgressLog::edit` | `ProgressLog::edit()` | ✅ |
| 5 | `updateBatchCount` | `update_batch_count()` | ✅ |
| 6 | `logShouldFollow` | `log_should_follow()` | ✅ |
| 7 | `installedModelChoices` | `installed_model_choices()` | ✅ 跨布局兼容 |
| 8 | `readModelChoice` | `read_model_choice()` | ✅ |
| 9 | `writeModelChoice` | `write_model_choice()` | ✅ |
| 10 | `resolveClose` | `CMainFrame::OnClose()`，设置可改回每次询问 | 已实现 |
| 11 | `stampLine` | `stamp_line_now()` | ✅ |
| 12 | `logLineVisible` | `log_line_visible()` | ✅ |
| 13 | `stripTrailingPunctuation` | `strip_trailing_punctuation()` | ✅ |
| 14 | `batchArguments` | 内联到 CapsWriterApp | ✅ |
| 15 | `serverMustRestart` | 内联到 CapsWriterApp | ✅ |
| 16 | `findRepositoryRoot` | `find_repository_root()` | ✅ |
| 17 | `resolvePython` | `resolve_python()` | ✅ |
| 18 | `parseProcessRows` | — (Windows 不用 ps，用 Toolhelp32) | N/A |
| 19 | `transcriptionStopPids` | `collect_descendant_pids()` (Toolhelp32) | ✅ |
| 20 | `keepsServerProcess` | `is_start_server()` (exe name match) | ✅ |
| 21 | `portWait` | 内联 | ✅ |
| 22-23 | 听写相关 | **不动** Python 端 | — |

### 5.3 模型扫描（Windows 原生，无 MLX）

Windows 版根据 `config_server.py` 的模型路径检查所需的非空 ONNX / GGUF 文件，只列出本地可用的模型。列表保留 SenseVoice Small → Fun-ASR Nano → Qwen3-ASR → Paraformer 的顺序。Qwen 可在 Windows 下选择 1.7B 6bit、1.7B 4bit 或 0.6B MXFP4，SenseVoice 和 Fun-ASR 也识别旧安装的单层解压目录。模型路径可以使用字面量、标准 `Path` 拼接和已知字段引用。

自动模式先复用已有的后台服务。需要新建服务时，`resolve_default_model()` 沿用设置中仍可用的模型。Qwen 自动规格依次尝试 1.7B 6bit → 1.7B 4bit → 0.6B MXFP4。1.7B 4bit 同时支持 `Qwen3-ASR-1.7B-4bit` 和旧目录名 `Qwen3-ASR-1.7B`。没有可用 Qwen 时沿用原引擎回退顺序。GUI 批量页的显式选择只指定本次服务启动的模型，设置页才保存启动偏好。

**自动刷新**：CMainFrame 5s `WM_TIMER` 重扫 `models/`，列表 id/label 有变化才
`SyncModelCombos()`（批量页 + 设置页两个下拉框同步，选择按 id 保留不跳变）。

**模型加载协议**：批量页默认选择「自动（优先使用后台服务）」。选择具体模型时，GUI 在后台通过 `--prepare --switch-model --model <id>` 应用模型并报告结果。转录中更改选择会等到当前任务结束，连续更改时只保留最后一个待处理的选择。GUI 批量页切换使用临时配置，设置页负责保存启动偏好。
启动 GUI 时会在后台检查配置的地址和端口，复用已就绪的服务。新版服务在加载模型前按端口占锁，GUI 的多个助手共用启动锁。旧版服务还在加载时，助手会匹配启动进程和配置的地址、端口，也能识别其他安装目录中使用同一地址和端口的官方旧版服务。如果检测到它退出，就尝试启动默认模型。重复打开窗口、连续转录和停止当前任务都可以沿用已就绪的服务。

缩到托盘会继续运行。退出应用或从托盘退出时，Windows 会清理这个 GUI 实例启动的后台服务及子进程，包括还在加载的服务。独立启动、其他安装目录和远程的服务由各自的启动方管理。

`model_catalog` 回归测试覆盖了普通和自定义目录、残缺与空文件、两种旧解压布局、精确规格和自动回退。新 Qwen 规格使用 Windows 原版 v2.6 推理包装器和配套 DLL 验收。

---

## 六、最终架构图（Win32++ 原生控件）

```
┌──────────────────────────────────────────────────────────────────────┐
│  capswriter.exe (C++20, Win32++, 零自绘)                               │
│  Release 在 EXE 资源中内置 Python 和辅助模块                         │
│                                                                       │
│  ┌─ wWinMain → CCapsWriterWinApp ──────────────────────────────────┐ │
│  │  [wxx_setup.h 必须第一个 include]                                  │ │
│  │  ├─ SetProcessDpiAwarenessContext(PER_MONITOR_AWARE_V2)           │ │
│  │  ├─ InitCommonControlsEx(ICC_TAB|PROGRESS|LISTVIEW|STANDARD|BAR) │ │
│  │  ├─ app.ResolveToolPaths() → 安装目录和内置运行组件                │ │
│  │  ├─ app.RefreshModels()                                           │ │
│  │  ├─ m_frame.Create() → CreateWindowExW(MDICLIENT 基类)           │ │
│  │  ├─ m_frame.ShowWindow(SW_SHOW)                                    │ │
│  │  └─ app.Run() → GetMessageW → DispatchMessageW                    │ │
│  └───────────────────────────────────────────────────────────────────┘ │
│                                                                       │
│  ┌─ CMainFrame (Win32++ CWnd, NOT CFrame!) ─────────────────────────┐ │
│  │                                                                   │ │
│  │  PreRegisterClass(WNDCLASS):                                      │ │
│  │    wc.lpszClassName = "CapsWriterMainWnd"                         │ │
│  │    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION)  // default     │ │
│  │                                                                   │ │
│  │  PreCreate(CREATESTRUCT): WS_OVERLAPPEDWINDOW, 900×660            │ │
│  │                                                                   │ │
│  │  OnCreate(): CWnd::OnCreate(cs)  ← 基类是 CWnd，不是 CFrame！     │ │
│  │    ├── Load icon: assets/icon.ico (LoadImageW LR_LOADFROMFILE)    │ │
│  │    │   fallback → resource IDI_CAPSWITER_ICON → IDI_APPLICATION    │ │
│  │    ├── SetClassLongPtr(GCLP_HICON=-14, GCLP_HICONSM=-34)          │ │
│  │    ├── CreateBatchPage() → 全部原生控件 CreateEx                   │ │
│  │    ├── pApp->AttachTray(GetHwnd())                                │ │
│  │    ├── SyncModelCombos() → 批量页+设置页模型下拉框同步              │ │
│  │    ├── SetTimer(模型自动刷新, 5s) → RefreshModels + 变化才同步      │ │
│  │    └── DoLayout() → MoveWindow 绝对坐标布局                        │ │
│  │                                                                   │ │
│  │  OnDestroy(): PostQuitMessage(0)                                   │ │
│  │                                                                   │ │
│  │  WndProc():                                                       │ │
│  │    ├── WM_TRAYICON (callback_message) → HandleTrayMessage         │ │
│  │    ├── WM_TIMER(模型自动刷新) → HandleModelRefreshTimer            │ │
│  │    ├── WM_APP_LOG / WM_APP_LAMP / WM_APP_START_BATCH / WM_APP_EXIT│ │
│  │    │    → HandleAppMessage（含 tuple 指针 delete）                  │ │
│  │    └── CWnd::WndProc 兜底                                         │ │
│  │                                                                   │ │
│  │  OnMessageReflect():                                              │ │
│  │    └── WM_CTLCOLORSTATIC + lamp_static_.GetHwnd()                │ │
│  │        → SetTextColor(红/黄/绿) + CreateSolidBrush                │ │
│  │                                                                   │ │
│  │  DoLayout() — 绝对坐标 (所有单位像素):                              │ │
│  │    CTabCtrl: (0, 0) → 全宽, 高度 32px                              │ │
│  │    Row 0: CEdit + CButton(打开) + CButton(刷新)                    │ │
│  │           + CComboBox(model) + CComboBox(log_level)               │ │
│  │    Row 1: 6× CCheckBox (recursive/force/split/hidden/start/stop)  │ │
│  │    Row 2: CButton(开始) + CButton(停止) + CStatic(lamp)            │ │
│  │           + CStatic(header) + CProgressBar                         │ │
│  │    Fill: CListView (Report, 1 col "日志")                         │ │
│  │                                                                   │ │
│  │  设置页切换: tab_.GetCurSel() → 显/隐子控件                        │ │
│  └───────────────────────────────────────────────────────────────────┘ │
│                                                                       │
│  ┌─ 原生控件类映射 ─────────────────────────────────────────────────┐ │
│  │  Win32++ 类          │ 系统类名         │ 功能                    │ │
│  │  ────────────────────┼──────────────────┼────────────────────────── │ │
│  │  CTabCtrl             │ WC_TABCONTROLW  │ Tab 页签切换             │ │
│  │  CEdit                │ EDIT            │ 文件路径输入             │ │
│  │  CButton              │ BUTTON          │ 按钮 + 复选框            │ │
│  │  CComboBox            │ COMBOBOX        │ 下拉选择                 │ │
│  │  CProgressBar         │ PROGRESS_CLASSW │ 进度条 (PBS_SMOOTH)     │ │
│  │  CListView            │ WC_LISTVIEWW    │ 日志列表 (LVS_REPORT)    │ │
│  │  CStatic              │ STATIC          │ 信号灯 + Header Text      │ │
│  │  IFileOpenDialog      │ — (COMDLG32)    │ 打开 → 选文件或文件夹     │ │
│  │  CMenu                │ — (USER32)      │ 托盘右键菜单              │ │
│  └───────────────────────────────────────────────────────────────────┘ │
│                                                                       │
│  ┌─ TrayController ──────────────────────────────────────────────────┐ │
│  │  Shell_NotifyIconW(NIM_ADD, NIF_ICON | NIF_MESSAGE | NIF_TIP)     │ │
│  │  WM_TRAYICON → 双击切换 ShowWindow                                │ │
│  │  WM_RBUTTONUP → TrackPopupMenuW + CMenu::AppendMenu               │ │
│  │  菜单: 显示主窗口 / 打开日志目录 / 打开热词文件 / 退出              │ │
│  └───────────────────────────────────────────────────────────────────┘ │
│                                                                       │
│  ┌─ ProcessManager ──────────────────────────────────────────────────┐ │
│  │  CreateProcessW + STARTF_USESTDHANDLES + CREATE_NO_WINDOW         │ │
│  │  匿名管道 Redirected stdout → ReadFile 线程 → PostMessage(WM_APP_LOG) │
│  │  Stop():                                                          │ │
│  │    1. GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, pid)            │ │
│  │    2. WaitForSingleObject(timeout) → 自然退出？                    │ │
│  │    3. 超时 → CreateToolhelp32Snapshot → 递归 descendant PIDs       │ │
│  │    4. 过滤 is_start_server(exe name match) → TerminateProcess × N │ │
│  │    5. TerminateProcess(root, 1) 兜底                              │ │
│  │  端口探测: is_port_open() (socket + connect + 400ms timeout)     │ │
│  └───────────────────────────────────────────────────────────────────┘ │
│                                                                       │
│  ┌─ ConfigBridge ───────────────────────────────────────────────────┐ │
│  │  CreateProcessW(CapsWriterRuntime.exe, "config dump")           │ │
│  │    → pipes stdout (JSON) → parse → Edit 字段                      │ │
│  │  CreateProcessW(CapsWriterRuntime.exe, "config apply")          │ │
│  │    → pipes stdin → WriteFile → WaitForSingleObject                │ │
│  └───────────────────────────────────────────────────────────────────┘ │
│                                                                       │
│  ┌─ shellcore/ (纯函数) ─────────────────────────────────────────────┐ │
│  │  is_port_open / prepare_succeeded / plain_log_line                │ │
│  │  stamp_line_now / log_line_visible / strip_trailing_punctuation   │ │
│  │  installed_model_choices / read_model_choice / write_model_choice │ │
│  │  查找完整模型与配置中的默认模型                                  │ │
│  │  collect_descendant_pids / is_start_server                        │ │
│  │  progress::ProgressLog::edit / update_batch_count                 │ │
│  └───────────────────────────────────────────────────────────────────┘ │
│                                                                       │
│                        │  CreateProcessW (STARTF_USESTDHANDLES, CREATE_NO_WINDOW)
│                        ▼
│  ┌──────────────────────────────────────────────────────────────────────┐
│  │  CapsWriterRuntime.exe → 原版 start_server.exe、同目录 FFmpeg.exe   │
│  │  └── core/server/ (ONNX Runtime / MLX / GGUF 引擎)                  │
│  │  └── core/protocol.py (WebSocket JSON 协议)                         │
│  │  └── config_client.py / config_server.py                            │
│  │  └── models/ (SenseVoice-Small / Fun-ASR-Nano / Qwen3-ASR 权重)      │
│  └──────────────────────────────────────────────────────────────────────┘
```

---

## 七、构建 & 运行

### 7.1 CMake 关键配置

```cmake
cmake_minimum_required(VERSION 3.25)
project(CapsWriterGui VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_compile_options(/utf-8 /permissive- /W4 /EHsc /GR)
add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00)

# 关键差异：不再链接 d2d1 / dwrite / wicodec / shcore
target_link_libraries(capswriter PRIVATE shell32 ole32 ws2_32 comctl32)

# 第三方：Win32++ + Microsoft WIL (两者都是 header-only)
target_include_directories(capswriter PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/Win32xx/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/wil/include"
)
```

### 7.2 构建命令

在仓库根目录用 PowerShell 运行。构建需要能从 PATH 调用的 Windows x64 Python 3.14、CMake，以及装有 C++ 桌面开发组件的 Visual Studio 2026。

```powershell
.\build-win-gui.ps1
```

构建脚本在 `build/gui-venv` 创建独立的 Python 构建环境，生成内嵌助手和原生 GUI，运行 CTest 和 Python 回归，再生成 `build/CapsWriter-Windows-GUI-x64.zip`。

需要清理时，先运行 `.\clean-win-gui.ps1 -WhatIf` 预览，再运行 `.\clean-win-gui.ps1` 删除整个 `build` 目录，包括虚拟环境、ZIP 和测试产物。

窗口和托盘由 C++ 实现。为了让 `CapsWriter.exe` 可直接复制到原版安装目录使用，EXE 内嵌 Python 和配置、批量转录助手。助手处理配置读写、与后台服务通信、热词和字幕输出。识别仍由原版的 `start_server.exe` 完成，音视频解码使用安装目录的 `FFmpeg.exe`。内嵌助手的直接依赖列在 `requirements-win-gui.txt`。

### 7.3 运行

```powershell
# 复制到原安装目录后双击，或在该目录运行
.\CapsWriter.exe

# 指定后端根目录
.\build\gui\Release\capswriter.exe --root "C:\Apps\CapsWriter-Offline"
```

### 7.4 DPI 处理

```cpp
SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
// 控件用绝对坐标布局（像素），不做 DIP 换算
// Win32++ 底层 CreateWindowExW 直接吃物理像素
// WM_DPICHANGED → DoLayout() 重新 MoveWindow 所有子控件
```

---

## 八、已实现的 ShellCore 函数

| # | 函数 | 实现 | Windows 特有 |
|---|---|---|---|
| 1 | `is_port_open()` | `socket(AF_INET)` + `connect` + 400ms timeout | ✅ winsock2.h |
| 2 | `prepare_succeeded()` | 取最后非空行 `hasPrefix("ready ")` | — |
| 3 | `plain_log_line()` | 正则去 ANSI 转义 `\x1b\[[0-9;?]*[ -/]*[@-~]` | — |
| 4 | `ProgressLog::edit()` | 同 kind replace，分子变小才 append | — |
| 5 | `update_batch_count()` | regex `待转录 N 个` / `[i/t]` / 发送/转录进度 | — |
| 6 | `log_should_follow()` | `distance <= 36` | — |
| 7 | `installed_model_choices()` | 检查标准目录下的必需文件 | ✅ Windows ONNX / GGUF |
| 8 | `read_model_choice()` | regex 读 config_server.py model_type | — |
| 9 | `write_model_choice()` | regex replace model_type 行 | — |
| 10 | `stamp_line_now()` | `std::format("[{:04d}-...]", now)` | — |
| 11 | `log_line_visible()` | regex 行首等级 + rank 比较 | — |
| 12 | `strip_trailing_punctuation()` | 短于阈值 + 末尾 marks → 去掉末字符 | — |
| 13 | `find_repository_root()` | 从多起点向上爬找同时有 batch_transcribe + config_server | — |
| 14 | `resolve_python()` | CAPSWRITER_PYTHON env → python.exe | — |
| 15 | `collect_descendant_pids()` | CreateToolhelp32Snapshot + DFS | ✅ 替代 Swift /bin/ps |
| 16 | `is_start_server()` | exe name 含 "start_server" | ✅ 替代 Swift keepsServerProcess |
| 17 | ProcessManager::Stop() | GenerateConsoleCtrlEvent → 进程树遍历 → TerminateProcess | ✅ |

---

## 九、开发阶段与验收

### ✅ 阶段 0：脚手架
- CMake + 空 Win32++ CFrame 窗口
- SetProcessDpiAwarenessContext + InitCommonControlsEx

### ✅ 阶段 1：ProcessManager + ShellCore
- CreateProcessW + 匿名管道异步读
- GenerateConsoleCtrlEvent + CreateToolhelp32Snapshot 进程树
- 22 个 ShellCore 函数全部实现
- 模型扫描（Windows ONNX / GGUF 布局）

### ✅ 阶段 2：Win32++ 原生控件 GUI
- 所有 Batch 页控件（CEdit/CButton/CComboBox/CProgressBar/CListView/CStatic/CTabCtrl）
- WM_APP_LOG → 日志追加 + 进度条更新
- Lamp 颜色（WM_CTLCOLORSTATIC + CreateSolidBrush）
- 托盘 Shell_NotifyIconW + TrackPopupMenuEx
- 单一「打开」入口，通过 IFileOpenDialog 选择文件或文件夹

### ✅ 阶段 3：端到端验证

| # | 测试 | 结果 |
|---|---|---|
| 1 | GUI 启动存活 >4s | ✅ |
| 2 | start_server.exe 启动 | ✅ |
| 3 | Port 6016 LISTENING | ✅ |
| 4 | batch_transcribe import + prepare_server + port open | ✅ |
| 5 | 模型权重识别 (Fun-ASR-Nano, SenseVoice-Small) | ✅ |

### ✅ 阶段 4：三项缺陷修复（设置页闪退 / 模型自动刷新 / 默认模型优先级）

| # | 测试（使用原版 Windows 后端，UI 自动化实测） | 结果 |
|---|---|---|
| 1 | 点击「设置」Tab（真实鼠标点击 TCN_SELCHANGE 路径）不再闪退 | ✅ |
| 2 | 模型列表 5s 定时自动重扫，列表变化才同步 UI，选择不跳变 | ✅ |
| 3 | 模型按优先级排序：SenseVoice → Fun-ASR → Qwen3-ASR → Paraformer | ✅ |
| 4 | 默认模型 = config_server.py 当前选择（qwen_asr→1.7b），否则优先级第一项 | ✅ |
| 5 | `--model qwen_asr:1.7b` 正确传给 batch_transcribe（写入配置+自动重启服务端） | ✅ |
| 6 | 开始转录后按钮禁用，进程退出后自动恢复（WM_APP_EXIT 处理） | ✅ |
| 7 | 日志 UTF-8 正确解码（修复 GBK 乱码） | ✅ |
| 8 | Windows 不依赖 macOS MLX（GUI 目录去掉量化变体；batch 脚本 mlx 导入加回退） | ✅ |

**视觉现代化**（保持 Win32++ 原生控件，不换框架）：
- 全控件 Segoe UI 10pt（标题/状态灯 11pt 半粗体），弃用系统默认 MS Shell Dlg
- 柔和浅灰背景 `RGB(247,248,250)` + 深灰文字 `RGB(52,56,64)`，状态灯彩色圆点
- 布局重排：边距 10→24，行高分行分组（路径行 / 选项行 / 模型+日志行带小标签 / 操作行），
  控件行高 28→34-40，日志区占满剩余空间

### v2.8 验收与发布

发布提交为 `53187107e1836bd44fbfb6b41a63e1e7c03827b6`。2026-12-02 提交后，Windows x64 构建、5 项原生测试、Python 后端回归，以及 macOS 批量后端回归均通过。Windows CI 还在干净的官方 v2.6 目录中启动了打包后的 GUI，并验证了缺少 FFmpeg 的提示和补齐后的一次完整转录。[GitHub Actions](https://github.com/dennischancs/CapsWriter-Offline/actions/runs/46863060209)

GitHub 上的 `v2.8` 标签指向同一提交。公开发布的唯一附件为 `CapsWriter-Windows-GUI-x64-v2.8.zip`，大小为 54,815,329 字节。重新下载后校验通过，归档中只有 `CapsWriter.exe`、`README.md` 和 `windows-qwen-models.md`。[v2.8 发布页](https://github.com/dennischancs/CapsWriter-Offline/releases/tag/v2.8)

SHA-256 为 `d687a7698802695cdf212a1ad0598dfc186a3540b6940f4710b2ab640a799882`。

| 范围 | 2026-12-02 验收结果 |
|---|---|
| EXE 与托盘 | 在隔离桌面验证了最终 ZIP 中的 EXE 图标、托盘注册、恢复窗口、右键菜单、退出及图标移除。探针代替了系统通知区域，并通过菜单命令验证恢复和退出。 |
| 安装目录 | 自动测试覆盖同目录、分目录和残缺安装。用系统选择器指定含中文和空格的安装目录后冷启动，确认直接打开 GUI。探针核对了日志和热词打开命令的路径。 |
| 路径导入 | 用系统选择器选中了含中文和空格的文件、当前文件夹和子文件夹，取消保留原路径。验证了 Windows Unicode 剪贴板粘贴。最终 ZIP 在隔离桌面通过跨进程拖放消息导入了文件和文件夹，导入的 MP3 成功转录。 |
| 关闭 | Windows 原生弹窗已验证取消、最小化到托盘及退出。临时注册表测试确认记住选择跨进程生效，并可改回每次询问。 |
| 设置与界面 | 打包配置助手覆盖读取、保存、重新读取和无效值。设置页验证了 Tab 导航和 Enter 激活。两页在模拟 100% 至 200% 缩放下验证了最小窗口布局及 Segoe UI 字体缩放。 |
| 日志 | 原生控件测试验证了四档即时筛选、切回 DEBUG 恢复明细、选区和容量限制。发送和转录各自更新当前进度行，切换等级时仍保留条数和状态更新。 |
| 进程与模型 | 官方 v2.6 后端验证了 SenseVoice 实际转录并生成有效 SRT、TXT、JSON。重复准备和连续转录复用同一监听 PID 及进程组。跨安装目录的官方 v2.6 服务在端口尚未监听时被识别并等待，转录后仍为同一个监听 PID 和同一组四个进程。显式停止自己启动的服务后整组退出，重新启动和停止再次通过。Qwen3-ASR 用 Qwen3-ForcedAligner 生成了逐词时间戳。官方 v2.6 对最后一条 SRT 字幕的结束时间采用估算，可能超过音频时长。 |
| 新增 Qwen 模型 | 在 v2.6 安装中验证了自动加载 1.7B 6bit、缺少时回退及任务选模。使用最终 EXE 解出的运行组件，实际完成了 SenseVoice、Qwen 1.7B 6bit 和 Qwen 0.6B MXFP4 的转录、切换和服务复用，并核对了输出及原版文件的校验值。GPU 加速数据见 [Windows Qwen3-ASR 模型](docs/windows-qwen-models.md#上一轮-gpu-实测)。 |
| 同目录 FFmpeg | 在 PATH 只有 System32 的环境中，用安装目录里的单个 `FFmpeg.exe` 转录 MP3，生成 SRT、TXT 和 JSON。移走该文件时，GUI 提示所需的完整路径，补齐后可直接重试。安装条件见 [Windows 图形界面](docs/windows-gui-install.md)。 |

本地原生与 Python 回归覆盖安装检查、模型发现、并发复用、旧版启动失败恢复及分端口隔离。旧版跨目录服务启动过程中，需要可静态读取的配置才能在开始监听前识别。

模型切换和退出清理已在独立端口验证。真实模型测试先预载 Qwen3-ASR 1.7B 6bit，在转录《白杨礼赞》时改选 0.6B MXFP4。原进程完成字幕后，GUI 才切换模型。退出后服务进程退出，端口关闭。托盘测试确认隐藏窗口时同一服务继续运行，退出时回收由 GUI 启动的服务，复用的独立服务保留。原生进程测试另覆盖加载中强制终止 GUI 的情况。

移除 6bit、将原版 1.7B 目录改名为 `Qwen3-ASR-1.7B-4bit` 后，GUI 在下拉框显示 4bit 和 0.6B MXFP4，并从新目录自动预载 4bit。用《白杨礼赞》验证了字幕生成，转录复用了预载服务，退出 GUI 时服务进程与端口一并回收。

### v2.9 候选版验收

2026-12-03 在 Windows 11 x64 从空构建目录运行 `build-win-gui.ps1`，安装构建依赖、编译和打包均已完成。5 项原生测试和 33 项 Python 回归全部通过，用户也已验证生成的 ZIP 可以使用。

| 范围 | 验收结果 |
|---|---|
| 单 EXE 更新 | 在全新解压的官方 v2.6 目录中，用仅含 System32 的 PATH 验证窗口图标、配置读取与保存、缺少 FFmpeg 的提示，以及放入同目录 FFmpeg 后的 MP3 转录。 |
| 真实模型 | 用《白杨礼赞》验证仅装 4bit 时自动预载并生成 SRT、TXT 和 JSON。转录完成后服务保持就绪且监听进程不变，从托盘退出后进程和端口均已释放。三款模型齐全时，另验证列表显示 1.7B 4bit、0.6B MXFP4 和 SenseVoice Small，启动加载 4bit，切换到另外两款后分别完成转录。 |
| 托盘与服务 | 自动化操作覆盖首次关闭询问、记住最小化、托盘恢复，以及切换模型后回收旧进程。退出时关闭 GUI 启动的服务，保留独立启动且被复用的服务。 |
| ZIP | `CapsWriter-Windows-GUI-x64.zip` 共 20,663,827 字节，包含 `CapsWriter.exe`、安装说明、模型说明和两份许可证。解包后的 EXE 与实测文件的 SHA-256 一致。检查了文档、EXE 及内嵌运行时，未发现本机路径、机器名或密钥特征。ZIP 的 SHA-256 为 `957b45cc097ce6f11d5bfb6b59a04a859c9dccbe13fe3e05b81cd3f8fd94db25`。 |

### 待实机点验

- [ ] Windows 通知区域实际显示图标，鼠标右键操作菜单并打开原安装目录的日志和热词文件
- [ ] 从资源管理器用鼠标拖入文件和文件夹
- [ ] 在缩放比例不同的显示器之间移动窗口

### 后续改进

- [ ] 扩充设置页字段，覆盖更多客户端和服务端配置
- [ ] 窗口记忆大小和位置
- [ ] 暗色主题以及系统主题切换响应
- [ ] 覆盖系统中文输入法组合输入的实机测试

---

## 十、Win32++ 使用注意事项（踩坑记录）

### 10.1 Include 顺序
```cpp
// ✅ 正确
#include "wxx_setup.h"    // 必须第一个！定义 CObject 基类 + 全局宏 + windows.h
#include "wxx_frame.h"
#include <commctrl.h>

// ❌ 错误 — windows.h 先 include 会导致 Win32++ 宏冲突
#include <windows.h>
#include "wxx_frame.h"
```

### 10.2 CFrame::OnCreate 不能调
CFrame::OnCreate() 内部调 `SetIconLarge(IDW_MAIN)` / `CMenu(IDW_MAIN)` / `SetAccelerators(IDW_MAIN)` — 需要 `.rc` 里的图标/菜单/加速器资源。
**没有这些资源时调用会崩溃。** 解决：

```cpp
// ✅ 正确 — 跳过 CFrame::OnCreate，直接调 CWnd::OnCreate
int CMainFrame::OnCreate(CREATESTRUCT& cs) {
    int rc = CWnd::OnCreate(cs);
    if (rc == -1) return -1;
    // ... 创建子控件
    return 0;
}
```

### 10.3 CTabCtrl::InsertItem 需要结构体
```cpp
// ✅ 正确
TCITEMW tie = {};
tie.mask = TCIF_TEXT;
wchar_t label[] = L"批量转录"; tie.pszText = label;
tab_.InsertItem(0, &tie);

// ❌ 错误 — Win32++ 没有 string 重载
tab_.InsertItem(0, L"批量转录");
```

### 10.4 CreateEx 是唯一便捷 API
```cpp
// ✅ 正确 — helper 封装
static HWND MakeChild(Win32xx::CWnd& wnd, LPCTSTR cls, LPCTSTR text,
    DWORD style, int x, int y, int w, int h, Win32xx::CWnd& parent, UINT id) {
    return wnd.CreateEx(0, cls, text, style, x, y, w, h,
        parent.GetHwnd(), reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)));
}

// ❌ 错误 — Win32++ CWnd::Create 签名不匹配
edit_.Create(L"EDIT", ...);
```

### 10.5 GetClientRect 返回值
```cpp
// ✅ 正确 — CRect 按值返回
CRect rc = GetClientRect();
int W = rc.Width();

// ❌ 错误 — 没有 output param 重载
CRect rc; GetClientRect(&rc);
```

### 10.6 OnSize 签名
```cpp
// ✅ 正确 — 显式传递参数
LRESULT OnSize(UINT msg, WPARAM wparam, LPARAM lparam) override {
    LRESULT r = CWnd::OnSize(msg, wparam, lparam);
    DoLayout();
    return r;
}

// ❌ 错误 — CWnd::OnSize() 没有 0-param 重载
LRESULT OnSize(UINT, WPARAM, LPARAM) override {
    return CWnd::OnSize();
}
```

### 10.7 文件对话框
```cpp
// ✅ 正确 — owner 用 DoModal 参数传
Win32xx::CFileDialog dlg(TRUE, L"", L"", flags, L"*.*||", *this);
if (dlg.DoModal() == IDOK) path_edit_.SetWindowText(dlg.GetPathName());

// ❌ 错误 — 第二个 owner 参数不对
CFileDialog dlg(TRUE, L"", L"", flags, L"*.*||");
dlg.DoModal();  // 或 dlg.DoModal(GetHwnd());
```

### 10.8 命名空间
```cpp
// ✅ 正确
Win32xx::CFileDialog dlg(...);

// ❌ 错误 — WIN32XX 不是正确的命名空间
WIN32xx::CFileDialog dlg(...);
```

### 10.9 CTab 当裸 Tab 条用会闪退（点击第二个 Tab 必崩）
Win32++ 收到 WM_NOTIFY 时会**先把通知反射给子控件**（`OnNotifyReflect`），
**之后才调父窗口的 OnNotify**。`CTab::OnTCNSelChange` 内部直接
`m_allTabPageInfo[page]` —— 不用 `AddTabPage` 添加视图页时这个 vector 是空的，
点击 Tab 产生 TCN_SELCHANGE → 越界访问 → 闪退。
**在父窗口重写 OnNotify 拦不住**（反射先于父处理）。

```cpp
// ✅ 正确 — 派生 CPlainTab，把反射拦截掉，页面显隐由父窗口自己管理
class CPlainTab : public Win32xx::CTab {
public:
    virtual LRESULT OnNotifyReflect(WPARAM, LPARAM) override { return 0; }
};
```

### 10.10 子进程日志是 UTF-8，Win32++ AtoW 按 GBK 转码会乱码
Python 后端（`-u`）管道输出 UTF-8，`AtoW` 走 ANSI(CP_ACP=GBK)。
用 `MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, ...)` 严格解码，
失败（真是 ANSI 编码）再回退 CP_ACP。

### 10.11 WM_APP 消息区间必须有人处理，否则泄漏 + 状态卡死
`StartBatch` 的延迟启动线程会 `new std::tuple<...>` 后 PostMessage
`WM_APP_START_BATCH`；`HandleAppMessage` 若不处理该消息，tuple 泄漏、
转录永远不开始。同理 `WM_APP_EXIT` 不处理则「开始转录」按钮永远禁用。
**新增 POST_MSG 的同时必须在 HandleAppMessage 增加对应 case 并 delete 指针载荷。**

### 10.12 自定义背景色时，WM_CTLCOLOR* 必须在父窗口 WndProc 直接拦截
Win32++ 会把 WM_CTLCOLORSTATIC/BTN 先反射给子控件，但 CStatic/CButton
的默认 `OnMessageReflect` 返回 0（不处理），随后父窗口直接走 `break` →
DefWindowProc 默认配色。因此在父窗口重写 `OnMessageReflect` **收不到**这些消息
（它只服务于"父窗口自身是子窗口"的场景）。正确做法：在 `WndProc` override 里、
调用 `CWnd::WndProc` 之前直接处理并返回背景画刷，否则灰底窗口上的
STATIC 文字和 CHECKBOX 会残留白色/默认色块。

---

## 十一、风险与应对

| 风险 | 影响 | 应对 |
|---|---|---|
| **已消除** Direct2D 自绘控件开发量大 | ✅ 已替换为 Win32++ 原生控件 | Win32++ 封装系统 Common Controls，零自绘 |
| 管道读 stdout 阻塞 UI | 窗口不响应 | 异步 CreateFile OVERLAPPED + 读线程 + PostMessage |
| Python 后端异常退出 | GUI 卡死 | ProcessManager 析构 CloseHandle + TerminateProcess 兜底 |
| 关闭对话框 + 记住选择 | Swift 用 NSAlert | Windows 用 TaskDialogIndirect，关闭偏好保存在当前用户的注册表中 |
| 进程树遍历 | Swift 用 /bin/ps | C++ CreateToolhelp32Snapshot + Process32First/Next |
| SIGINT/SIGKILL | Swift 直接 kill() | C++ GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT) + TerminateProcess |
| DPI 感知坐标乘错 | 控件错位 | 物理像素布局，WM_DPICHANGED → DoLayout 重新 MoveWindow |
| CFrame::OnCreate 需要 .rc | 崩溃 | 跳过，直接调 CWnd::OnCreate |
| wxx_setup.h 漏 include | CObject 不完整，运行时崩 | 必须第一个 include |

---

## 十二、Git 提交历史

```
abe0dfd feat(win-gui): final Win32++ native controls migration — build + tests verified
1c611dd WIP: migrate GUI from Direct2D self-draw to Win32++ native controls
37a2f39 fix: wicodec.lib → windowscodecs.lib (correct Windows SDK name)
8acf14c fix: Most Vexing Parse! istringstream() parsed as function decl
5a1e9b7 Add process tree kill + batch_count regex → progress_bar update
```
