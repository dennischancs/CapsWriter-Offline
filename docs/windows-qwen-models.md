# Windows Qwen3-ASR 模型

CapsWriter 的 Windows 图形界面支持 Qwen3-ASR 1.7B 4bit、1.7B 6bit 和 0.6B MXFP4。普通话批量转录可优先选用 1.7B 4bit，其 GGUF 解码器采用 Q4_K_M。解压后可用 `Qwen3-ASR-1.7B-4bit` 或原有的 `Qwen3-ASR-1.7B` 目录名。[下载原版 1.7B 4bit 模型](https://github.com/HaujetZhao/CapsWriter-Offline/releases/download/models/Qwen3-ASR-1.7B-q4_k.zip)

下方的 1.7B 6bit 和 0.6B MXFP4 模型包都包含 INT4 ONNX 编码器和 GGUF 解码器。0.6B 解码器的 197 个权重矩阵采用 MXFP4，词元嵌入表采用 Q4_K，以适配官方 v2.6 完整包的 GGUF 读取器。1.7B 6bit 解码器采用 llama.cpp 的 Q6_K 量化。

将模型文件夹放到安装目录的 `models/Qwen3-ASR/`。GUI 启动时会扫描，运行中也会定期刷新。每个文件夹应直接包含 `qwen3_asr_encoder_frontend.onnx`、`qwen3_asr_encoder_backend.onnx` 和 `qwen3_asr_llm.gguf`。Qwen 可以独立识别文字。要让字幕时间轴与录音对齐，还需安装 Qwen3-ForcedAligner。缺少对齐器时，字幕时间按字数估算。[Windows 模型安装说明](windows-gui-install.md#模型)

## 《白杨礼赞》量化复测

Q3_K_M 的 GGUF 解码器比 4bit 小 16.3%，在 Radeon 780M 上的字准确率为 97.78%，纯 CPU 模式三轮中有两轮出现大段重复。Q2_K 又缩小了文件，但两种模式都无法可靠转录这段录音。4bit 在两种模式的六轮测试中，字错率介于 1.62% 和 2.42%。

2026 年 12 月 2 至 3 日，在 Windows 11 的 Ryzen 7 8845HS 和 Radeon 780M 上，用同一段 156.84 秒的普通话录音做批量转录。校对稿去掉时间戳、标点和空白，做 Unicode NFKC 归一化后为 495 字。清空热词，每组在模型加载完成后把整段音频转录三次，由服务自动切段。耗时按批量转录日志的「处理耗时」计算，从最后一包提交计到服务端完成，取三轮中位数。字错率（CER）计入替换、删除和插入，除以校对稿字数后取三轮中位数。字准确率按 `1 − CER` 换算，表内保留了繁简字形差异。测试环境缺少 Qwen3-ForcedAligner 权重，本轮只评价文字识别。

1.7B 各组使用同一套 ONNX 编码器。4bit 使用原版模型包中的解码器，6bit、3bit 和 2bit 从同一份 BF16 权重生成。下表的体积只比较 GGUF 解码器。量化档名沿用 GGUF 规格，实际每权重位数包含混合精度和量化块的比例等参数。

| 1.7B 量化规格 | GGUF 解码器（GiB） | 实际每权重位数 | 比 4bit 小 |
| --- | ---: | ---: | ---: |
| Q6_K（6bit） | 1.56 | 6.56 | — |
| Q4_K_M（4bit） | 1.19 | 5.03 | — |
| Q3_K_M（3bit） | 1.00 | 4.20 | 16.3% |
| Q2_K（2bit） | 0.82 | 3.44 | 31.4% |

内存是从模型加载到最后一轮转录期间的采样峰值。转录服务及其子进程的采样间隔设为 0.25 秒。系统 RAM 为同一时刻各进程工作集之和，共享页面可能重复计入。GPU 专用和共享内存使用 Windows 进程 GPU 内存计数器。GPU 共享内存来自系统 RAM，两项存在重叠。各列峰值可能出现在不同时间。 [Windows 进程工作集](https://learn.microsoft.com/en-us/windows/win32/procthread/process-working-set) · [Windows 的 GPU 内存计数](https://devblogs.microsoft.com/directx/gpus-in-the-task-manager/)

### Radeon 780M GPU 模式

Qwen 的 ONNX 编码启用 DirectML，GGUF 解码的 29 层全部交给 Vulkan。DirectML 未执行的 ONNX 算子由 CPU 处理。SenseVoice 在此模式下使用 DirectML。

| 模型 | 耗时（秒） | 字错率 | 字准确率 | 系统 RAM（GiB） | GPU 专用（MiB） | GPU 共享（MiB） |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Qwen3-ASR 1.7B Q6_K（6bit） | 19.58 | 1.82% | 98.18% | 3.47 | 30.2 | 2684.9 |
| Qwen3-ASR 1.7B Q4_K_M（4bit） | 16.80 | 1.82% | 98.18% | 3.48 | 31.1 | 2386.9 |
| Qwen3-ASR 1.7B Q3_K_M（3bit） | 21.00 | 2.22% | 97.78% | 3.21 | 28.9 | 2228.3 |
| Qwen3-ASR 1.7B Q2_K（2bit） | 21.55 | 96.57% | 3.43% | 2.17 | 33.1 | 2069.3 |
| Qwen3-ASR 0.6B MXFP4 | 9.80 | 11.72% | 88.28% | 1.61 | 31.1 | 1404.9 |
| SenseVoice Small | 7.40 | 5.45% | 94.55% | 1.28 | 25.6 | 1088.6 |

4bit 的首次三轮测试与权重量化同时进行，中位耗时 22.44 秒，字错率 2.02%。表中采用量化完成后重新测试的三轮。

### CPU 模式

ONNX 与 GGUF 均通过 CPU 推理。Qwen 的后端仍会在启动时初始化 Vulkan，因此 GPU 计数器会记录少量内存。

| 模型 | 耗时（秒） | 字错率 | 字准确率 | 系统 RAM（GiB） | GPU 专用（MiB） | GPU 共享（MiB） |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Qwen3-ASR 1.7B Q6_K（6bit） | 52.20 | 1.82% | 98.18% | 2.33 | 0.1 | 2.8 |
| Qwen3-ASR 1.7B Q4_K_M（4bit） | 36.99 | 2.02% | 97.98% | 2.04 | 0.1 | 2.8 |
| Qwen3-ASR 1.7B Q3_K_M（3bit） | 61.48 | 108.69% | — | 1.89 | 0.1 | 2.8 |
| Qwen3-ASR 1.7B Q2_K（2bit） | 81.54 | 93.33% | 6.67% | 1.73 | 0.1 | 2.8 |
| Qwen3-ASR 0.6B MXFP4 | 18.89 | 9.29% | 90.71% | 1.13 | 0.1 | 2.8 |
| SenseVoice Small | 5.61 | 5.45% | 94.55% | 1.55 | 0.0 | 0.0 |

Q3_K_M 的 CPU 三轮字错率分别为 108.69%、109.09% 和 2.02%。前两轮各多出 425 个字符，重复已经出现在识别引擎的单段输出中。字错率计入多出来的文字，可能超过 100%，这时表中省略换算后的准确率。Q2_K 两种模式的六轮都严重漏字或输出无关文字，其耗时不能作为正常转录的速度参考。

0.6B MXFP4 的输出混有繁体字。用项目内置转换器对校对稿和输出统一简体后，CPU 和 GPU 的字错率分别为 3.23% 和 4.65%。

## 上一轮 GPU 实测

在 Windows 的 AMD Radeon 780M 上，按校对稿手动把同一段录音切成三段，使用模型接口逐段转录后拼接评分。耗时是当时预热后连续三轮推理的中位数。该轮每款模型切换后端前后的字错率相同。

| 模型 | 纯 CPU | GPU 方案 | 字错率 |
| --- | ---: | ---: | ---: |
| SenseVoice Small | 5.37 秒 | DirectML 8.70 秒 | 5.25% |
| Qwen3-ASR 0.6B MXFP4 | 26.34 秒 | DirectML + Vulkan 8.66 秒 | 3.64% |
| Qwen3-ASR 1.7B 6bit | 72.21 秒 | DirectML + Vulkan 18.41 秒 | 1.82% |

两款 Qwen 的 GGUF 解码器均由 Vulkan 将 29 层全部卸载到 GPU。DirectML 优先执行 ONNX 编码，未分配到 GPU 的算子可由 CPU 执行。实测两款 Qwen 的峰值共享 GPU 内存分别约为 1.45 GiB 和 2.69 GiB。用时和内存占用随音频、驱动和 GPU 而变化。

## 模型来源

[Qwen3-ASR](https://github.com/QwenLM/Qwen3-ASR) 按 Apache 2.0 许可提供。GGUF 解码器从 `ggml-org` 发布的 BF16 权重重新量化。ONNX 编码器取自 HaujetZhao 发布的 Qwen3-ASR-GGUF 模型包，`models` 标签对应提交 `3917d4bf7d728f18f4b2ac47632aac32f7bc1a72`。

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

复测使用 llama.cpp b9090（`5757c4dcb`）从上表的 1.7B BF16 源文件生成 Q3_K_M、Q2_K 和 Q6_K，采用量化器的默认张量规则。 [llama.cpp b9090](https://github.com/ggml-org/llama.cpp/releases/tag/b9090)

```powershell
.\llama-quantize.exe .\Qwen3-ASR-1.7B-BF16.gguf .\Qwen3-ASR-1.7B-Q3_K_M.gguf Q3_K_M 8
.\llama-quantize.exe .\Qwen3-ASR-1.7B-BF16.gguf .\Qwen3-ASR-1.7B-Q2_K.gguf Q2_K 8
.\llama-quantize.exe .\Qwen3-ASR-1.7B-BF16.gguf .\Qwen3-ASR-1.7B-Q6_K.gguf Q6_K 8
```
