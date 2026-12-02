# CapsWriter-Offline

![demo](assets/demo.png)

> **按住 CapsLock（Mac 上是右 Option）说话，松开就上屏。就这么简单。**

**CapsWriter-Offline** 是一个**完全离线**语音输入工具。Windows 用 DirectML。Apple Silicon 从源码跑，识别走 MLX / Metal。

## ✨ 核心特性

-   **语音输入**：按住 `CapsLock键` 或 `鼠标侧键X2` 说话，松开即输入，超低延迟，默认去除末尾逗句号。支持对讲机模式和单击录音模式。
-   **文件转录**：音视频文件往客户端 exe 一丢，字幕 (`.srt`)、文本 (`.txt`)、时间戳 (`.json`) 统统都有。
-   **数字 ITN**：自动将「十五六个」转为「15~16个」，支持各种复杂数字格式。
-   **热词替换**：在 `hot.txt` 记下偏僻词，通过音素模糊匹配，相似度大于阈值则强制替换。
-   **正则替换**：在 `hot-rule.txt` 用正则或简单等号规则，精准强制替换。
-   **LLM 角色**：预置了润色、小助理等角色，当识别结果的开头匹配任一角色名字时，将交由该角色处理。
-   **托盘菜单**：右键托盘图标即可添加热词、复制结果、清除LLM记忆。
-   **C/S 架构**：服务端与客户端分离，虽然 Win7 老电脑跑不了服务端模型，但最少能用客户端输入。
-   **日记归档**：按日期保存你的每一句语音及其识别结果。
-   **录音保存**：所有语音均保存为本地音频文件，隐私安全，永不丢失。

**CapsWriter-Offline** 的精髓在于：**完全离线**（不受网络限制）、**响应极快**、**高准确率** 且 **高度自定义**。我追求的是一种「如臂使指」的流畅感，让它成为一个专属的一体化输入利器。无需安装，一个U盘就能带走，随插随用，保密电脑也能用。

以下为支持的模型：

| 引擎名 | 准确性 | 速度 | 格式 | 显卡加速 |
|------|-------|------|------|---------|
| Paraformer | ★★★☆☆ | ★★★★★ | ONNX | ❌ |
| SenseVoice-Small | ★★★☆☆ | ★★★★★ | ONNX | ✅ |
| Fun-ASR-Nano | ★★★★☆ | ★★★★☆ | ONNX + GGUF | ✅ |
| Qwen3-ASR | ★★★★★ | ★★★☆☆ | ONNX + GGUF | ✅ |


性能参考（20s 音频转录延迟）：

| 模型 | CPU U9-285H | GPU RTX5050 |
|------|------------|------------|
| Paraformer | 0.6s | - |
| SenseVoice-Small | 0.6s | 0.15s |
| Fun-ASR-Nano | 2.0s | 0.5s |
| Qwen3-ASR-1.7B | 4.0s | 1.0s |

Apple Silicon 上，SenseVoice、Fun-ASR-Nano、Qwen3-ASR 使用 `models/mlx/` 里的 MLX 权重。上表的 ONNX + GGUF 和 DirectML 仍是 Windows 的路径。

详细功能说明请参考 [`docs/`](docs/) 目录：
- [环境依赖安装说明](docs/环境依赖安装说明.md) — VC++ 运行库、FFmpeg 安装
- [热词功能如何使用](docs/热词功能如何使用.md) — 热词替换、规则替换、自定义短语
- [角色功能如何使用](docs/角色功能如何使用.md) — LLM 角色配置、输出模式、创建新角色
- [识别语言如何配置](docs/识别语言如何配置.md) — 各引擎语言支持范围与配置方法
- [文件转录功能如何使用](docs/文件转录功能如何使用.md) — 拖拽转字幕、时间戳对齐
- [Windows 图形界面](docs/windows-gui-install.md) — 安装、设置与批量转录
- [Windows Qwen3-ASR 模型](docs/windows-qwen-models.md) — 权重获取、量化与 GPU 实测
- [显卡加速的若干问题](docs/显卡加速的若干问题.md) — DirectML、Vulkan 加速配置
- [模型下载的若干问题](docs/模型下载的若干问题.md) — 引擎选择、模型下载、目录结构
- [常见问题](docs/常见问题.md) — FAQ
- [更新日志](docs/CHANGELOG.md)
- [模型对比](模型对比.md) — 这台 Mac mini M4 上四个 MLX 模型的耗时、字错率和 GPU 占用，没有录音正文
- [优化计划](优化计划.md) — SenseVoice Small 要把字错率收到 10% 以内；神经引擎只做一次对照，不拿它提精度

源码包版本以 `pyproject.toml` 为准，当前为 `2.38.0`。Windows 图形界面更新包的版本为 `v2.8`。


## 💻 平台支持

目前保证：

