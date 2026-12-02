# Windows Qwen3-ASR 模型

CapsWriter 的 Windows 图形界面支持 Qwen3-ASR 1.7B 6bit 和 0.6B MXFP4。两个模型包都包含 INT4 ONNX 编码器和 GGUF 解码器。0.6B 解码器的 197 个权重矩阵采用 MXFP4，词元嵌入表采用 Q4_K，以适配官方 v2.6 完整包的 GGUF 读取器。1.7B 解码器采用 llama.cpp 的 Q6_K 量化。

将模型包内的 `Qwen3-ASR-1.7B-6bit` 或 `Qwen3-ASR-0.6B-MXFP4` 文件夹放到安装目录的 `models/Qwen3-ASR/`，然后在批量转录页点「刷新」。每个文件夹应直接包含 `qwen3_asr_encoder_frontend.onnx`、`qwen3_asr_encoder_backend.onnx` 和 `qwen3_asr_llm.gguf`。生成带时间轴的字幕时，还需要在同一安装目录下按 Windows 安装说明放置 Qwen3-ForcedAligner。

## GPU 实测

在 Windows 的 AMD Radeon 780M 上，用同一段 156.8 秒普通话录音比较。耗时是模型预热后连续三轮纯推理的中位数。每款模型切换后端前后的字错率相同。

| 模型 | 纯 CPU | GPU 方案 | 字错率 |
| --- | ---: | ---: | ---: |
| SenseVoice Small | 5.37 秒 | DirectML 8.70 秒 | 5.25% |
| Qwen3-ASR 0.6B MXFP4 | 26.34 秒 | DirectML + Vulkan 8.66 秒 | 3.64% |
| Qwen3-ASR 1.7B 6bit | 72.21 秒 | DirectML + Vulkan 18.41 秒 | 1.82% |

两款 Qwen 的 GGUF 解码器均由 Vulkan 将 29 层全部卸载到 GPU。DirectML 优先执行 ONNX 编码，未分配到 GPU 的算子可由 CPU 执行。实测两款 Qwen 的峰值共享 GPU 内存分别约为 1.45 GiB 和 2.69 GiB。用时和内存占用随音频、驱动和 GPU 而变化。

## 模型来源

[Qwen3-ASR](https://github.com/QwenLM/Qwen3-ASR) 按 Apache 2.0 许可提供。每个模型 ZIP 附带原模型许可、权重来源、量化参数和文件校验值。GGUF 解码器从 `ggml-org` 发布的 BF16 权重重新量化。ONNX 编码器取自 HaujetZhao 发布的 Qwen3-ASR-GGUF 模型包，`models` 标签对应提交 `3917d4bf7d728f18f4b2ac47632aac32f7bc1a72`。

| 来源 | SHA-256 |
| --- | --- |
| [1.7B BF16 GGUF](https://huggingface.co/ggml-org/Qwen3-ASR-1.7B-GGUF/resolve/3b2c29585c2180452ccb14d3b6b58127f352400d/Qwen3-ASR-1.7B-BF16.gguf) | `c6036bc325eb012b59695500cbd439f0128b6f8cc2b845bb23a4f02f836b0196` |
| [0.6B BF16 GGUF](https://huggingface.co/ggml-org/Qwen3-ASR-0.6B-GGUF/resolve/b98bf4381df3b400b929dcaff0dc83b6dafe221b/Qwen3-ASR-0.6B-BF16.gguf) | `17bee7d9d2320b169f0ec5466567962df307640fbc5f122a41b4156cc7e290fe` |
| [含 1.7B INT4 ONNX 的 ZIP](https://github.com/HaujetZhao/Qwen3-ASR-GGUF/releases/download/models/Qwen3-ASR-1.7B-gguf.zip) | `080746b8235d55a2f6bfaf1a8bf21f2107c4a29045a48d95c79e454cd42f5bf0` |
| [含 0.6B INT4 ONNX 的 ZIP](https://github.com/HaujetZhao/Qwen3-ASR-GGUF/releases/download/models/Qwen3-ASR-0.6B-gguf.zip) | `3684b9cac9978a93c82ceeb93448bb5027c0b2beaf2e0affa35190ba20e545ff` |

## 从源权重生成

下载并核对上表四个文件的 SHA-256。将对应 ONNX 压缩包里的 `qwen3_asr_encoder_frontend.int4.onnx` 和 `qwen3_asr_encoder_backend.int4.onnx` 分别复制到目标目录，然后从文件名里移除 `.int4`。解压 llama.cpp b12644 的 Windows x64 CPU 工具包，在当前目录准备好两个 BF16 文件，再运行以下命令。量化工具包的 SHA-256 为 `245c62729788171ee29259cc7c6a69ed2af79701dc537983d677c841d9076029`。 [llama.cpp b12644](https://github.com/ggml-org/llama.cpp/releases/tag/b12644)

```powershell
New-Item -ItemType Directory -Force -Path Qwen3-ASR-1.7B-6bit, Qwen3-ASR-0.6B-MXFP4
.\llama-quantize.exe .\Qwen3-ASR-1.7B-BF16.gguf .\Qwen3-ASR-1.7B-6bit\qwen3_asr_llm.gguf Q6_K 8
.\llama-quantize.exe --pure --token-embedding-type Q4_K .\Qwen3-ASR-0.6B-BF16.gguf .\Qwen3-ASR-0.6B-MXFP4\qwen3_asr_llm.gguf MXFP4_MOE 8
```
