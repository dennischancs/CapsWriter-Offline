# CapsWriter Windows 图形界面

此更新包适用于已有兼容 CapsWriter-Offline 服务端的 Windows 10/11 x64。先解压完整的 Windows 服务端与客户端包，确认其中有 `start_server.exe`、`core`、`internal`、`config_client.py`、`config_server.py` 和模型目录。按完整包的说明安装至少一个模型。

关闭正在运行的 CapsWriter 窗口后，将这个更新包中的三个文件解压到 `start_server.exe` 同一目录，替换同名文件。请保留现有配置、热词和模型目录。启动 `CapsWriter.exe` 后，在批量转录页点击「打开」选择文件或文件夹，也可以直接输入路径，或拖到路径框。

| 文件 | 用途 |
|---|---|
| `CapsWriter.exe` | 批量转录、设置和托盘界面 |
| `batch_transcribe.exe` | 调用现有服务端转录文件 |
| `config_form.exe` | 读取和写入现有配置 |

转录需要在命令行能运行 `ffmpeg` 和 `ffprobe`。安装 FFmpeg 并把它的 `bin` 目录加到 Windows PATH 后，重新启动 CapsWriter。更新包里的两个辅助程序自带 Python 运行时。

第一次关窗口时可选择「最小化到托盘」「退出」或「取消」。如果勾选记住，之后按保存的行为处理。可在「设置」里随时改回每次询问。
