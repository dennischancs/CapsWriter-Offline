#include "shellcore/shellcore.h"

#include <windows.h>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace fs = std::filesystem;

int wmain(int argc, wchar_t** argv) {
    if (argc == 2) {
        for (const auto& model : installed_model_choices(argv[1])) {
            std::wcout << model.id << L'\n';
        }
        return 0;
    }

    const auto scratch = fs::temp_directory_path() /
        (L"CapsWriterModelCatalog-" + std::to_wstring(::GetCurrentProcessId()) +
         L"-" + std::to_wstring(::GetTickCount64()));
    fs::create_directory(scratch);
    struct Scratch {
        const fs::path& directory;
        ~Scratch() {
            std::error_code error;
            fs::remove_all(directory, error);
        }
    } cleanup{scratch};

    const auto make_file = [&](const fs::path& relative, std::string_view contents = "fixture") {
        const auto path = scratch / relative;
        fs::create_directories(path.parent_path());
        std::ofstream out(path);
        out.exceptions(std::ios::badbit | std::ios::failbit);
        out << contents;
    };

    make_file(L"models/SenseVoice-Small/SenseVoice-Encoder.fp16.onnx");
    make_file(L"models/mlx/Fun-ASR-Nano-2512/model.safetensors");
    make_file(L"models/Qwen3-ASR/Qwen3-ASR-0.6B/qwen3_asr_llm.gguf");
    const fs::path sensevoice = L"models/SenseVoice-Small/Sensevoice-Small-ONNX";
    make_file(sensevoice / L"SenseVoice-Encoder.fp16.onnx");
    make_file(sensevoice / L"SenseVoice-CTC.fp16.onnx");
    make_file(sensevoice / L"tokenizer.bpe.model", "");
    if (!installed_model_choices(scratch.native()).empty()) {
        std::cerr << "Incomplete files, MLX models or noncanonical models appeared as installed\n";
        return 1;
    }

    make_file(sensevoice / L"tokenizer.bpe.model");
    const fs::path qwen = L"models/Qwen3-ASR/Qwen3-ASR-1.7B";
    make_file(qwen / L"qwen3_asr_encoder_frontend.onnx");
    make_file(qwen / L"qwen3_asr_encoder_backend.onnx");
    make_file(qwen / L"qwen3_asr_llm.gguf");
    make_file(L"config_server.py", "class ServerConfig:\n"
        "    model_type = 'qwen_asr'\n    qwen_mlx_variant = '0.6b'\n");
    const auto models = installed_model_choices(scratch.native());
    if (models.size() != 2 || models[0].id != L"sensevoice" || models[1].id != L"qwen_asr") {
        std::cerr << "The expected two installed Windows engines are missing\n";
        return 1;
    }
    if (resolve_default_model(scratch.native(), models) != L"qwen_asr") {
        std::cerr << "A macOS MLX preference affected the Windows default model\n";
        return 1;
    }
}
