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
        std::ofstream out(path, std::ios::binary);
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
    const auto install_qwen = [&](const fs::path& dir, std::string_view llm = "fixture") {
        make_file(dir / L"qwen3_asr_encoder_frontend.onnx");
        make_file(dir / L"qwen3_asr_encoder_backend.onnx");
        make_file(dir / L"qwen3_asr_llm.gguf", llm);
    };
    const auto check = [&](std::initializer_list<std::wstring_view> expected, std::wstring_view warmup,
                           std::string_view description) {
        const auto models = installed_model_choices(scratch.native());
        std::vector<std::wstring_view> ids;
        for (const auto& model : models) ids.push_back(model.id);
        const auto startup = resolve_default_model(scratch.native(), models);
        if (ids == std::vector<std::wstring_view>(expected) && startup == warmup) return true;
        std::cerr << "Unexpected model catalog or startup request for " << description << '\n';
        std::wcerr << L"Models:";
        for (const auto id : ids) std::wcerr << L' ' << id;
        std::wcerr << L"\nStartup request: " << startup << L'\n';
        return false;
    };

    make_file(L"models/mlx/Fun-ASR-Nano-2512/model.safetensors");
    make_file(L"models/Qwen3-ASR/Qwen3-ASR-0.6B/qwen3_asr_llm.gguf");
    install_sensevoice(bundled_sensevoice, "");
    if (!installed_model_choices(scratch.native()).empty()) {
        std::cerr << "Incomplete files or MLX models appeared as installed\n";
        return 1;
    }

    install_sensevoice(bundled_sensevoice);
    install_funasr(bundled_funasr);
    const fs::path qwen = L"models/Qwen3-ASR/Qwen3-ASR-1.7B";
    const auto six_bit = qwen.parent_path() / L"Qwen3-ASR-1.7B-6bit";
    const auto four_bit = qwen.parent_path() / L"Qwen3-ASR-1.7B-4bit";
    const auto mxfp4 = qwen.parent_path() / L"Qwen3-ASR-0.6B-MXFP4";
    install_qwen(qwen);
    install_qwen(six_bit);
    install_qwen(mxfp4);
    make_file(L"config_server.py", "class ServerConfig:\n"
        "    model_type = 'qwen_asr'\n    qwen_mlx_variant = '0.6b'\n\n"
        "class ModelPaths:\n"
        "    model_dir = Path() / 'models'\n"
        "    sensevoice_dir = model_dir / 'SenseVoice-Small' / 'Sensevoice-Small-ONNX'\n"
        "    fun_asr_nano_gguf_dir = model_dir / 'Fun-ASR-Nano' / 'Fun-ASR-Nano-GGUF'\n");
    if (!check({L"sensevoice", L"fun_asr_nano", L"qwen_asr:1.7b-6bit", L"qwen_asr:legacy", L"qwen_asr:0.6b-mxfp4"},
               L"qwen_asr", "quantized models on an untouched v2.6 install")) return 1;

    const auto qwen_17_label = [&]() -> std::wstring {
        for (const auto& model : installed_model_choices(scratch.native())) {
            if (model.id == L"qwen_asr:legacy") return model.label;
        }
        return {};
    };
    install_qwen(four_bit, "");
    if (qwen_17_label() != L"Qwen3-ASR 1.7B") {
        std::cerr << "Incomplete 4bit directory replaced the complete legacy model\n";
        return 1;
    }
    install_qwen(four_bit);
    if (!check({L"sensevoice", L"fun_asr_nano", L"qwen_asr:1.7b-6bit", L"qwen_asr:legacy", L"qwen_asr:0.6b-mxfp4"},
               L"qwen_asr", "both 1.7B directory names")) return 1;
    if (qwen_17_label() != L"Qwen3-ASR 1.7B 4bit") {
        std::cerr << "Complete 4bit directory did not take precedence over the legacy directory\n";
        return 1;
    }
    fs::remove(scratch / qwen / L"qwen3_asr_llm.gguf");
    fs::remove(scratch / six_bit / L"qwen3_asr_llm.gguf");
    if (!check({L"sensevoice", L"fun_asr_nano", L"qwen_asr:legacy", L"qwen_asr:0.6b-mxfp4"},
               L"qwen_asr", "4bit and MXFP4 fallback with missing 6bit and no legacy decoder")) return 1;
    if (qwen_17_label() != L"Qwen3-ASR 1.7B 4bit") return 1;
    fs::remove_all(scratch / four_bit);
    install_qwen(qwen);
    install_qwen(six_bit);

    fs::remove_all(scratch / bundled_sensevoice);
    fs::remove_all(scratch / bundled_funasr);
    install_sensevoice(flat_sensevoice);
    install_funasr(flat_funasr);
    make_file(L"config_server.py", "class ServerConfig:\n"
        "    # model_type = 'qwen_asr'\n"
        "    model_type = 'sensevoice'\n\n"
        "class ModelPaths:\n"
        "    model_dir = Path() / 'models'\n"
        "    sensevoice_dir = model_dir / 'SenseVoice-Small'\n"
        "    fun_asr_nano_gguf_dir = model_dir / \"Fun-ASR-Nano\" # flat v2.6 installation\n");
    if (!check({L"sensevoice", L"fun_asr_nano", L"qwen_asr:1.7b-6bit", L"qwen_asr:legacy", L"qwen_asr:0.6b-mxfp4"},
               L"sensevoice", "configured flat v2.6 model directories")) return 1;

    const fs::path override_root = L"自定义 模型";
    const auto relative = [&](const fs::path& model) { return override_root / model.lexically_relative(L"models"); };
    install_sensevoice(relative(flat_sensevoice));
    install_funasr(relative(flat_funasr));
    install_qwen(relative(qwen));
    install_qwen(relative(six_bit));
    install_qwen(relative(mxfp4), "");
    const auto configure = [&](std::string_view engine, std::string_view preference = "") {
        auto config = std::string("class ServerConfig:\n    model_type = '") + std::string(engine) + "'\n";
        config += "    qwen_mlx_variant = '0.6b-8bit'\n";
        if (!preference.empty())
            config += "    qwen_gguf_variant = '" + std::string(preference) + "'\n";
        config +=
            "\nclass ModelPaths:\n"
            "    model_dir = Path() / '自定义 模型'\n"
            "    sensevoice_dir = model_dir / 'SenseVoice-Small' / 'Sensevoice-Small-ONNX'\n";
        make_file(L"config_server.py", config);
    };
    configure("qwen_asr");
    if (!check({L"sensevoice", L"fun_asr_nano", L"qwen_asr:1.7b-6bit", L"qwen_asr:legacy"},
               L"qwen_asr", "model_dir override and empty decoder")) return 1;
    install_qwen(relative(mxfp4));
    configure("qwen_asr", "0.6B-MXFP4");
    if (!check({L"sensevoice", L"fun_asr_nano", L"qwen_asr:1.7b-6bit", L"qwen_asr:legacy", L"qwen_asr:0.6b-mxfp4"},
               L"qwen_asr:0.6b-mxfp4", "explicit Qwen preference and variant priority")) return 1;
    configure("qwen_asr", "auto");
    fs::remove(scratch / relative(six_bit) / L"qwen3_asr_encoder_backend.onnx");
    if (!check({L"sensevoice", L"fun_asr_nano", L"qwen_asr:legacy", L"qwen_asr:0.6b-mxfp4"},
               L"qwen_asr", "auto with incomplete 6bit weights")) return 1;
    fs::remove_all(scratch / relative(qwen));
    if (!check({L"sensevoice", L"fun_asr_nano", L"qwen_asr:0.6b-mxfp4"},
               L"qwen_asr", "auto with MXFP4 as the last Qwen variant")) return 1;
    fs::remove_all(scratch / relative(mxfp4));
    if (!check({L"sensevoice", L"fun_asr_nano"}, L"sensevoice", "non-Qwen fallback")) return 1;

    const fs::path custom_qwen = L"自选 #模型/旧版";
    make_file(custom_qwen / L"前端.onnx");
    make_file(custom_qwen / L"后端.onnx");
    make_file(custom_qwen / L"解码.gguf");
    const auto custom_native = (scratch / custom_qwen).make_preferred().u8string();
    const auto configure_custom_qwen = [&](std::string_view decoder) {
        auto config = std::string(
            "class ServerConfig:\r\n"
            "    model_type = 'qwen_asr'\r\n"
            "\r\nclass ModelPaths: # model discovery\r\n"
            "    model_dir = Path()\r\n"
            "    qwen3_asr_gguf_dir = Path(r'") +
            std::string(custom_native.begin(), custom_native.end()) +
            "')  # absolute Windows path\r\n"
            "    qwen3_asr_gguf_encoder_frontend = qwen3_asr_gguf_dir / '前端.onnx'\r\n"
            "    qwen3_asr_gguf_encoder_backend = qwen3_asr_gguf_dir / '后端.onnx'\r\n"
            "    qwen3_asr_gguf_llm_decode = qwen3_asr_gguf_dir / '解码.gguf'\r\n"
            "\r\nclass Qwen3ASRGGUFArgs:\r\n"
            "    model_dir = ModelPaths.qwen3_asr_gguf_dir.as_posix()\r\n"
            "    encoder_frontend_fn = ModelPaths.qwen3_asr_gguf_encoder_frontend.name\r\n"
            "    encoder_backend_fn = '后端.onnx'\r\n"
            "    llm_fn = ";
        make_file(L"config_server.py", config + std::string(decoder) + "\r\n");
    };
    install_qwen(four_bit.lexically_relative(L"models"));
    configure_custom_qwen("ModelPaths.qwen3_asr_gguf_llm_decode.name");
    if (!check({L"qwen_asr:legacy"}, L"qwen_asr", "renamed Qwen files")) return 1;
    if (qwen_17_label() != L"Qwen3-ASR 1.7B") return 1;
    configure_custom_qwen("'不存在.gguf'");
    if (!check({}, L"", "missing engine file")) return 1;
    configure_custom_qwen("os.getenv('NON_LITERAL')");
    if (!check({}, L"", "unresolved model path expressions")) return 1;

    install_sensevoice(bundled_sensevoice);
    make_file(L"自选 #模型/SenseVoice/编码器.onnx");
    make_file(L"config_server.py", "class ServerConfig:\n"
        "    model_type = 'sensevoice'\n"
        "class ModelPaths:\n"
        "    sensevoice_encoder = Path() / '自选 #模型\\\\SenseVoice' / '编码器.onnx'\n"
        "class SenseVoiceArgs:\n"
        "    encoder_path = ModelPaths.sensevoice_encoder.as_posix()\n");
    if (!check({L"sensevoice", L"fun_asr_nano", L"qwen_asr:1.7b-6bit", L"qwen_asr:legacy", L"qwen_asr:0.6b-mxfp4"},
               L"sensevoice", "SenseVoice encoder uses a configured backslash path")) return 1;
    fs::remove(scratch / L"自选 #模型/SenseVoice/编码器.onnx");
    if (!check({L"fun_asr_nano", L"qwen_asr:1.7b-6bit", L"qwen_asr:legacy", L"qwen_asr:0.6b-mxfp4"},
               L"fun_asr_nano", "default encoder cannot replace a missing configured file")) return 1;

    const auto args = batch_arguments(L"中文.wav", true, true, false, false, true, false,
                                      "qwen_asr:0.6b-mxfp4", L"batch_transcribe.exe");
    if (args != std::vector<std::wstring>{L"中文.wav", L"--model", L"qwen_asr:0.6b-mxfp4"}) return 1;
}
