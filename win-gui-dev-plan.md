# Windows 原生 GUI 开发计划

## 背景

macOS 分支使用 SwiftUI + AppKit 实现了完整的桌面 GUI（菜单栏、批量转录窗口、设置页面）。Windows 端目前只有命令行 + pystray 托盘，没有原生 GUI。

**目标**：参考 [jimmgreen/pulse](https://github.com/jimmgreen/pulse) 的技术栈（C++20 + Win32 API + Direct2D + DirectComposition + DirectWrite），为 Windows 构建**原生 C++ GUI 外壳**，以子进程方式调用现有的 Python 后端（start_server / batch_transcribe），完全不动核心识别引擎。

## 技术选型

| 层级 | 选择 | 理由 |
|---|---|---|
| **语言** | C++20 | 与 Pulse 一致，Win32/D2D 原生绑定 |
| **UI 框架** | 无（自绘 Win32 + Direct2D） | Pulse 路线：纯原生，无 Qt/ImGui/Electron 依赖 |
| **文字渲染** | DirectWrite | Pulse 默认方案，Windows 10+ 自带 |
| **合成动画** | DirectComposition | 层合成、平滑过渡 |
| **构建** | CMake 3.25+ | Pulse 方案，MSVC 工具链 |
| **编译** | MSVC (Visual Studio 2022 v143) | Pulse 明确要求 MSVC，Windows SDK |
| **打包** | 无额外工具，CMake install | 纯原生 exe + Python 后端 |

**不引入**：Qt、wxWidgets、Dear ImGui、Electron、CEF、WinUI 3、C# WPF/MAUI —— 全部排除。

## 构建策略：GitHub Actions Windows Runner 远程编译

### 为什么不在 macOS 上交叉编译

Win32 + D2D + DWrite + DirectComposition 是 Windows SDK 专属 API，头文件 (`d2d1.h` / `dwrite.h` / `ShellScalingApi.h`) 和导入库 (`d2d1.lib` / `dwrite.lib` / `shell32.lib`) 都是 Windows 二进制格式，macOS 上 clang/MinGW 不完整支持。Pulse CMake 明确写死：

```cmake
if(NOT MSVC)
    message(FATAL_ERROR "Pulse requires MSVC (Windows SDK / D2D / NT API)")
endif()
```

这条路径直接照搬。

### 本机（macOS）能做什么

| 能做 | 不能做 |
|---|---|
| 写 C++ 源码 + CMakeLists.txt | 不能 `cmake -B build -G Ninja && cmake --build build`（configure 就找不到 Windows SDK） |
| 在 VS Code 里用 C/C++ 插件做语法高亮和 clang-tidy（需配置 compile_commands.json 指向 Windows 目标） | 不能产出 `.obj` / `.exe` |
| 跑 Python 单元测试（`python -m unittest` 覆盖后端逻辑） | 不能测试 D2D 渲染、窗口创建、托盘 |
| 提交 PR / push 触发 CI | 不能本地 debug D2D 渲染 bug |

### CI 链路（正式）

```
.git/workflows/build-win.yml
    │
    ├── build-cpp (windows-latest)
    │   ├─ ilammy/msvc-dev-cmd@v1  →  初始化 MSVC v143 + Windows SDK
    │   ├─ cmake -B build -G "Visual Studio 17 2022" -A x64
    │   ├─ cmake --build build --config Release
    │   └─ artifacts: build/Release/CapsWriter.exe
    │
    └── test-python (ubuntu-latest / macos-latest)
        └─ python -m unittest discover  →  覆盖后端逻辑（已存在）
```

每次 push 到 `win` 分支、每次 PR 到 `win` 分支、打 tag 时自动触发。Release tag 时 CI 额外打包 zip 上传到 GitHub Releases。

### 本地开发反馈循环

```
写 C++ 代码 → git commit → git push
               ↓
        GitHub Actions 自动编译
               ↓
        Artifact 下载 exe → Windows 真机运行
               ↓
        发现 bug → 回到第一步修 C++
```

### 与 macOS 外壳的构建对称性

| | macOS 外壳 (Swift) | Windows 外壳 (C++) |
|---|---|---|
| 构建机 | **本机 Mac**（Xcode + Swift） | **GitHub Actions windows-latest** |
| CI 产物 | 可选 `.app` 打 dmg | `.exe` 直接下载 |
| 后端 | PyInstaller 打 start_server.exe | 同左（共用，macOS 也 PyInstaller 打） |

两边后端（Python）打包方式完全一样，不区分平台。

## 架构

```
┌──────────────────────────────────────────────────┐
│  CapsWriter.exe (C++ GUI 外壳)                    │
│  ┌─────────────────────────────────────────────┐ │
│  │  Win32 Window (CreateWindowExW)             │ │
│  │  ├─ Direct2D Renderer (HWND 目标)           │ │
│  │  ├─ DirectWrite TextFactory                 │ │
│  │  ├─ DirectComposition VisualTree            │ │
│  │  │                                           │ │
│  │  │  TabView → BatchWindow / SettingsPage    │ │
│  │  │  TrayIcon (Shell_NotifyIconW)            │ │
│  │  │  DragDrop (IDropTarget)                  │ │
│  │  │                                           │ │
│  │  ├─ ProcessManager → 启动/停止子进程        │ │
│  │  │   └─ CreateProcessW + 匿名管道读 stdout  │ │
│  │  ├─ PortChecker → 127.0.0.1:6016 探测       │ │
│  │  │                                           │ │
│  └─────────────────────────────────────────────┘ │
│                                                    │
│  系统托盘 (Shell_NotifyIconW)                      │
│  └─ WM_TRAYICON 消息路由                          │
└──────────────────────────────────────────────────┘
         │  CreateProcessW
         ▼
┌──────────────────────────────────────────────────┐
│  start_server.exe  (Python + PyInstaller)         │
│  batch_transcribe.exe  (Python + PyInstaller)     │
│  config_client.py / config_server.py              │
│  core/server/ (MLX / ONNX / GGUF)                 │
│  core/client/ (听写 / 快捷键 / 上屏)              │
└──────────────────────────────────────────────────┘
```

**与 macOS Swift 外壳的对应关系**：

| Swift 模块 | C++ 对应 | 职责 |
|---|---|---|
| `CapsWriterMain` AppDelegate | `WinMain` → `CapsWriterApp` | 进程入口、窗口创建、消息循环 |
| `BatchModel.swift` | `BatchController` | 进程管理、端口探测、模型切换 |
| `BatchWindowView.swift` | `BatchWindow` (D2D) | 批量转录窗口渲染 |
| `ConfigStore.swift` | `ConfigBridge` (→ Python) | 配置读写，调用 `config_form.py` |
| `SettingsPage.swift` | `SettingsWindow` (D2D) | 表单渲染 |
| `DictationController.swift` | **不动**（Python 端已有） | 听写逻辑留在 Python 客户端 |
| `Permissions.swift` | `WinApi` 简化 | 只展示状态，不弹权限 |
| `main.swift` 托盘菜单 | `TrayController` | Shell_NotifyIconW |

## macOS 功能清单 → Windows C++ 映射

| macOS 功能 | Swift 实现 | Windows C++ 实现 | 优先级 |
|---|---|---|---|
| 菜单栏图标 | `NSStatusItem` (AppKit) | `Shell_NotifyIconW` + `NIM_ADD` | P0 |
| 托盘菜单 | `NSMenu` / `menuWillOpen` | `TrackPopupMenuW` (WM_CONTEXTMENU) | P0 |
| 批量转录窗口 | `BatchWindowView` (SwiftUI) | Direct2D 自绘窗口 | P0 |
| 模型选择器 | `Picker` + `refreshModels()` | D2D ComboBox + 扫描 models/ | P0 |
| 实时日志 | `TerminalLogView` + 进程 stdout | `CreateProcessW` + 匿名管道 + D2D TextBlock | P0 |
| 信号灯 | SwiftUI Circle fill | D2D Ellipse + ID2D1SolidColorBrush | P0 |
| 进度条 | SwiftUI ProgressView | D2D Rectangle + fill | P0 |
| 设置页面 | `SettingsPage` + ConfigStore | D2D 表单 + Python config_form | P1 |
| 文件拖放 | `.onDrop(of: .fileURL)` | `IDropTarget` COM 接口 | P1 |
| 关闭对话框 | `NSAlert` | `MessageBoxW` 或 D2D Dialog | P1 |
| 关于窗口 | `NSApp.orderFrontStandardAboutPanel` | 小型 D2D Window | P2 |
| 热词 / 日志目录打开 | `NSWorkspace.open(url)` | `ShellExecuteW` | P2 |
| 窗口记忆关闭行为 | 读写 `logs/batch_window_close.txt` | C++ 直接 ReadFile / WriteFile | P1 |

## 阶段划分

### 阶段 0：脚手架与基础设施（不产生用户可见功能）

**目标**：建立 CMake 工程，编译出最小可运行的 D2D 自绘窗口，验证整个工具链。

**任务**：
- [ ] 建 `win32/CapsWriter/` 目录，写 `CMakeLists.txt`（参考 Pulse：MSVC_RUNTIME_LIBRARY MultiThreaded、/utf-8、/W4、WIN32_LEAN_AND_MEAN）
- [ ] 写 `src/main.cpp`：`WinMain` → `CapsWriterApp::Initialize()` → 消息循环
- [ ] 写 `src/renderer/d2d_renderer.cpp`：`ID2D1Factory` → `ID2D1HwndRenderTarget` → `IDWriteFactory`
- [ ] 写 `src/window/main_window.cpp`：`RegisterClassExW` + `CreateWindowExW`，WM_PAINT 里 Clear + DrawText
- [ ] 写 `src/tray/tray.cpp`：`Shell_NotifyIconW` + 右键菜单占位
- [ ] CMake configure + build，产出 `CapsWriter.exe`，运行后能显示一个绘制了 "CapsWriter" 文字的空窗口

**验收**：Visual Studio 2022 打开 CMake 工程 → Build → 运行 → 看到黑色背景 + 白色 "CapsWriter" 文字的 860×620 窗口。

**CMake 关键配置**（参考 Pulse）：
```cmake
cmake_minimum_required(VERSION 3.25)
project(CapsWriterGui VERSION 1.0.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_options(/utf-8 /permissive- /W4 /EHsc)
add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00)
# 链接 D2D/DW/WIC/SHCORE
target_link_libraries(capswriter PRIVATE d2d1 dwrite wicodec shcore shell32 ole32)
```

---

### 阶段 1：进程桥接 + 托盘 + 批量窗口（P0 核心）

**目标**：C++ GUI 能拉起 Python 子进程，实时显示日志，控制转录流程。

#### 1.1 Python 进程桥接（ProcessManager）

对应 Swift 的 `BatchModel::launchPrepare` / `launchBatch` / `signalRunning`：

```
ProcessManager
├─ CreateProcessW (start_server.exe / batch_transcribe.exe)
│   ├─ 匿名管道 (SECURITY_ATTRIBUTES + CreatePipe)
│   ├─ Redirect stdout / stderr 到管道
│   ├─ CREATE_NO_WINDOW 隐藏控制台
│   └─ CloseHandle(hProcess) 在析构时
├─ ReadFile 异步线程 → PostMessage 到 UI 线程 WM_APP_LOG
├─ GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, pid) → 优雅停止
├─ TerminateProcess → 强制停止
└─ GetExitCodeProcess → 查询是否结束
```

**Python 后端的调用方式**（对应 Swift `prepareLaunch` / `batchLaunch`）：

```cpp
// 准备服务端（对应 swift prepareLaunch）
CreateProcessW(nullptr,
    L"start_server.exe",   // 或 python start_server.py
    nullptr, nullptr, FALSE,
    CREATE_NO_WINDOW,
    nullptr, working_dir.c_str(),
    &si, &pi);

// 启动批量转录（对应 swift batchLaunch）
// 命令行: batch_transcribe.exe D:\videos --model sensevoice
```

**端口探测**（对应 Swift `tcpPortOpen`）：
```cpp
SOCKET s = socket(AF_INET, SOCK_STREAM, 0);
connect(s, ...);  // 400ms timeout
// 成功 = 服务端已在运行
```

#### 1.2 系统托盘

对应 Swift `buildStatusItem` / `menuWillOpen`：

```cpp
// 托盘创建
NOTIFYICONDATAW nid = {};
nid.cbSize = sizeof(nid);
nid.hWnd = hwnd;
nid.uID = 1;
nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
nid.uCallbackMessage = WM_TRAYICON;
nid.hIcon = LoadIconW(...);  // 或动态创建
Shell_NotifyIconW(NIM_ADD, &nid);

// WM_TRAYICON 处理
// 左键 → ShowWindow(SW_SHOW)
// 右键 → TrackPopupMenuW
```

**托盘菜单**（对应 Swift `statusMenu`）：
```
显示主窗口
关于 CapsWriter
─────────────
听写：按住 CapsLock 说话
麦克风：已就绪 / 未就绪
─────────────
打开日志目录          → ShellExecuteW("open", path)
打开热词文件          → ShellExecuteW("open", file)
下次关闭再询问        → Checkbox, WM_COMMAND
─────────────
退出                  → TerminateProcess
```

#### 1.3 批量转录窗口（Direct2D 自绘）

对应 Swift `BatchWindowView`：

```
┌──────────────────────────────────────────────────────────┐
│ 地址  [__________________Browse____________________]   │  ← 自绘 Edit + 自绘 Button
├─ 参数 ───────────────────────────────────────────────────┤
│ ☑ 包含子文件夹  ☑ 长文件先切开  ☐ 已有字幕也重做  ...     │  ← 自绘 Checkbox
├──────────────────────────────────────────────────────────┤
│ 模型 [SenseVoice Small ▼] [刷新]  日志 [INFO ▼]        │  ← 自绘 ComboBox + Button
├──────────────────────────────────────────────────────────┤
│ [开始转录] [停止转录]  当前 0 / 总计 0  ██████  空闲    │  ← ProgressBar + Button
├──────────────────────────────────────────────────────────┤
│ ● Ready                                                  │  ← 自绘 Ellipse (color state)
├──────────────────────────────────────────────────────────┤
│ ┌─────────────────────────────────────────────────────┐ │
│ │ [INFO] 准备服务端...                                │ │
│ │ [WARNING] ...                                       │ │  ← IDWriteTextLayout + Scroll
│ │ [ERROR] ...                                         │ │
│ └─────────────────────────────────────────────────────┘ │
└──────────────────────────────────────────────────────────┘
```

**控件实现**（全部 Direct2D 自绘，不依赖 Win32 原生控件）：

| 控件 | D2D 实现 |
|---|---|
| 静态文本 | `IDWriteTextFormat` + `IDWriteTextLayout` → `DrawTextLayout` |
| 按钮 | `ID2D1RoundedRectangleGeometry` → `FillGeometry` + `DrawGeometry` |
| 文本输入框 | D2D Rectangle + caret + `WM_CHAR` 处理 |
| Checkbox | D2D Rectangle + D2D PathGeometry（勾形） |
| ComboBox | 主按钮 + 下拉 ListBox（独立弹出窗口 or 同窗口覆盖层） |
| ProgressBar | 背景 Rectangle + 填充 Rectangle |
| 信号灯 | D2D Ellipse + SolidColorBrush（红/黄/绿切换） |
| 滚动日志 | `IDWriteTextLayout` 多行 + 垂直偏移 |
| TabView | 自绘 TabHeader + 页面切换 |

**为什么不全用原生 Win32 控件？**

Pulse 的理由：原生控件风格在 Windows 10/11 上差异大、主题不一致、绘制性能差。我们要做的窗口控件数量有限（估计 15-20 种），D2D 自绘一次到位，颜色、圆角、动画完全可控。而且 D2D 自绘控件可以放进 DirectComposition 的 VisualTree 里做平滑过渡（比如 Tab 切换淡入淡出）。

#### 1.4 日志解析（对应 Swift ShellCore）

从 `CreateProcessW` 管道读出来的原始 stdout，需要解析成显示：

```cpp
// 与 Swift ShellCore.swift 完全同逻辑
std::string plain_log_line(std::string_view line);  // 去 ANSI 转义码
ProgressEdit progress_edit(std::string_view line);  // send/transcribe 原地替换
bool prepare_succeeded(std::string_view output);    // 最后一行是 "ready ..."
```

这些函数在 Swift 里是纯字符串处理，C++ 可以逐行翻译实现。

#### 1.5 文件拖放

对应 Swift `.onDrop(of: .fileURL)`：

```cpp
// 注册 IDropTarget
class DropTarget : public IDropTarget {
    STDMETHODIMP DragEnter(IDataObject*, DWORD, POINTL, DWORD*);
    STDMETHODIMP DragOver(DWORD, POINTL, DWORD*);
    STDMETHODIMP DragLeave();
    STDMETHODIMP Drop(IDataObject*, DWORD, POINTL, DWORD*);
};
RegisterDragDrop(hwnd, static_cast<IDropTarget*>(&drop_target));
```

#### 1.6 关闭行为（对应 Swift `windowShouldClose`）

```cpp
// 首次关闭弹 MessageBoxW：缩小到托盘 / 退出 / 取消
// 勾选"记住我的选择" → WriteFile("logs/batch_window_close.txt", choice)
// 后续读文件 → 直接执行记住的行为
```

**验收**：
- `CapsWriter.exe` 双击能启动并显示 860×620 的主窗口
- 托盘图标在任务栏右下角
- 点"开始转录" → GUI 拉起 start_server → 端口就绪后变绿灯 → 点开始转录 → GUI 再拉起 batch_transcribe → 日志实时滚动
- 信号灯正常变化，进度条随文件前进
- 关窗口 → 弹对话框 → 选缩小到托盘 → 从托盘右键"显示主窗口"能回来

---

### 阶段 2：设置页面（P1）

**目标**：图形化编辑 `config_client.py` / `config_server.py`。

#### 2.1 架构：Python 桥接层

C++ GUI 不解析 `config_client.py`，而是启动一个短生命周期的 Python helper：

```
CapsWriter.exe ──CreateProcessW──→ config_form.exe dump
                                       │ 读 config_client.py
                                       │ 读 config_server.py
                                       ▼
                                  JSON stdout → C++ parse
```

或者直接 embed Python（更复杂，暂不推荐），用短生命周期进程更干净：

```cpp
// 读取配置
CreateProcessW(nullptr, L"python.exe -m core.tools.config_form dump", ...)
// stdout 是 JSON

// 写入配置
CreateProcessW(nullptr, L"python.exe -m core.tools.config_form apply", ..., JSON_data_stdin)
```

Swift 的 `ConfigStore.swift` 就是这么做的（`Process` + `-m core.tools.config_form dump/apply`），C++ 端照搬。

#### 2.2 D2D 表单渲染

```
┌──────────┬────────────────────────────────────────────┐
│ TabView  │ 现在这样跑                                  │
│  client  │ ────────────────────────────────────────── │
│  server  │ 版本、服务端地址、快捷键 ...                │
│          │ [写入配置]                                  │
│          │ ────────────────────────────────────────── │
│          │ GroupBox("连接")                           │
│          │   addr [127.0.0.1]                         │
│          │   port [6016]                              │
│          │ GroupBox("快捷键")                         │
│          │   key        [caps_lock]     (recommended) │
│          │   hold_mode   [✓]             (recommended) │
│          │ ...                                        │
│          │ ────────────────────────────────────────── │
│          │ 日志                                       │
│          │ [TextLayout 多行只读 + 滚动]               │
└──────────┴────────────────────────────────────────────┘
```

**控件复用**：阶段 1.3 已经实现了自绘 Text / Edit / Checkbox / Button / GroupBox，这里直接复用。

**推荐值保护**：
- 推荐值字段背景略灰（浅灰矩形覆盖层 + 半透明 → 或在 label 旁边加锁图标）
- 双击 label → 弹 MessageBoxW 确认 → 解锁后恢复白底
- 保存时跳过未解锁的推荐字段

**日志区域刷新**：每 5 秒 CreateProcessW 读文件尾部（对应 Swift `ConfigStore.reloadLogs`）。

**验收**：
- client / server 两个 Tab 能正常读写所有配置
- 推荐值保护生效
- 修改保存后 config 文件更新
- 日志区域自动刷新

---

### 阶段 3：细节打磨（P1）

| 功能 | 实现 |
|---|---|
| DPI 感知 | `SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)` |
| 暗色主题 | D2D 换颜色集（Pulse 有 LightTheme / DarkTheme），WM_SETTINGCHANGE 切换 |
| 窗口阴影 | DWM（Desktop Window Manager）的 DWMWA_NCRENDERING_POLICY |
| 动画过渡 | DirectComposition VisualTree：Tab 切换淡入淡出、信号灯颜色平滑过渡 |
| 高 DPI 文字 | DirectWrite 自动处理 |
| 窗口记忆大小/位置 | 读写 `logs/window_geometry.json` |

---

### 阶段 4：打包与发布

**目标**：产出用户可双击运行的 CapsWriter 安装包/zip。

#### 4.1 构建方式

```powershell
# Windows 开发机上：
git clone https://github.com/<user>/CapsWriter-Offline.git
cd CapsWriter-Offline/win32/CapsWriter
cmake -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
# 产出: build/Release/CapsWriter.exe
```

#### 4.2 打包目录

```
CapsWriter/
├─ CapsWriter.exe          ← C++ GUI 外壳 (D2D, ~1-3MB)
├─ start_server.exe        ← Python + PyInstaller
├─ batch_transcribe.exe    ← Python + PyInstaller
├─ config_client.py
├─ config_server.py
├─ core/                   ← Python 源码 (或 PyInstaller 收集)
├─ models/
│  ├─ SenseVoiceSmall/
│  ├─ Qwen3-ASR-1.7B-8bit/  (或其他)
│  └─ ...
├─ LLM/
├─ docs/
├─ assets/icon.ico
└─ logs/
```

C++ exe 本身极轻（纯 D2D）。体积主要来自 PyInstaller 打包的 Python 后端（`start_server.exe` + `batch_transcribe.exe`）和模型权重 —— 这部分与现有 macOS 打包体量一致。

#### 4.3 PATH 处理

双击 exe 时 PATH 可能不含 ffmpeg。C++ 启动时写入子进程环境：
```cpp
// 复制当前进程环境 → 追加常见路径
SetEnvironmentVariableW("PATH", common_paths + ";" + current_path, TRUE);
// 再 CreateProcessW
```

#### 4.4 分发

- **zip 解压即用**：最省事，开发早期首选
- **Inno Setup / WiX 安装包**：后期考虑

**验收**：
- Visual Studio 构建 → zip → 解压到干净 Windows 11 → 双击 CapsWriter.exe → 主窗口正常显示
- 拖文件 → 批量转录正常
- 关闭窗口缩到托盘 → 从托盘还原
- 卸载：直接删文件夹（无注册表污染，无 MSVC runtime 依赖 —— MultiThreaded 静态链接）

---

## 代码组织

### 新增目录结构

```
win32/
├─ CapsWriter/
│  ├─ CMakeLists.txt
│  ├─ cmake/
│  │  └─ capswriter_version.h.in
│  ├─ src/
│  │  ├─ main.cpp                       // WinMain 入口
│  │  ├─ app/
│  │  │  ├─ capswriter_app.cpp          // 应用初始化、消息路由
│  │  │  └─ capswriter_app.h
│  │  ├─ renderer/
│  │  │  ├─ d2d_renderer.cpp            // ID2D1Factory + HwndRenderTarget
│  │  │  ├─ d2d_renderer.h
│  │  │  ├─ text_renderer.cpp           // IDWriteFactory + TextLayout
│  │  │  └─ text_renderer.h
│  │  ├─ theme/
│  │  │  ├─ theme.cpp                   // LightTheme / DarkTheme 颜色集
│  │  │  └─ theme.h
│  │  ├─ window/
│  │  │  ├─ main_window.cpp             // 主窗口类 + 子窗口管理
│  │  │  ├─ main_window.h
│  │  │  ├─ batch_window.cpp            // 批量转录窗口内容
│  │  │  ├─ batch_window.h
│  │  │  ├─ settings_window.cpp         // 设置页面
│  │  │  ├─ settings_window.h
│  │  │  └─ about_dialog.cpp            // 关于对话框
│  │  ├─ controls/                      // 自绘 D2D 控件
│  │  │  ├─ button.cpp
│  │  │  ├─ edit.cpp                    // 文本输入框
│  │  │  ├─ checkbox.cpp
│  │  │  ├─ combobox.cpp
│  │  │  ├─ tabview.cpp
│  │  │  ├─ listview.cpp               // 滚动日志
│  │  │  └─ progress_bar.cpp
│  │  ├─ tray/
│  │  │  ├─ tray_controller.cpp         // Shell_NotifyIconW
│  │  │  ├─ tray_controller.h
│  │  │  └─ tray_menu.cpp
│  │  ├─ process/
│  │  │  ├─ process_manager.cpp         // CreateProcessW + 管道
│  │  │  ├─ process_manager.h
│  │  │  ├─ pipe_reader.cpp             // 异步读 stdout
│  │  │  └─ port_checker.cpp            // connect() 探测
│  │  ├─ config/
│  │  │  ├─ config_bridge.cpp           // 调 Python config_form
│  │  │  └─ config_bridge.h
│  │  ├─ ui/
│  │  │  ├─ drag_drop.cpp               // IDropTarget
│  │  │  └─ dialogs.cpp                 // MessageBoxW 封装
│  │  └─ shellcore/                     // 从 Swift ShellCore 翻译过来的工具函数
│  │     ├─ shellcore.cpp
│  │     ├─ shellcore.h
│  │     └─ progress.cpp                // 进度解析
│  ├─ third_party/                      // 空 —— 纯 Win32 SDK，无第三方库
│  └─ resources/
│     ├─ icon.rc
│     └─ CapsWriter.ico
```

### 修改的现有文件

| 文件 | 改动 |
|---|---|
| `build.spec` / `build-client.spec` | 增加一个 `CapsWriter.exe` 收集目录（可选：PyInstaller 也打 C++ 外壳？或分开 zip） |
| （没有其他） | Python 核心逻辑不动：`core/server/`、`core/client/`、`core/tools/config_form.py`、`batch_transcribe.py` 全部原样 |

### 完全不动

- `core/server/` — MLX / ONNX / GGUF / 引擎工厂
- `core/client/` — 听写、快捷键、上屏
- `core/tools/config_form.py` — C++ 通过 CreateProcessW 调用它
- `core/protocol.py` — WebSocket 协议
- `batch_transcribe.py` — 批量转录脚本
- `start_server.py` — 服务端入口

## ShellCore 工具函数 Swift → C++ 对照

这些函数在 Swift ShellCore.swift 里是纯算法，C++ 端逐行翻译：

| Swift 函数 | C++ 函数 | 实现方式 |
|---|---|---|
| `tcpPortOpen` | `port_checker.cpp::is_port_open()` | `socket(AF_INET)` + `connect` + 400ms timeout |
| `prepareSucceeded` | `shellcore.cpp::prepare_succeeded()` | 取最后一行 `hasPrefix("ready ")` |
| `plainLogLine` | `shellcore.cpp::plain_log_line()` | 正则去 ANSI `\x1b[...m` 码 |
| `progressEdit` / `ProgressLog` | `progress.cpp::progress_edit()` | 同进度类型原地 replace，分子变小则 append |
| `stripTrailingPunctuation` | `shellcore.cpp::strip_trailing_punctuation()` | 短于阈值 + 末尾在 marks 里 → 去掉最后字符 |
| `classifyDictation` | `shellcore.cpp::classify_dictation()` | duration/peak/text 三分支判断 |
| `dictationStatus` | `shellcore.cpp::dictation_status_string()` | 四个 switch case |
| `installedModelChoices` | `shellcore.cpp::installed_model_choices()` | `FindFirstFileW` + 检查 models/ 目录 |
| `readModelChoice` / `writeModelChoice` | `shellcore.cpp::read_model_choice()` / `write_model_choice()` | 正则读写 config_server.py 的 model_type + qwen_mlx_variant |
| `resolveClose` | `shellcore.cpp::resolve_close()` | saved → prompt → stay 三分支 |
| `logShouldFollow` | `shellcore.cpp::log_should_follow()` | distance_from_bottom <= 36 |
| `iso8601` | `shellcore.cpp::iso8601_now()` | strftime 或 std::format |

**不用翻译的**：SwiftUI 绑定、Combine、Swift Foundation —— 这些 C++ 没有，直接换成 `std::string` / `std::vector` / Windows API。

## 自绘控件清单（阶段 1 + 阶段 2 全部所需）

| 控件 | D2D 实现要点 | Pulse 参考 |
|---|---|---|
| StaticText | DrawTextLayout | `pulse_text` + D2D |
| Button | RoundedRectangle + mouse hover/click state | Pulse 工具栏按钮 |
| Edit (单行) | DrawTextLayout + WM_CHAR + caret blink + 选中高亮 | Pulse 地址栏 |
| Checkbox | 小 Rectangle + 勾形 PathGeometry | Pulse 工具栏开关 |
| ComboBox | 按钮 + 下拉 ListBox 弹出窗口 | Pulse 视图切换 |
| TabView | TabHeader 行 + 内容区 + 切换淡入淡出 | Pulse 标签页 |
| ProgressBar | 背景 Rectangle + 填充 Rectangle | Pulse 底部进度 |
| RadioButton | Circle + 实心 Circle + 勾形 | Pulse 过滤器选项 |
| GroupBox | 描边 Rectangle + 标题 TextLayout | Pulse 设置分区 |
| ScrollView | 内容 + 垂直偏移 + 滚动条 | Pulse 文件列表 |
| ScrollBar | Rectangle + thumb Rectangle + WM_MOUSEWHEEL | Pulse 滚动条 |
| DropTarget | IDropTarget COM 接口 | Pulse 拖放 |

**控件不需要覆盖**：列表选择器、树形、富文本 —— CapsWriter 的 UI 里没有这些。

## 开发顺序建议

```
阶段 0: CMake + D2D 空窗口 + 托盘         ← 独立完成，不依赖 Python
   │
阶段 1: ProcessManager + 批量窗口         ← 核心功能闭环
   │    1.1 ShellCore 工具函数 (C++)
   │    1.2 ProcessManager + pipe
   │    1.3 TrayController + 菜单
   │    1.4 BatchWindow 自绘 + 所有控件
   │    1.5 端口探测 + 信号灯 + 日志
   │    1.6 IDropTarget 拖放
   │    1.7 关闭对话框 + 窗口记忆
   │
阶段 2: ConfigBridge + SettingsWindow     ← 独立页面
   │    2.1 config_form.py dump/apply 桥接
   │    2.2 SettingsWindow 自绘表单
   │    2.3 推荐值保护 + 日志尾显示
   │
阶段 3: DPI + 主题 + 动画                 ← 打磨
   │
阶段 4: 打包 zip                          ← 最后
```

## 验收清单

- [ ] Windows 11 上 Visual Studio 2022 + CMake 3.25 构建成功
- [ ] `CapsWriter.exe` 是纯 C++ D2D 程序，不 import Python
- [ ] 双击 exe 显示 860×620 主窗口
- [ ] 系统托盘图标在任务栏右下，右键菜单完整
- [ ] 批量转录：拖文件/选路径 → 开始 → 实时日志 → 停止中断
- [ ] 信号灯正常红→黄→绿
- [ ] 设置页面：读 config_client/server → 编辑 → 写回生效
- [ ] 推荐值有保护机制（双击解锁）
- [ ] 关闭行为：首次弹对话框，记住选择生效
- [ ] DPI 150% / 200% 下字体和布局正常
- [ ] 暗色主题（WM_SETTINGCHANGE 响应）
- [ ] 打包 zip 解压到干净 Windows 能直接运行
- [ ] Python 核心逻辑完全不动，`python batch_transcribe.py` 继续可用

## 与 macOS 外壳的对称性

```
macOS:  CapsWriter.app (Swift)  → start_server (Python)  ←→  WebSocket 听写
                                → batch_transcribe.py     ←  日志 stdout

Windows: CapsWriter.exe (C++)   → start_server.exe (PyInstaller)
                                → batch_transcribe.exe (PyInstaller)
```

两边外壳都只负责 **窗口 / 托盘 / 进程管理 / 配置读写**。识别、听写、快捷键、模型 —— 全部在 Python 里，跨平台共用。

## 风险与应对

| 风险 | 影响 | 应对 |
|---|---|---|
| Direct2D 自绘控件开发量比预期大 | 阶段 1 延误 | 只实现所需的 12 个控件，不做通用控件库；参考 Pulse 源码 |
| MSVC 工具链在 macOS 上无法验证 | CI 不能覆盖 C++ 代码 | 用 GitHub Actions + windows-latest runner；Python 逻辑继续在 Mac 上测 |
| D2D 自绘 vs 原生控件交互（IME、无障碍） | 中文输入法不可用 | Edit 控件的 WM_IME_STARTCOMPOSITION / WM_IME_ENDCOMPOSITION 要处理；参考 Pulse 或用原生 EDIT 控件 + 自绘混搭 |
| Windows 10 vs 11 D2D 行为差异 | 渲染异常 | _WIN32_WINNT 设 0x0A00；测试 Win10 22H2 + Win11 24H2 |
| Python 后端进程异常退出 | GUI 卡死 | ProcessManager 析构时必须 CloseHandle + TerminateProcess 兜底 |
| 管道读 stdout 阻塞 UI | 窗口不响应 | 异步读（CreateFile OVERLAPPED 或单独线程 + PostMessage） |
| CMake 3.25 不够新 | Configure 失败 | 用 Windows SDK 自带的 CMake，或下载最新版 |
