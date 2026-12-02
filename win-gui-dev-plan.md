# Windows 原生 GUI 开发计划

## 背景

macOS 分支使用 **SwiftUI + AppKit** 实现了完整的桌面 GUI（菜单栏图标、批量转录窗口、设置页面、听写控制器）。Windows 端目前只有命令行 + pystray 托盘，没有原生 GUI。

**目标**：参考 macOS Swift 外壳的架构和 [jimmgreen/pulse](https://github.com/jimmgreen/pulse) 的技术栈（C++20 + Win32 API + Direct2D），为 Windows 构建**原生 C++ GUI 外壳**，以子进程方式调用现有的 Python 后端（`start_server` / `batch_transcribe` / `config_form`），**完全不动核心识别引擎**。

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
            │   ├── mic_seg_duration TextField → "60"
            │   ├── mic_seg_overlap TextField → "4"
            │   ├── context TextField
            │   ├── language Picker → ["auto", "zh", "en", ...]
            │   ├── trash_punc TextField → "，。,."
            │   ├── trash_punc_thresh TextField → "8"
            │   └── Button (写入配置)
            ├── Tab 1: Server 设置页
            └── Tab 2: 日志（只读，每 5s 刷新文件尾部）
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

```
┌──────────────────────────┬────────────────────────────────┬──────────────────────────────────────────┐
│ Swift 模块               │ C++ 对应 (win32/CapsWriter/)   │ 职责                                   │
├──────────────────────────┼────────────────────────────────┼──────────────────────────────────────────┤
│ CapsWriterMain main.swift│ WinMain → CapsWriterApp        │ 进程入口、消息循环、DPI 感知            │
│ AppDelegate              │ CapsWriterApp                  │ 启动流程、托盘创建、关闭逻辑            │
│ BatchModel (Observable) │ BatchController                │ 进程管理、端口探测、日志解析、状态机     │
│ BatchWindowView (SwiftUI)│ BatchWindow (D2D 自绘)         │ 批量转录窗口渲染                        │
│ SettingsPage (SwiftUI)   │ SettingsWindow (D2D 自绘)      │ 表单渲染                                │
│ ConfigStore              │ ConfigBridge                   │ 调 config_form.py dump/apply            │
│ DictationController      │ （不动）Python 端已有           │ 听写留在 Python 客户端                  │
│ Permissions              │ 简化（只读状态，不弹权限）     │ 展示权限状态                            │
│ CapsWriterCore/ShellCore │ ShellCore (纯工具函数)          │ 839 行逐函数翻译                        │
│ TerminalLogView          │ LogView (自绘)                 │ 滚动日志 + ProgressEdit 原地替换        │
│ AppDelegate 托盘         │ TrayController                 │ Shell_NotifyIconW + TrackPopupMenuW     │
│ NSWindow 关闭逻辑        │ MainWindow WM_CLOSE            │ MessageBoxW 弹窗 + 记住选择            │
└──────────────────────────┴────────────────────────────────┴──────────────────────────────────────────┘
```

---

## 三、BatchModel 状态机（必须精确移植）

BatchModel 是整个 GUI 的心脏，所有交互都通过它的 @Published 状态驱动：

### 3.1 状态变量

```swift
@Published var target       = ""                    // 文件/文件夹路径
@Published var recursive    = true                  // 包含子文件夹
@Published var splitLong    = true                  // 长文件先切开
@Published var force        = false                 // 已有字幕也重做
@Published var hidden       = false                 // 输出隐藏字幕
@Published var startServer  = true                  // 启动时准备服务端
@Published var stopServer   = false                 // 结束时停后台
@Published var model        = "sensevoice"          // 当前模型
@Published var availableModels: [(id: String, label: String)]  // 扫描到的权重目录
@Published var logLevel     = "INFO"                // DEBUG/INFO/WARNING/ERROR
@Published var lamp         = .red / .yellow / .green
@Published var readyText    = "还没准备好" / "正在准备" / "Ready"
@Published var status       = "空闲" / "转录中" / "正在停止" / "完成" / "已停止"
@Published var progressText = "当前 0 / 总计 0"
@Published var progressValue= 0.0                   // 0.0 ~ 1.0
@Published var busy         = false                 // 正在转录
@Published var preparing    = false                 // 正在准备服务端
```

### 3.2 准备服务端流程（beginPrepare → launchPrepare → finishPrepare）

```
Window 启动
  └─ beginPrepare()
       ├── probePort (tcpPortOpen 400ms timeout)
       │   └── 端口已开？
       │       ├── YES → loadedServerModel = stamped or "unknown"
       │       └── NO  → launchPrepare()
       │
       └── launchPrepare()
            ├── Process.executableURL = python3  或  batch_transcribe (bundled)
            ├── Process.arguments = ["--prepare"] [--no-start-server]
            ├── Process.environment["PYTHONUNBUFFERED"] = "1"
            ├── Pipe → readabilityHandler → append(stdout)
            │   └── append()
            │        ├── 拆行 → stage(line)
            │        │   ├── plainLogLine → 去 ANSI 转义
            │        │   ├── stampLine → 加 ISO8601 时间戳
            │        │   ├── logLineVisible → 按 logLevel 过滤
            │        │   ├── updateBatchCount → 正则取 "待转录 N 个" / "[i/t]"
            │        │   └── terminalLog.ingest → ProgressEdit 原地替换
            │        └── deliver(LogEdit) → logSink → SwiftUI 刷新
            │
            └── terminationHandler → finishPrepare()
                 ├── prepareSucceeded(prepareOutput)？
                 │   ├── YES → ready=true, lamp=.green, readyText="Ready"
                 │   └── NO  → ready=false, lamp=.red, readyText="还没准备好"
                 └── note("prepare ready/failed") → shellLog → logs/shell.log
```

### 3.3 批量转录流程（start → launchBatch → finishBatch）

```
用户点"开始转录"
  └─ model.start()
       ├── 参数校验（target 非空 + model 有效）
       ├── serverMustRestart？ (loadedServerModel != model)
       │   └── YES → beginModelSwitch() → stopBackground → probePort 循环 → launchBatch
       │
       └── launchBatch()
            ├── batchArguments(target, recursive, splitLong, force, hidden, startServer, stopServer, model)
            │   └── args = [target, "--model", model, "--no-recursive", "--no-long-fallback", ...]
            ├── busy = true, status = "转录中"
            ├── Process.executableURL = python3 或  batch_transcribe
            ├── 同上 Pipe 异步读 stdout
            └── terminationHandler → finishBatch()
                 ├── stoppedByUser → "已停止"
                 ├── exitCode == 0 → "完成"
                 ├── exitCode == 1 → "完成，有失败"
                 └── default → "没有开始"
```

### 3.4 停止流程（stop → signalRunning → forceStop）

```
用户点"停止"
  └─ model.stop()
       ├── stoppedByUser = true
       ├── signalRunning(SIGINT)  ← 优雅停止
       │   └── signalRunning(sig)
       │       ├── getpgid(pid) == pid？ (batch 是进程组长？)
       │       │   ├── YES → kill(-pid, sig)  ← 向整个进程组发信号
       │       │   └── NO  → ps -axo pid,ppid,command → 进程树
       │       │           → transcriptionStopPids(root)
       │       │           → keepServerProcess(过滤掉 start_server 相关)
       │       │           → 逐个 kill(target, sig)
       │       └── 对 prepareProcess 也发信号
       │
       └── 0.5s 后 forceStop() → signalRunning(SIGKILL) 兜底
```

### 3.5 模型切换流程（beginModelSwitch → probePort 循环）

```
用户选了一个新模型，点"开始转录"
  └── beginModelSwitch()
       ├── busy = true, waitingForModelSwitch = true
       ├── status = "正在换成所选模型"
       ├── stopBackground()  ← 停掉后台 start_server 进程
       │   └── Process: batch_transcribe --stop-background
       │
       └── probePort(attempt=0) → continueAfterProbe() 循环
            ├── tcpPortOpen() == false？
            │   ├── YES (端口关了) → loadedServerModel = model → launchBatch()
            │   └── NO  → attempt+1 → 0.5s 后再 probe
            └── attempt >= 40？
                └── YES → busy=false, status="服务端还在用原来的模型"
```

### 3.6 关闭行为（AppDelegate.windowShouldClose）

```
windowShouldClose
  ├── readChoice()  ← 读 logs/batch_window_close.txt
  │
  ├── saved != nil？
  │   ├── YES → 直接 resolveClose(saved=saved, prompt=nil)
  │   └── NO  → askChoice() → NSAlert 弹框
  │            └── 记住选项 → remember.state == .on
  │
  └── resolveClose(saved, prompt)
      ├── .tray(persist) → hideToMenu() (orderOut + accessory)
      │   └── persist=YES → writeChoice(.tray)
      ├── .quit(persist) → model.stop() + model.stopBackground → NSApp.terminate()
      │   └── persist=YES → writeChoice(.quit)
      └── .stay → 取消关闭
```

---

## 四、Python CLI 完整签名（Swift ShellCore 真实调用方式）

### 4.1 prepare（准备服务端）

```swift
// ShellCore.prepareLaunch()
// bundled=false:
python -c "import batch_transcribe as b; print(b.prepare_server(start=True, timeout=180))"
// bundled=true:
./batch_transcribe --prepare [--no-start-server]
```

**成功标志**：stdout 最后一行 hasPrefix("ready ")

### 4.2 batch（批量转录）

```swift
// ShellCore.batchLaunch()
python batch_transcribe.py <target> \
    --model <sensevoice|qwen_asr:1.7b|...> \
    [--no-recursive] \
    [--no-long-fallback] \
    [--force] \
    [--hidden] \
    [--no-start-server] \
    [--stop-server]
// bundled=true:
./batch_transcribe <target> --model <id> ...
```

**target**：单个文件路径 / 文件夹路径

### 4.3 stop（停后台服务端）

```swift
// ShellCore.stopLaunch()
python -c "import batch_transcribe as b; b.stop_background_servers(b.ROOT, b.server_endpoint()[1])"
// bundled=true:
./batch_transcribe --stop-background
```

### 4.4 config_form（配置读写）

```swift
// ConfigStore.swift.run(arguments: ["-m", "core.tools.config_form", "dump"])
python -m core.tools.config_form dump      → stdout JSON
python -m core.tools.config_form apply < JSONstdin  → 写回 config_client.py / config_server.py
```

### 4.5 输出日志协议（Swift TerminalLog + ProgressLog 解析）

batch_transcribe / prepare 的 stdout 经过 Swift 端 stage() 处理：

```
原始输出行 → plainLogLine() → 去 ANSI 转义码 / \r / \x08
         → stampLine()     → 加 ISO8601 时间戳前缀
         → logLineVisible()→ 按 logLevel DEBUG/INFO/WARNING/ERROR 过滤
         → updateBatchCount() → 正则抓 "待转录 N 个" 或 "[current/total]"
         → terminalLog.ingest() → ProgressLog.edit()
             ├── .drop    → 完全忽略（重复进度值）
             ├── .append  → 新行
             └── .replace(kind) → 原地替换 send/transcribe 进度行
```

### 4.6 进程停止（C++ 必须精确实现）

Swift BatchModel.signalRunning() 的精确逻辑：

```
1. 遍历 [batchProcess, prepareProcess]
2. 对每个 isRunning 的进程：
   a. getpgid(pid) == pid？  (进程自己是 group leader)
      ├── YES → kill(-pid, SIGINT)         // 向整个进程组发信号
      └── NO  → 调 ps -axo pid=,ppid=,command= 拿进程树
               → transcriptionStopPids(root=pid, rows)
                   ├── 遍历 children tree
                   ├── 遇到 start_server / CapsWriter Server → keep，跳过
                   └── 其余子进程（ffmpeg 等）→ kill(child, SIGINT)
               → kill(pid, SIGINT)          // 最后停 batch 本身
3. 0.5s 后 forceStop() → 同样逻辑 kill(SIGKILL)
```

**C++ Windows 对应实现**：
```
1. GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, pid)  // 优雅停止
   - batch_transcribe.py 注册了 SIGINT handler，收到后做清理
2. 遍历进程树（NtQueryInformationProcess / CreateToolhelp32Snapshot）
   - 用 CreateToolhelp32Snapshot + Process32First/Next 枚举子进程
   - Process32First 过滤掉 start_server.exe / start_server.py
   - 对其余 TerminateProcess(child, 1)
3. 0.5s 超时后 TerminateProcess(root, 1) 强制杀掉
```

---

## 五、ShellCore 工具函数 Swift → C++ 翻译清单

ShellCore.swift（CapsWriterCore 模块）里的函数全部是**纯算法 + 系统调用**，无 UI 绑定，可逐行翻译。

### 5.1 常量

| Swift | C++ | 说明 |
|---|---|---|
| `modelCatalog` | `static const ModelCatalogItem[]` | 11 个模型定义 (id, label, folders[]) |
| `logLevels = ["DEBUG","INFO","WARNING","ERROR"]` | `{"DEBUG","INFO","WARNING","ERROR"}` | 日志级别下拉 |
| `qwenVariants` / `qwenAutoLarge` / `qwenAutoSmall` | 数组常量 | auto 变体选择顺序 |
| `progressInterval = 60` | `constexpr int kProgressInterval = 60` | 进度合并阈值 |
| `silencePeak = 0.001` | `const float kSilencePeak = 0.001f` | 静音阈值 |

### 5.2 核心函数（必须实现）

| # | Swift 函数 | C++ 函数 | 实现方式 | 用途 |
|---|---|---|---|---|
| 1 | `tcpPortOpen(host, port)` | `port_checker::is_port_open()` | Win32: `socket(AF_INET)` + `connect` + 400ms timeout | 端口探测 |
| 2 | `prepareSucceeded(output)` | `shellcore::prepare_succeeded()` | 取最后非空行 `hasPrefix("ready ")` | 准备成功判断 |
| 3 | `plainLogLine(line)` | `shellcore::plain_log_line()` | 正则去 `\x1b\[[0-9;?]*[ -/]*[@-~]` | 去 ANSI 转义码 |
| 4 | `ProgressLog::edit(line)` | `progress::ProgressLog::edit()` | 同 kind 原地 replace，分子变小才 append | 进度合并 |
| 5 | `updateBatchCount(line, &count)` | `progress::update_batch_count()` | 正则 `待转录\s+(\d+)\s*个` 和 `\[(\d+)\s*/\s*(\d+)\]` | 进度条 |
| 6 | `logShouldFollow(distance)` | `shellcore::log_should_follow()` | `distance <= 36` | 自动滚动 |
| 7 | `installedModelChoices(root, isDir, contains)` | `shellcore::installed_model_choices()` | FindFirstFileW 递归 models/ + models/mlx/，检查 model.safetensors / model.onnx / encoder.onnx | 模型列表刷新 |
| 8 | `readModelChoice(text, memory, folders)` | `shellcore::read_model_choice()` | 正则读 config_server.py 的 model_type + qwen_mlx_variant | 当前模型 |
| 9 | `writeModelChoice(text, choice)` | `shellcore::write_model_choice()` | 正则替换 model_type 和 qwen_mlx_variant 行 | 写回 config_server.py |
| 10 | `resolveClose(saved, prompt)` | `dialogs::resolve_close()` | saved → prompt → stay 三分支 | 关闭行为 |
| 11 | `stampLine(line, now)` | `shellcore::stamp_line_now()` | `std::format("[{:04d}-{:02d}-{:02d} {:02d}:{:02d}.{:03d}] ...", now)` | 日志时间戳 |
| 12 | `logLineVisible(line, level)` | `shellcore::log_line_visible()` | 正则匹配行首 DEBUG/INFO/WARNING/ERROR + rank 比较 | 日志级别过滤 |
| 13 | `stripTrailingPunctuation(text, marks, threshold)` | `shellcore::strip_trailing_punctuation()` | 短于阈值 + 末尾在 marks 里 → 去掉最后字符 | 听写后处理 |
| 14 | `batchArguments(target, recursive, splitLong, force, hidden, startServer, stopServer, model)` | `batch_controller::build_args()` | 拼命令行 vector<string> | 批量转录 CLI |
| 15 | `serverMustRestart(loaded, selected)` | `batch_controller::server_must_restart()` | `!loaded.empty() && loaded != selected` | 模型切换触发重启 |
| 16 | `findRepositoryRoot(starts, isRoot)` | `shellcore::find_repository_root()` | 从多个起点向上爬，找同时有 batch_transcribe.py + config_server.py 的目录 | 根目录探测 |
| 17 | `resolvePython(env, isExec)` | `shellcore::resolve_python()` | CAPSWRITER_PYTHON env → python.exe fallback | Python 定位 |
| 18 | `parseProcessRows(text)` | `process_manager::parse_process_rows()` | 按空格/制表符切分 + 首列 pid int32 | 进程树解析 |
| 19 | `transcriptionStopPids(root, rows)` | `process_manager::stop_pids_tree()` | DFS 遍历 + 过滤 start_server | 停子进程 |
| 20 | `keepsServerProcess(cmd)` | `process_manager::keeps_server_process()` | contains("CapsWriter Server") 或 start_server.exe | 过滤保留 |
| 21 | `portWait(open, attempt, limit)` | `batch_controller::port_wait()` | closed / stillOpen / keepWaiting 三态 | 模型切换循环 |
| 22 | `downsampleChannelMean / toRecognitionRate` | **不动** | 听写留在 Python | 不移植 |
| 23 | `audioMessageJSON(...)` | **不动** | DictationController 用 | 不移植 |

### 5.3 数据结构（C++ 对应）

| Swift struct | C++ 等价 |
|---|---|
| `ClientSettings` | POD struct: addr, port, threshold, segmentDuration, segmentOverlap, context, language, trashPunctuation, trashThreshold |
| `ProcessLaunch(executable, arguments)` | `{ std::string exe; std::vector<std::string> args; }` |
| `BatchCount(current, total)` | POD + fraction() = min(1.0, max(0.0, current/(double)total)) |
| `ProgressLog` | class: map<string,double> last + edit() |
| `ShellLog` | class: capacity + record() |
| `ProcessRow(pid, parent, command)` | POD |
| `Lamp {.red/.yellow/.green}` | enum |
| `LogEdit {.append/.replace/.reset}` | variant / tagged union |

---

## 六、Python CLI 参数速查卡（给 C++ ProcessManager 用）

### 6.1 start_server（单独启动）
```
start_server.py                    ← python start_server.py 或 start_server.exe
无参数。读 config_server.py。
启动后监听 127.0.0.1:6016，WebSocket 端口。
就绪后 stdout 打印 "ready ..."
```

### 6.2 batch_transcribe
```
位置参数: <target>            ← 单文件或目录
可选:
  --model <id>                ← sensevoice / qwen_asr:1.7b / qwen_asr:0.6b / fun_asr_nano / paraformer
  --no-recursive              ← 不递归子目录（默认递归）
  --no-long-fallback          ← 长文件不用 fallback 引擎
  --force                     ← 已有字幕也重做
  --hidden                    ← 输出 .vtt 隐藏字幕
  --no-start-server           ← 用已有的服务端（不自动拉起）
  --stop-server               ← 完成后停掉后台服务端
  --prepare                   ← 只启动服务端并等待 ready，不转录
  --no-start-server (配 --prepare) ← 已有服务端时只等就绪
  --stop-background           ← 停后台 start_server 进程（不做转录）

stderr → 同 stdout（已配置 pipe.standardError = pipe）
exit code: 0 = 完成, 1 = 完成有失败, 130 = 被 SIGINT 中断
```

### 6.3 config_form
```
python -m core.tools.config_form dump      → stdout JSON: 所有 client + server 字段分组
python -m core.tools.config_form apply --stdin  → 从 stdin 读 JSON，写回 config_client.py / config_server.py
python -m core.tools.config_form apply --field <id> --value <v>  → 单字段写
```

---

## 七、架构图（C++ 端）

```
┌──────────────────────────────────────────────────────────────────┐
│  capswriter.exe (C++20, Direct2D, 无第三方依赖)                    │
│                                                                   │
│  ┌─ WinMain → CapsWriterApp ─────────────────────────────────────┐│
│  │  ├─ RegisterClassExW + CreateWindowExW (860×620 DIP, fixed)   ││
│  │  ├─ SetProcessDpiAwarenessContext(PER_MONITOR_AWARE_V2)       ││
│  │  ├─ ShellCore::find_repository_root() → 定位 root             ││
│  │  ├─ ShellCore::resolve_python()  → python.exe 或 bundled exe  ││
│  │  ├─ tray::TrayController::Create()                            ││
│  │  ├─ batch::BatchController (new, beginPrepare() 启动异步)     ││
│  │  ├─ WndProc → WM_TRAYICON / WM_LBUTTONDOWN / WM_COMMAND ...   ││
│  │  └─ 消息循环 GetMessageW → DispatchMessageW                   ││
│  └───────────────────────────────────────────────────────────────┘│
│                                                                   │
│  ┌─ MainWindow (D2D 自绘 HwndRenderTarget) ──────────────────────┐│
│  │  WM_PAINT → d2d_renderer_.BeginDraw →                          ││
│  │    ├─ DrawWindowBackground (D2D1_COLOR_F 灰色/白)              ││
│  │    ├─ DrawTabHeader (自绘)                                     ││
│  │    │   ├─ Tab 0 "批量转录" ← D2D1_RoundedRectangleGeometry     ││
│  │    │   └─ Tab 1 "设置"                                         ││
│  │    └─ DrawActivePage → BatchWindow 或 SettingsWindow           ││
│  │                                                                ││
│  │  WM_LBUTTONDOWN →                                               ││
│  │    ├─ y < 35 → Tab header hit-test (切 active_page_)           ││
│  │    └─ else → page->DispatchMouseDown(client_point)             ││
│  │                                                                ││
│  │  BatchWindow (D2D 自绘):                                       ││
│  │    Edit + Browse Button → path input                           ││
│  │    6× Checkbox → 参数区                                        ││
│  │    ComboBox + Refresh Button → model picker                    ││
│  │    ComboBox → logLevel picker                                  ││
│  │    Button(开始) + Button(停止) → 控制                          ││
│  │    ProgressBar → 进度条                                        ││
│  │    Ellipse(lamp_color) + TextBlock(readyText) → 信号灯          ││
│  │    ListView(LogEdit) → 滚动日志区                              ││
│  │                                                                ││
│  │  SettingsWindow (D2D 自绘):                                    ││
│  │    Tab 0 Client / Tab 1 Server / Tab 2 Log                      ││
│  │    Edit fields → ConfigBridge dump/apply                       ││
│  └───────────────────────────────────────────────────────────────┘│
│                                                                   │
│  ┌─ tray::TrayController ────────────────────────────────────────┐│
│  │  Shell_NotifyIconW(NIM_ADD, ...) + NIF_ICON | NIF_MESSAGE     ││
│  │  WM_TRAYICON → TrackPopupMenuW (WM_CONTEXTMENU 时)            ││
│  │  WM_COMMAND → 处理菜单动作                                     ││
│  └───────────────────────────────────────────────────────────────┘│
│                                                                   │
│  ┌─ batch::BatchController (核心状态机) ────────────────────────┐│
│  │  持有 1 个或 2 个子进程句柄:                                    ││
│  │    prepare_ (HANDLE) ← start_server.exe or                    ││
│  │                          python -c "prepare_server(...)"       ││
│  │    batch_   (HANDLE) ← batch_transcribe.exe or .py             ││
│  │                                                                ││
│  │  beginPrepare():                                               ││
│  │    1. CreateProcessW (start_server.exe, --prepare)             ││
│  │    2. 匿名管道 Redirected stdout → ReadFile 异步线程           ││
│  │    3. PeekNamedPipe + PortChecker 循环等 ready                  ││
│  │    4. WM_APP_PREPARE_READY → lamp=.green                       ││
│  │                                                                ││
│  │  start():                                                      ││
│  │    1. 端口开了 → ready == true？                               ││
│  │    2. serverMustRestart → beginModelSwitch (stopBackground+probe)││
│  │    3. CreateProcessW (batch_transcribe.exe, args)               ││
│  │    4. busy=true, status="转录中"                               ││
│  │                                                                ││
│  │  stop():                                                       ││
│  │    1. stoppedByUser=true                                       ││
│  │    2. GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, pid)           ││
│  │    3. 0.5s 后 TerminateProcess 兜底                            ││
│  │                                                                ││
│  │  管道线程读 stdout → WM_APP_LOG → BatchWindow::AppendLine       ││
│  │    → ShellCore::plain_log_line() 去 ANSI                        ││
│  │    → StampLine + LogLineVisible 过滤                           ││
│  │    → ProgressLog::edit (原地替换 send/transcribe)               ││
│  │    → updateBatchCount (正则抓 progress 文本)                    ││
│  │    → InvalidateRect → 重绘日志 ListView                        ││
│  └───────────────────────────────────────────────────────────────┘│
│                                                                   │
│  ┌─ config::ConfigBridge ────────────────────────────────────────┐│
│  │  CreateProcessW (python.exe -m core.tools.config_form dump)    ││
│  │    → pipes stdout (JSON) → parse → Edit 字段                    ││
│  │  CreateProcessW (python.exe -m core.tools.config_form apply)   ││
│  │    → pipes stdin (JSON) → WriteFile → WaitForSingleObject      ││
│  └───────────────────────────────────────────────────────────────┘│
│                                                                   │
│  ┌─ shellcore:: (纯函数，1600+ 行从 Swift 翻译) ────────────────┐│
│  │  find_repository_root()                                        ││
│  │  resolve_python()                                              ││
│  │  installed_model_choices()                                     ││
│  │  read_model_choice() / write_model_choice()                   ││
│  │  is_port_open()                                                ││
│  │  prepare_succeeded()                                           ││
│  │  plain_log_line() / stamp_line() / log_line_visible()          ││
│  │  progress::ProgressLog::edit()                                 ││
│  │  progress::update_batch_count()                                ││
│  │  ...                                                           ││
│  └───────────────────────────────────────────────────────────────┘│
└──────────────────────────────────────────────────────────────────┘
         │  CreateProcessW (STARTF_USESTDHANDLES, CREATE_NO_WINDOW)
         ▼
┌──────────────────────────────────────────────────────────────────┐
│  start_server.exe / batch_transcribe.exe / python.exe             │
│  └── core/server/ (ONNX Runtime / MLX / GGUF 引擎工厂)            │
│  └── core/protocol.py (WebSocket JSON 协议：AudioMessage / RecognitionMessage)│
│  └── config_client.py / config_server.py                          │
│  └── models/ (SenseVoice / Qwen3-ASR / Paraformer 权重)           │
└──────────────────────────────────────────────────────────────────┘
```

---

## 八、构建 & 运行

### 8.1 CMake 关键配置

```cmake
cmake_minimum_required(VERSION 3.25)
project(CapsWriterGui VERSION 1.0.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_options(/utf-8 /permissive- /W4 /EHsc)
add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00)
target_link_libraries(capswriter PRIVATE d2d1 dwrite wicodec shcore shell32 ole32 ws2_32)

# Debug 日志开关（写 %TEMP%\capswriter-debug.log）
option(CAPSDEBUG "Enable CAPSDEBUG logging" OFF)
if(CAPSDEBUG)
  target_compile_definitions(capswriter PRIVATE CAPSDEBUG=1)
endif()
```

### 8.2 Python CLI 调用（ProcessManager）

```cpp
// start_server 准备（自动探测 exe 或 python）
if (has("start_server.exe")) {
  CreateProcessW("start_server.exe", "--prepare");
} else {
  CreateProcessW(python_path, "batch_transcribe.py --prepare");
}

// batch_transcribe
std::vector<std::string> args = ShellCore::build_batch_args(target, recursive, splitLong, force, hidden, startServer, stopServer, modelId);
CreateProcessW(exe_path, join(args));

// 停止
GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, pid);
// 0.5s 超时 → TerminateProcess(hProcess, 1);
// 遍历子进程树（CreateToolhelp32Snapshot）→ 过滤掉 start_server → 逐个 TerminateProcess
```

### 8.3 DPI 处理（已实现）

```
SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)
WM_DPICHANGED → SetWindowPos + OnSize + InvalidateRect
所有 DIP → 物理像素换算统一在 MainWindow::ClientPoint() 和控件 Layout() 里做
窗口尺寸固定 860×620 DIP（客户区），用 AdjustWindowRectEx 算外框物理像素
WM_GETMINMAXINFO → min = max → 禁止 resize
```

---

## 九、开发阶段与验收

### 阶段 0：脚手架（✅ 已完成）
CMake + D2D 空窗口 + 固定尺寸 860×620 + DPI 感知 + TabView 自绘 + 托盘占位

### 阶段 1：ProcessManager + ShellCore + 批量窗口（✅ 大部分完成）
- ✅ D2D 自绘控件：StaticText, Button, Checkbox, ComboBox, Edit, ProgressBar, Ellipse(Lamp), ListView, TabView
- ✅ BatchWindow Layout + 所有控件 bounds
- ✅ 托盘 Shell_NotifyIconW + 右键菜单
- ✅ 根目录自动探测 + models/ 扫描
- ✅ start_server / batch_transcribe exe 自动探测（优先 exe，fallback python）
- ✅ CAPSDEBUG 自测 8/8 交互通过

**待完善**：
- [ ] ProcessManager 异步管道读 stdout（当前同步，可能阻塞）
- [ ] ProgressLog 进度解析（send/transcribe 原地替换）
- [ ] 进程停止：GenerateConsoleCtrlEvent + 子进程树遍历 TerminateProcess
- [ ] 信号灯状态流转（red→yellow→green）
- [ ] 窗口关闭对话框 + 记住选择

### 阶段 2：ConfigBridge + SettingsWindow
- [ ] ConfigBridge：CreateProcessW 调 python -m core.tools.config_form dump/apply
- [ ] SettingsWindow D2D 自绘表单
- [ ] 推荐值保护

### 阶段 3：细节打磨
- [ ] 暗色主题 WM_SETTINGCHANGE 响应
- [ ] 动画过渡（DComposition 可选）
- [ ] 窗口记忆大小/位置
- [ ] Windows 10 22H2 + Win11 测试

### 阶段 4：打包
- [ ] zip 解压即用
- [ ] Inno Setup 安装包（可选）

---

## 十、Python 入口文件清单（GUI 调用的全部）

| 文件 | 类型 | GUI 调用方式 | 端口/协议 |
|---|---|---|---|
| `start_server.py` | 服务端 | CreateProcessW | 监听 WebSocket 127.0.0.1:6016 |
| `batch_transcribe.py` | 批量转录 | CreateProcessW，直接生成 .srt/.txt/.json | 读 config_client.py → 自动连 6016 |
| `config_client.py` | 客户端配置 | 文件读写（或 config_form dump/apply） | 无端口，纯文件 |
| `config_server.py` | 服务端配置 | 文件读写（或 config_form dump/apply） | 无端口，纯文件 |
| `core/tools/config_form.py` | 配置桥接 | `python -m core.tools.config_form dump \| apply` | 无端口，stdin/stdout |
| `core/protocol.py` | 协议定义 | **不动**（DictationController 用） | WebSocket JSON |
| `core/server/app.py` | 服务端核心 | **不动**（start_server.py 调用） | WebSocket |

**识别引擎、听写客户端、快捷键、上屏** —— 全部留在 Python 里，GUI 完全不碰。

---

## 十一、风险与应对

| 风险 | 影响 | 应对 |
|---|---|---|
| Direct2D 自绘控件开发量比预期大 | 阶段 1 延误 | 只实现所需的 10 个控件，不做通用控件库；参考 Pulse |
| 管道读 stdout 阻塞 UI | 窗口不响应 | 必须异步：CreateFile OVERLAPPED + IOCP 或单独线程 + PostMessage |
| Python 后端进程异常退出 | GUI 卡死 | ProcessManager 析构必须 CloseHandle + TerminateProcess 兜底 |
| CMake 跨平台 | macOS/clang 无法编译 Windows SDK | 全部 MSVC + Windows SDK API，不写跨平台代码 |
| DPI 感知导致坐标乘错 | 控件错位 / 点击无效 | CAPSDEBUG=1 自测窗口，坐标 DIP ↔ 物理像素统一在 ClientPoint/Layout 换算 |
| 关闭对话框 + 记住选择 | Swift 用 NSAlert + NSButton | C++ 用 MessageBoxW（简化版，够用） |
| 进程树遍历 | Swift 用 /bin/ps | C++ 用 CreateToolhelp32Snapshot + Process32First/Next |
| SIGINT/SIGKILL | Swift 直接 kill() | C++ GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT) + TerminateProcess |