- **Windows 10/11 (64位)**：DirectML、CapsLock 长按抑制，和原来一样。
- **Apple Silicon（M 系列）**：从源码跑，或打开 `dist/CapsWriter.app`。用法见下面的 [macOS](#-macos)。Intel Mac 除外。
- **Linux**：暂无环境进行测试和打包，无法保证兼容性。

[LazyTyper](https://lazytyper.com/) 和 [闪电说](https://shandianshuo.cn/) 也是很优秀的作品，都有离线引擎，都支持 Windows Linux 与 MacOS，并都有漂亮的图形化页面，推荐使用。

CapsWriter 的特别之处在于追求：

- 无感输入
- 完全离线，不受网络约束
- 低延迟，尽量做到硬件极限的最快速度
- 高度自定义的热词系统


## 🍎 macOS

只支持 Apple Silicon。识别走 MLX / Metal。Intel Mac 除外。

1. 权重放在 `models/mlx/`。下载地址和 6bit、mxfp4 的转换命令在 `models/mlx/下载说明.txt`。
2. 打包：`./build-macos.sh` 得到 `dist/CapsWriter.app`。它有临时签名，没有开发者证书，也没有公证。`./build-macos.sh dmg` 得到安装盘，打开后拖到「应用程序」。两个参数不要一起写。安装包里的 MLX 只有 SenseVoice Small、Qwen3-ASR 0.6B mxfp4、1.7B 6bit，以及对齐器。其它量化留在仓库里，放进 `models/mlx/` 后点「刷新」就能选。这份包在不到 16GB 的机器上会用 0.6B mxfp4，16GB 及以上会用 1.7B 6bit。
3. 打开 app。按住右 Option 说话，松开后粘贴上屏。第一次会带起服务端，再开一次不会再加载一份模型。
4. 批量转录在 app 里选文件或文件夹。菜单只列出本机已经放好的模型。放进新目录后点「刷新」。换了会写入 `config_server.py`，下次开始前如果服务端还是旧模型，会先停再开。
5. 默认 `qwen_mlx_variant = 'auto'`。它会按顺序改用本机已经放好的权重，不会固定去要没装上的那一档。16GB 及以上先找 1.7B 的 8bit、6bit、4bit、mxfp4，都没有再找 0.6B 的同样四档。不到 16GB 时先找 0.6B，再找 1.7B。要固定某一档就写成 `1.7b-8bit`、`1.7b-6bit`、`0.6b-mxfp4` 这样，写明了就不往下找。

已经写好的同名 `.srt` 会跳过。点停止会留下已完成的文件。超过 2 小时的文件会先切开再合并。app 是临时签名，没有公证。第一次打开后到系统设置里允许辅助功能。重新打包会换掉签名，需要再允许一次。文件转录需要 [ffmpeg](https://ffmpeg.org/download.html)。

这台 Mac mini M4（16GB）上，2026-10-31 测了一段播客的前 10 分钟。音频转成 16 kHz 单声道，每 60 秒一段、不重叠。识别耗时不含加载。RTF 是识别耗时除以 600 秒。字错率对照的是同一段上 Qwen3-ASR 1.7B 8bit 的结果，去掉标点和空白之后按字计算，不是人工校对。所以 1.7B 8bit 这一行是 0。6bit、4bit 和 mxfp4 都是从 8bit 再量化的，误差里包含第二次量化。推荐用加粗的 **1.7B 8bit** 和 **1.7B 6bit**：前者作为对照，后者几乎一样，识别更快。

| 模型 | 加载 | 识别 | RTF | 相对 1.7B 8bit 的字错率 |
| --- | ---: | ---: | ---: | ---: |
| SenseVoice Small | 1.80 秒 | 3.34 秒 | 0.006 | 18.8% |
| Fun-ASR-Nano | 2.56 秒 | 31.08 秒 | 0.052 | 22.9% |
| Qwen3-ASR 0.6B 8bit | 1.39 秒 | 27.11 秒 | 0.045 | 2.6% |
| Qwen3-ASR 0.6B 6bit | 1.28 秒 | 24.28 秒 | 0.040 | 2.8% |
| Qwen3-ASR 0.6B 4bit | 1.03 秒 | 20.84 秒 | 0.035 | 5.8% |
| Qwen3-ASR 0.6B mxfp4 | 1.02 秒 | 20.90 秒 | 0.035 | 3.9% |
| **Qwen3-ASR 1.7B 8bit** | **3.04 秒** | **61.36 秒** | **0.102** | **0.0%** |
| **Qwen3-ASR 1.7B 6bit** | **2.68 秒** | **51.28 秒** | **0.085** | **0.1%** |
| Qwen3-ASR 1.7B 4bit | 2.18 秒 | 39.90 秒 | 0.067 | 3.6% |
| Qwen3-ASR 1.7B mxfp4 | 2.01 秒 | 38.60 秒 | 0.064 | 6.4% |


## 🎬 快速开始

### Windows 批量转录

1. 已安装官方 v2.6 Windows x64 时，解压更新 ZIP，将其中的 `CapsWriter.exe` 复制到 `start_server.exe` 和 `start_client.exe` 同目录。新用户先解压官方完整包，再安装至少一个模型。[下载 Windows GUI v2.8](https://github.com/dennischancs/CapsWriter-Offline/releases/download/v2.8/CapsWriter-Windows-GUI-x64-v2.8.zip) · [下载官方 v2.6 完整包](https://github.com/HaujetZhao/CapsWriter-Offline/releases/download/v2.6/CapsWriter-Offline-20260914.zip) · [模型安装](docs/windows-gui-install.md#模型)
2. 双击 `CapsWriter.exe`。GUI 自带 Python，转录音视频时直接调用安装目录里的 `FFmpeg.exe`。如果目录中缺少该文件，将它复制到 `start_server.exe` 同目录。[安装说明](docs/windows-gui-install.md)
3. 点一次「打开…」选择文件或文件夹，也可以输入路径、粘贴或拖入。点「开始转录」后，结果会写到原音视频旁边。[批量转录用法](docs/文件转录功能如何使用.md)

### Windows 实时听写

1. 安装原版服务端所需的 VC++ 运行库。使用原版客户端进行文件转录时，将 FFmpeg 加入系统 PATH。[依赖安装说明](docs/环境依赖安装说明.md)
2. 解压官方 v2.6 完整包，将模型解压到 `models` 中对应的目录。[下载完整包](https://github.com/HaujetZhao/CapsWriter-Offline/releases/download/v2.6/CapsWriter-Offline-20260914.zip) · [原版模型下载](https://github.com/HaujetZhao/CapsWriter-Offline/releases/tag/models)
3. 双击 `start_server.exe` 启动服务。服务端会自动最小化到托盘。
4. 双击 `start_client.exe` 启动听写。客户端会自动最小化到托盘。
5. 按住 `CapsLock` 或鼠标侧键 `X2` 说话，松开后输入识别结果。


## ⚙️ 个性化配置

所有的设置都在根目录的 `config_server.py` 和 `config_client.py` 里，可直接编辑。


## 🛠️ 常见问题


**Q: 为什么按了没反应？**  
A: 请确认 `start_client.exe` 的黑窗口还在运行。若想在管理员权限运行的程序中输入，也需以管理员权限运行客户端。

**Q: 为什么识别结果没字？**  
A: 到 `年/月/assets` 文件夹中检查录音文件，看是不是没有录到音；听听录音效果，是不是麦克风太差，建议使用桌面 USB 麦克风；检查麦克风权限。

**Q: 想要隐藏黑窗口？**  
A: 点击托盘菜单即可隐藏黑窗口。

**Q: 如何开机启动？**  
A: `Win+R` 输入 `shell:startup` 打开启动文件夹，将服务端、客户端的快捷方式放进去即可。

更多问题请参阅 [docs/常见问题.md](docs/常见问题.md)。


## 🚀 我的其他优质项目推荐

| 项目名称 | 说明 | 体验地址 |
| :--- | :--- | :--- |
| [**IME_Indicator**](https://github.com/HaujetZhao/IME_Indicator) | Windows 输入法中英状态指示器 | [下载即用](https://github.com/HaujetZhao/IME_Indicator/releases/latest/download/IME-Indicator.exe) |
| [**Rust-Tray**](https://github.com/HaujetZhao/Rust-Tray) | 将控制台最小化到托盘图标的工具 | [下载即用](https://github.com/HaujetZhao/Rust-Tray/releases/latest/download/Tray.exe) |
| [**Gallery-Viewer**](https://github.com/HaujetZhao/Gallery-Viewer-HTML) | 网页端图库查看器，纯 HTML 实现 | [点击即用](https://haujetzhao.github.io/Gallery-Viewer-HTML/) |
| [**全景图片查看器**](https://github.com/HaujetZhao/Panorama-Viewer-HTML) | 单个网页实现全景照片、视频查看 | [点击即用](https://haujetzhao.github.io/Panorama-Viewer-HTML/) |
| [**图标生成器**](https://github.com/HaujetZhao/Font-Awesome-Icon-Generator-HTML) | 使用 Font-Awesome 生成网站 Icon | [点击即用](https://haujetzhao.github.io/Font-Awesome-Icon-Generator-HTML/) |
| [**五笔编码反查**](https://github.com/HaujetZhao/wubi86-revert-query) | 86 五笔编码在线反查 | [点击即用](https://haujetzhao.github.io/wubi86-revert-query/) |
| [**快捷键映射图**](https://github.com/HaujetZhao/ShortcutMapper_Chinese) | 可视化、交互式的快捷键映射图 (中文版) | [点击即用](https://haujetzhao.github.io/ShortcutMapper_Chinese/) |


## ❤️ 致谢

本项目基于以下优秀的开源项目：

-   [Sherpa-ONNX](https://github.com/k2-fsa/sherpa-onnx)
-   [FunASR](https://github.com/alibaba-damo-academy/FunASR)

感谢 Google Antigravity、Anthropic Claude、GLM、DeepSeek，如果不是这些编程助手，许多功能（例如基于音素的热词检索算法）我是无力实现的。

特别感谢那些慷慨解囊的捐助者，你们的捐助让我用在了购买这些优质的 AI 编程助手服务，并最终将这些成果反馈到了软件的更新里。


如果觉得好用，欢迎点个 Star 或者打赏支持：


![sponsor](assets/sponsor.jpg)	
