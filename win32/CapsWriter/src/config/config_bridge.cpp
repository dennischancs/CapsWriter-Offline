#include "config/config_bridge.h"
#include "process/windows_arguments.h"

#include <windows.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>

#include <algorithm>
#include <memory>
#include <vector>

namespace {
using namespace winrt::Windows::Data::Json;

struct CloseWinHandle {
    void operator()(HANDLE handle) const { CloseHandle(handle); }
};
using UniqueHandle = std::unique_ptr<void, CloseWinHandle>;

// The GUI starts one short command at a time. Restrict inheritance to its two pipes.
struct HandleList {
    LPPROC_THREAD_ATTRIBUTE_LIST attributes = nullptr;
    std::vector<BYTE> buffer;

    ~HandleList() {
        if (attributes) DeleteProcThreadAttributeList(attributes);
    }

    bool Initialize(HANDLE (&handles)[2]) {
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        buffer.resize(size);
        auto* candidate = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buffer.data());
        if (!InitializeProcThreadAttributeList(candidate, 1, 0, &size)) return false;
        attributes = candidate;
        return UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                         handles, sizeof(handles), nullptr, nullptr) != FALSE;
    }
};

bool OpenPipe(UniqueHandle& read, UniqueHandle& write, bool child_reads) {
    SECURITY_ATTRIBUTES security = {sizeof(security), nullptr, TRUE};
    HANDLE reader = nullptr, writer = nullptr;
    if (!CreatePipe(&reader, &writer, &security, 4096)) return false;
    read.reset(reader);
    write.reset(writer);
    return SetHandleInformation(child_reads ? writer : reader, HANDLE_FLAG_INHERIT, 0) != FALSE;
}

bool DrainPipe(HANDLE pipe, std::string& output) {
    char buffer[4096];
    DWORD available = 0;
    while (PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr) && available) {
        DWORD count = 0;
        if (!ReadFile(pipe, buffer, std::min(available, static_cast<DWORD>(sizeof(buffer))), &count, nullptr))
            return false;
        if (output.size() + count > 2 * 1024 * 1024) return false;
        output.append(buffer, count);
    }
    return true;
}

std::optional<std::wstring> FindField(const JsonObject& page, std::wstring_view id) {
    for (const auto& section : page.GetNamedArray(L"sections")) {
        for (const auto& field : section.GetObject().GetNamedArray(L"fields")) {
            auto object = field.GetObject();
            if (std::wstring_view(object.GetNamedString(L"id")) == id)
                return std::wstring(object.GetNamedString(L"text"));
        }
    }
    return std::nullopt;
}

void AddUpdate(JsonArray updates, std::wstring_view id, std::wstring_view before, std::wstring_view after) {
    if (before == after) return;
    JsonObject update;
    update.Insert(L"id", JsonValue::CreateStringValue(id));
    update.Insert(L"value", JsonValue::CreateStringValue(after));
    updates.Append(update);
}

struct Apartment {
    Apartment() { winrt::init_apartment(); }
    ~Apartment() {
        // Release cached JSON activation factories before a worker tears down its apartment.
        winrt::clear_factory_cache();
        winrt::uninit_apartment();
    }
};
}

ConfigBridge::ConfigBridge(std::wstring root_dir, std::wstring runtime_exe)
    : root_dir_(std::move(root_dir)), runtime_exe_(std::move(runtime_exe)) {}

