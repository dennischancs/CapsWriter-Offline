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

    const fs::path flat_sensevoice = L"models/SenseVoice-Small";
    const fs::path flat_funasr = L"models/Fun-ASR-Nano";
    const fs::path bundled_sensevoice = flat_sensevoice / L"Sensevoice-Small-ONNX";
    const fs::path bundled_funasr = flat_funasr / L"Fun-ASR-Nano-GGUF";
    const auto install_sensevoice = [&](const fs::path& dir, std::string_view tokenizer = "fixture") {
        make_file(dir / L"SenseVoice-Encoder.fp16.onnx");
        make_file(dir / L"SenseVoice-CTC.fp16.onnx");
        make_file(dir / L"tokenizer.bpe.model", tokenizer);
    };
    const auto install_funasr = [&](const fs::path& dir) {
        make_file(dir / L"Fun-ASR-Nano-Encoder-Adaptor.fp16.onnx");
        make_file(dir / L"Fun-ASR-Nano-CTC.fp16.onnx");
        make_file(dir / L"Fun-ASR-Nano-Decoder.q5_k.gguf");
        make_file(dir / L"tokens.txt");
    };

    install_sensevoice(flat_sensevoice);
    install_funasr(flat_funasr);
    make_file(L"models/mlx/Fun-ASR-Nano-2512/model.safetensors");
    make_file(L"models/Qwen3-ASR/Qwen3-ASR-0.6B/qwen3_asr_llm.gguf");
    install_sensevoice(bundled_sensevoice, "");
    if (!installed_model_choices(scratch.native()).empty()) {
        std::cerr << "Incomplete files, MLX models or unconfigured flat models appeared as installed\n";
        return 1;
    }

    install_sensevoice(bundled_sensevoice);
    install_funasr(bundled_funasr);
    const fs::path qwen = L"models/Qwen3-ASR/Qwen3-ASR-1.7B";
    make_file(qwen / L"qwen3_asr_encoder_frontend.onnx");
    make_file(qwen / L"qwen3_asr_encoder_backend.onnx");
    make_file(qwen / L"qwen3_asr_llm.gguf");
    make_file(L"config_server.py", "class ServerConfig:\n"
        "    model_type = 'qwen_asr'\n    qwen_mlx_variant = '0.6b'\n\n"
        "class ModelPaths:\n"
        "    model_dir = Path() / 'models'\n"
        "    sensevoice_dir = model_dir / 'SenseVoice-Small' / 'Sensevoice-Small-ONNX'\n"
        "    fun_asr_nano_gguf_dir = model_dir / 'Fun-ASR-Nano' / 'Fun-ASR-Nano-GGUF'\n");
    const auto models = installed_model_choices(scratch.native());
    if (models.size() != 3 || models[0].id != L"sensevoice" || models[1].id != L"fun_asr_nano" ||
        models[2].id != L"qwen_asr") {
        std::cerr << "The expected nested Windows models are missing\n";
        return 1;
    }
    if (resolve_default_model(scratch.native(), models) != L"qwen_asr") {
        std::cerr << "A macOS MLX preference affected the Windows default model\n";
        return 1;
    }

    fs::remove_all(scratch / bundled_sensevoice);
    fs::remove_all(scratch / bundled_funasr);
    make_file(L"config_server.py", "class ServerConfig:\n"
        "    # model_type = 'qwen_asr'\n"
        "    model_type = 'sensevoice'\n\n"
        "class ModelPaths:\n"
        "    model_dir = Path() / 'models'\n"
        "    sensevoice_dir = model_dir / 'SenseVoice-Small'\n"
        "    fun_asr_nano_gguf_dir = model_dir / \"Fun-ASR-Nano\" # flat v2.6 installation\n");
    const auto legacy_models = installed_model_choices(scratch.native());
    if (legacy_models.size() != 3 || legacy_models[0].id != L"sensevoice" ||
        legacy_models[1].id != L"fun_asr_nano" || legacy_models[2].id != L"qwen_asr") {
        std::cerr << "The expected configured flat Windows models are missing\n";
        return 1;
    }
    if (resolve_default_model(scratch.native(), legacy_models) != L"sensevoice") {
        std::cerr << "The configured SenseVoice default was not retained\n";
        return 1;
    }
}
