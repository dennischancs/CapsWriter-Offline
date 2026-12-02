# CapsWriter Windows 图形界面

Windows 图形界面适用于 Windows 10/11 x64，提供批量转录、常用设置和托盘菜单。按住 CapsLock 实时听写由完整包中的 `start_client.exe` 提供。

## 安装

1. 准备官方 CapsWriter-Offline v2.6 Windows x64 完整包。解压后应有 `start_server.exe`、`core`、`internal`、`config_client.py` 和 `config_server.py`。[下载完整包](https://github.com/HaujetZhao/CapsWriter-Offline/releases/download/v2.6/CapsWriter-Offline-20260914.zip)
2. 从托盘退出正在运行的 CapsWriter，并关闭 `start_server.exe` 和 `start_client.exe`。如需回退，可先备份下面表中已有的同名文件。
3. 将图形界面更新 ZIP 的内容解压到 `start_server.exe` 所在目录。合并 `core` 文件夹并替换 ZIP 中的同名文件，保留原有的 `config_client.py`、`config_server.py`、热词和模型。保留 v2.6 自带的 `core/server/engines/llama/llama.py`、同目录下的 `bin` 和其中的 DLL。包装器和 DLL 需要配套使用。
4. 准备可通过 `PATH` 运行的 Windows x64 Python。打开终端，进入 `start_server.exe` 所在目录，执行 `python -m pip install -r requirements-win-gui.txt`。如果使用安装目录下的 `.venv`，执行 `.venv\Scripts\python.exe -m pip install -r requirements-win-gui.txt`。
5. 安装 FFmpeg，把它的 `bin` 添加到 Windows `PATH`。在新开的终端运行 `ffmpeg -version` 和 `ffprobe -version` 确认可用，再启动 `CapsWriter.exe`。如果提示选择安装目录，选中 `start_server.exe` 所在的文件夹。

| 文件 | 用途 |
| --- | --- |
| `CapsWriter.exe` | 批量转录、设置和托盘界面 |
| `batch_transcribe.py` | 调用服务端转录文件 |
| `core/tools/config_form.py` | 读取和保存配置 |
| `capswriter_windows_server_guard.py`、`capswriter_windows_server_job.py` | 复用后台服务并管理进程组 |
| `requirements-win-gui.txt` | 两个 Python 脚本的运行依赖 |
| `core/server/engines/windows_models.py`、`core/server/engines/factory.py` | 查找并加载 Windows 模型 |
| `core/server/worker/check_model.py`、`core/server/worker/model_loader.py`、`core/server/worker/process_manager.py` | 检查模型文件、加载启动时指定的模型并记录实际规格 |
| `README.md` | 本安装说明 |
| `windows-qwen-models.md` | 新增 Qwen 权重的来源、转换方法与校验值 |

GUI 更新 ZIP 内的可执行文件是 `CapsWriter.exe`。官方完整包继续提供 `start_server.exe` 和 `start_client.exe`。批量转录和设置由 GUI 通过 Python 直接运行对应脚本。模型和 FFmpeg 单独安装。

从测试候选版升级时，可在退出 GUI 后移走旧的 `batch_transcribe.exe` 和 `config_form.exe`。如果提示缺少 Python 或脚本，按提示检查 `PATH` 或重新解压整个更新 ZIP 到服务端目录。

## 模型

在安装目录的 `models` 下至少放一个识别模型。已有 SenseVoice Small、Fun-ASR Nano、Qwen3-ASR 1.7B 或 Paraformer 模型可以继续使用。新增 Qwen 权重应按下表放置，放好后在批量转录页点「刷新」。[原有模型下载与目录结构](https://github.com/dennischancs/CapsWriter-Offline/blob/win/docs/模型下载的若干问题.md)

| 模型 | 相对安装目录的路径 |
| --- | --- |
| Qwen3-ASR 0.6B MXFP4 | `models/Qwen3-ASR/Qwen3-ASR-0.6B-MXFP4/` |
| Qwen3-ASR 1.7B 6bit | `models/Qwen3-ASR/Qwen3-ASR-1.7B-6bit/` |

每个目录下应直接包含 `qwen3_asr_encoder_frontend.onnx`、`qwen3_asr_encoder_backend.onnx` 和 `qwen3_asr_llm.gguf`。使用 Qwen 生成带时间轴的字幕时，还需安装 [Qwen3-ForcedAligner 0.6B](https://github.com/HaujetZhao/CapsWriter-Offline/releases/tag/models)，放在 `models/Qwen3-ForcedAligner/Qwen3-ForcedAligner-0.6B/`。Paraformer 还需要 Punct-CT-Transformer 标点模型。

新增规格的上游下载地址、生成命令和源文件校验值见[模型说明](windows-qwen-models.md)。

批量转录页的「自动（优先使用后台服务）」会先使用已有的 CapsWriter 服务。需要启动 Qwen 服务时，自动规格依次查找 1.7B 6bit、原版 1.7B 和 0.6B MXFP4。也可从下拉框选择已安装的模型，由本机同一安装的服务端在转录时切换。设置页可以保存默认模型。

## GPU 加速

Qwen 的解码器默认允许使用 Vulkan，可在设置页切换。要让音频编码器使用 DirectML，将安装目录下 `config_server.py` 中 `Qwen3ASRGGUFArgs.onnx_provider` 设为 `'DML'`。保存后重启转录服务，检查日志中的设备名称和 `offloaded` 行确认 Vulkan 已生效。SenseVoice 的 DirectML 选项在 `SenseVoiceArgs` 中独立配置。

AMD Radeon 780M 的实测表明，两款量化 Qwen 同时启用 DirectML 和 Vulkan 后用时明显缩短。同一台机器上的 SenseVoice 使用 CPU 更快。见[模型说明](windows-qwen-models.md#gpu-实测)。

## 转录和托盘

- 在「批量转录」页点「打开…」选择文件或文件夹，也可直接输入、粘贴路径，或从资源管理器拖入。成功转录后，音视频旁会生成同名的 `.srt`、`.txt` 和 `.json` 文件。
- 关闭窗口时可选择「最小化到托盘」「退出应用」或「取消」。勾选「记住这次选择，下次不再询问」后，程序会沿用保存的行为。「设置」里的「关闭窗口时」可以改回「每次询问」。
- 单击 Windows 通知区域的 CapsWriter 图标可恢复窗口。也可在隐藏图标中查找。
