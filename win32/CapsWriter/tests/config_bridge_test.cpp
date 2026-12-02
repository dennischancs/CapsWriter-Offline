#include "config/config_bridge.h"

#include <windows.h>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>

namespace {
constexpr std::string_view kDump = R"({
    "client":{"sections":[{"fields":[
        {"id":"ClientConfig.addr","text":"测试.example"},
        {"id":"ClientConfig.port","text":"6016"},
        {"id":"ClientConfig.threshold","text":"0.3"}
    ]}]},
    "server":{"sections":[{"fields":[
        {"id":"ServerConfig.model_type","text":"qwen_asr"},
        {"id":"ServerConfig.qwen_mlx_variant","text":"1.7b-8bit"}
    ]}]}
})";

int ApplyFixture() {
    const std::string input((std::istreambuf_iterator<char>(std::cin)), {});
    if (input.find("ClientConfig.addr") != std::string::npos &&
        input.find("更新.example") != std::string::npos &&
        input.find("ClientConfig.threshold") != std::string::npos &&
        input.find("0.42") != std::string::npos &&
        input.find("ServerConfig.model_type") != std::string::npos &&
        input.find("sensevoice") != std::string::npos &&
        input.find("ClientConfig.port") == std::string::npos) {
        std::cout << R"({"ok":true})";
        return 0;
    }
    if (input.find("ServerConfig.qwen_gguf_variant") != std::string::npos &&
        input.find("0.6b-mxfp4") != std::string::npos &&
        input.find("ServerConfig.qwen_mlx_variant") == std::string::npos) {
        std::cout << R"({"ok":true})";
        return 0;
    }
    std::cerr << "配置值无效";
    return 1;
}
}

int wmain(int argc, wchar_t** argv) {
    if (argc > 1) {
        if (argc != 6 || std::wstring_view(argv[1]) != L"-X" || std::wstring_view(argv[2]) != L"utf8" ||
            std::wstring_view(argv[3]) != L"-m" || std::wstring_view(argv[4]) != L"core.tools.config_form") return 1;
        if (std::wstring_view(argv[5]) == L"dump") {
            std::cout << kDump << std::string(65536, ' ');
            return 0;
        }
        if (std::wstring_view(argv[5]) == L"apply") return ApplyFixture();
        return 1;
    }

    wchar_t executable[32768]{};
    const DWORD length = GetModuleFileNameW(nullptr, executable, static_cast<DWORD>(std::size(executable)));
    if (!length || length == std::size(executable)) return 1;
    ConfigBridge bridge(L"", executable);
    const auto initial = bridge.DumpConfig();
    if (!initial.fields || initial.fields->address != L"测试.example" || initial.fields->port != L"6016"
        || initial.fields->threshold != L"0.3" || initial.fields->model != L"qwen_asr"
        || initial.fields->qwen_gguf_variant != L"auto") return 2;

    auto edited = *initial.fields;
    edited.address = L"更新.example";
    edited.threshold = L"0.42";
    edited.model = L"sensevoice";
    const auto applied = bridge.ApplyConfig(*initial.fields, edited);
    if (!applied.fields || applied.fields->address != edited.address) return 3;

    edited.threshold = L"invalid";
    const auto rejected = bridge.ApplyConfig(*initial.fields, edited);
    if (rejected.fields || rejected.error != L"配置值无效") return 4;
    // Activate the JSON parser again after multiple worker apartment teardowns.
    const auto reread = bridge.DumpConfig();
    if (!reread.fields || reread.fields->address != initial.fields->address) return 5;

    edited = *reread.fields;
    edited.qwen_gguf_variant = L"0.6b-mxfp4";
    const auto quantized = bridge.ApplyConfig(*reread.fields, edited);
    if (!quantized.fields || quantized.fields->qwen_gguf_variant != edited.qwen_gguf_variant) return 6;
}