ConfigBridge::RunResult ConfigBridge::Run(const wchar_t* command, const std::string& input) const {
    UniqueHandle output_read, output_write, input_read, input_write;
    if (!OpenPipe(output_read, output_write, false) || !OpenPipe(input_read, input_write, true))
        return {{}, L"无法连接到配置工具。"};
    // Each request fits in the stdin pipe before we begin draining stdout.
    if (input.size() > 4096) return {{}, L"配置内容过长。"};

    HANDLE child_handles[] = {input_read.get(), output_write.get()};
    HandleList handle_list;
    if (!handle_list.Initialize(child_handles)) return {{}, L"无法连接到配置工具。"};

    std::wstring cmd;
    AppendQuotedArgument(cmd, runtime_exe_);
    cmd += L" config ";
    cmd += command;
    cmd += L" --root ";
    AppendQuotedArgument(cmd, root_dir_);

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = input_read.get();
    startup.StartupInfo.hStdOutput = output_write.get();
    startup.StartupInfo.hStdError = output_write.get();
    startup.lpAttributeList = handle_list.attributes;
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(runtime_exe_.c_str(), cmd.data(), nullptr, nullptr, TRUE,
                        CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr,
                        root_dir_.empty() ? nullptr : root_dir_.c_str(), &startup.StartupInfo, &process)) {
        return {{}, L"无法启动内置配置工具。请重新启动 CapsWriter 后重试。"};
    }
    UniqueHandle child(process.hProcess);
    CloseHandle(process.hThread);
    input_read.reset();
    output_write.reset();
    if (!input.empty()) {
        DWORD count = 0;
        if (!WriteFile(input_write.get(), input.data(), static_cast<DWORD>(input.size()), &count, nullptr)
            || count != input.size()) {
            TerminateProcess(child.get(), 1);
            return {{}, L"无法将配置写入配置工具。"};
        }
    }
    input_write.reset();

    const ULONGLONG deadline = GetTickCount64() + 15000;
    std::string output;
    do {
        if (!DrainPipe(output_read.get(), output)) break;
        const DWORD wait = WaitForSingleObject(child.get(), 20);
        if (wait == WAIT_OBJECT_0) {
            if (!DrainPipe(output_read.get(), output)) break;
            DWORD exit_code = 1;
            GetExitCodeProcess(child.get(), &exit_code);
            if (exit_code == 0) return {std::move(output), {}};
            auto error = winrt::to_hstring(output.substr(0, 1024));
            return {{}, error.empty() ? L"配置工具执行失败。" : std::wstring(error)};
        }
        if (wait == WAIT_FAILED) break;
    } while (GetTickCount64() < deadline);
    TerminateProcess(child.get(), 1);
    return {{}, L"配置工具未能完成。"};
}

ConfigResult ConfigBridge::DumpConfig() const {
    try {
        Apartment apartment;
        auto result = Run(L"dump");
        if (!result.error.empty()) return {std::nullopt, std::move(result.error)};
        auto document = JsonObject::Parse(winrt::to_hstring(result.output));
        const auto client = document.GetNamedObject(L"client");
        const auto server = document.GetNamedObject(L"server");
        auto address = FindField(client, L"ClientConfig.addr");
        auto port = FindField(client, L"ClientConfig.port");
        auto threshold = FindField(client, L"ClientConfig.threshold");
        auto model = FindField(server, L"ServerConfig.model_type");
        auto variant = FindField(server, L"ServerConfig.qwen_gguf_variant");
        if (address && port && threshold && model)
            return {ConfigFields{*address, *port, *threshold, *model, variant.value_or(L"auto")}, {}};
    } catch (const winrt::hresult_error&) {}
    return {std::nullopt, L"未能读取客户端或服务端配置。"};
}

ConfigResult ConfigBridge::ApplyConfig(const ConfigFields& original, const ConfigFields& edited) const {
    try {
        Apartment apartment;
        JsonArray updates;
        AddUpdate(updates, L"ClientConfig.addr", original.address, edited.address);
        AddUpdate(updates, L"ClientConfig.port", original.port, edited.port);
        AddUpdate(updates, L"ClientConfig.threshold", original.threshold, edited.threshold);
        AddUpdate(updates, L"ServerConfig.model_type", original.model, edited.model);
        AddUpdate(updates, L"ServerConfig.qwen_gguf_variant", original.qwen_gguf_variant, edited.qwen_gguf_variant);
        if (updates.Size() == 0) return {original, {}};

        JsonObject payload;
        payload.Insert(L"updates", updates);
        auto result = Run(L"apply", winrt::to_string(payload.Stringify()));
        if (!result.error.empty()) return {std::nullopt, std::move(result.error)};
        if (JsonObject::Parse(winrt::to_hstring(result.output)).GetNamedBoolean(L"ok")) return {edited, {}};
    } catch (const winrt::hresult_error&) {}
    return {std::nullopt, L"未能写入配置。"};
}
