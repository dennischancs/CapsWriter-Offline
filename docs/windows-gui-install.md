# CapsWriter Windows 图形界面

Windows 图形界面适用于 Windows 10/11 x64，提供批量转录、常用设置和托盘菜单。按住 CapsLock 实时听写由完整包中的 `start_client.exe` 提供。

## 安装

已有 CapsWriter-Offline v2.6 Windows x64 的用户，从更新 ZIP 复制 `CapsWriter.exe` 到 `start_server.exe` 和 `start_client.exe` 所在目录，双击即可使用。新用户先解压官方完整包，再按下方说明安装至少一个模型。[下载 Windows GUI v2.8](https://github.com/dennischancs/CapsWriter-Offline/releases/download/v2.8/CapsWriter-Windows-GUI-x64-v2.8.zip) · [下载官方 v2.6 完整包](https://github.com/HaujetZhao/CapsWriter-Offline/releases/download/v2.6/CapsWriter-Offline-20260914.zip)

更新 ZIP 包含 `CapsWriter.exe`、安装说明和模型说明。GUI 使用原安装目录中的 FFmpeg 和模型权重。

GUI 自带 Python 和辅助代码，第一次启动会把这些组件展开到当前用户的本地应用数据目录。GUI 自动使用原目录的配置、热词和模型，并复用已有后台服务。若把 GUI 放在其他位置，首次启动时选择原版安装目录，之后会自动使用该目录。

转录音视频时，GUI 直接运行原版安装目录中的 `FFmpeg.exe`。已有该文件的用户只需加入 `CapsWriter.exe`。如果目录里没有 `FFmpeg.exe`，请把它放到 `start_server.exe` 同目录。GUI 无需系统 Python、`ffprobe.exe` 或 PATH 设置。

## 模型

在安装目录的 `models` 下至少放一个识别模型。已有 SenseVoice Small、Fun-ASR Nano、Qwen3-ASR 1.7B 或 Paraformer 模型可以继续使用。新增 Qwen 权重应按下表放置，放好后在批量转录页点「刷新」。[原有模型下载与目录结构](https://github.com/dennischancs/CapsWriter-Offline/blob/win/docs/模型下载的若干问题.md)

| 模型 | 相对安装目录的路径 |
| --- | --- |
| Qwen3-ASR 0.6B MXFP4 | `models/Qwen3-ASR/Qwen3-ASR-0.6B-MXFP4/` |
| Qwen3-ASR 1.7B 6bit | `models/Qwen3-ASR/Qwen3-ASR-1.7B-6bit/` |

每个目录下应直接包含 `qwen3_asr_encoder_frontend.onnx`、`qwen3_asr_encoder_backend.onnx` 和 `qwen3_asr_llm.gguf`。使用 Qwen 生成带时间轴的字幕时，还需安装 [Qwen3-ForcedAligner 0.6B](https://github.com/HaujetZhao/CapsWriter-Offline/releases/tag/models)，放在 `models/Qwen3-ForcedAligner/Qwen3-ForcedAligner-0.6B/`。Paraformer 还需要 Punct-CT-Transformer 标点模型。

新增规格的上游下载地址、生成命令和源文件校验值见[模型说明](windows-qwen-models.md)。

批量转录页的「自动（优先使用后台服务）」会先使用已有的 CapsWriter 服务。需要启动 Qwen 服务时，自动规格依次查找 1.7B 6bit、原版 1.7B 和 0.6B MXFP4。也可从下拉框选择已安装的模型，或在设置页保存默认模型。原版服务端需要兼容组件时，GUI 会在本地缓存中准备它们，继续读取原目录的模型。

## GPU 加速

Qwen 的解码器默认允许使用 Vulkan，可在设置页切换。要让音频编码器使用 DirectML，将安装目录下 `config_server.py` 中 `Qwen3ASRGGUFArgs.onnx_provider` 设为 `'DML'`。保存后重启转录服务，检查日志中的设备名称和 `offloaded` 行确认 Vulkan 已生效。SenseVoice 的 DirectML 选项在 `SenseVoiceArgs` 中独立配置。

AMD Radeon 780M 的实测表明，两款量化 Qwen 同时启用 DirectML 和 Vulkan 后用时明显缩短。同一台机器上的 SenseVoice 使用 CPU 更快。见[模型说明](windows-qwen-models.md#gpu-实测)。

## 转录和托盘

- 在「批量转录」页点「打开…」选择文件或文件夹，也可直接输入、粘贴路径，或从资源管理器拖入。成功转录后，音视频旁会生成同名的 `.srt`、`.txt` 和 `.json` 文件。
- 日志框支持选中并复制文本。切换日志等级可筛选已有日志，发送和转录进度各自更新当前行。
- 关闭窗口时可选择「最小化到托盘」「退出应用」或「取消」。勾选「记住这次选择，下次不再询问」后，程序会沿用保存的行为。「设置」里的「关闭窗口时」可以改回「每次询问」。
- 单击 Windows 通知区域的 CapsWriter 图标可恢复窗口。右键菜单可以打开原安装目录下的日志目录和热词文件，也可恢复关闭询问或退出。可在隐藏图标中查找图标。
