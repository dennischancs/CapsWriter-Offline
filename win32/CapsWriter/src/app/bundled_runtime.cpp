#include "app/bundled_runtime.h"
#include "capswriter_runtime.h"
#include "resource.h"

#include <windows.h>
#include <bcrypt.h>
#include <compressapi.h>
#include <shlobj.h>

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <type_traits>
#include <vector>

namespace fs = std::filesystem;

#ifdef CAPSWRITER_RUNTIME_SHA256
namespace {
constexpr std::string_view kMagic = "CAPSRT01";
constexpr std::string_view kDigest = CAPSWRITER_RUNTIME_SHA256;
constexpr wchar_t kExecutable[] = L"CapsWriterRuntime.exe";
constexpr wchar_t kComplete[] = L".complete";
constexpr DWORD kDirectory = FILE_ATTRIBUTE_DIRECTORY;
constexpr DWORD kReparse = FILE_ATTRIBUTE_REPARSE_POINT;

bool PlainPath(const fs::path& path, bool directory) {
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & kReparse) &&
        ((attributes & kDirectory) != 0) == directory;
}

bool MakeDirectory(const fs::path& path) {
    return CreateDirectoryW(path.c_str(), nullptr) ||
        (GetLastError() == ERROR_ALREADY_EXISTS && PlainPath(path, true));
}

struct CloseFile {
    void operator()(HANDLE file) const { CloseHandle(file); }
};

bool WriteNewFile(const fs::path& path, std::span<const BYTE> bytes) {
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    const std::unique_ptr<void, CloseFile> handle(file);
    if (bytes.empty()) return true;
    DWORD written = 0;
    return WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
        written == bytes.size();
}

bool IsReady(const fs::path& root) {
    return PlainPath(root, true) && PlainPath(root / kComplete, false) &&
        PlainPath(root / kExecutable, false) && PlainPath(root / L"_internal", true) &&
        PlainPath(root / L"media", true) && PlainPath(root / L"media/ffmpeg.exe", false) &&
        PlainPath(root / L"media/ffprobe.exe", false);
}

std::span<const BYTE> RuntimeResource() {
    auto resource = FindResourceW(nullptr, MAKEINTRESOURCEW(IDR_CAPSWRITER_RUNTIME), RT_RCDATA);
    if (!resource) return {};
    const auto loaded = LoadResource(nullptr, resource);
    const auto* bytes = loaded ? static_cast<const BYTE*>(LockResource(loaded)) : nullptr;
    return bytes ? std::span<const BYTE>(bytes, SizeofResource(nullptr, resource))
                 : std::span<const BYTE>{};
}

bool VerifyDigest(std::span<const BYTE> bytes) {
    std::array<BYTE, 32> hash{};
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, const_cast<BYTE*>(bytes.data()),
                  static_cast<ULONG>(bytes.size()), hash.data(), static_cast<ULONG>(hash.size())) < 0)
        return false;
    constexpr std::string_view hex = "0123456789abcdef";
    for (size_t i = 0; i < hash.size(); ++i) {
        if (kDigest[2 * i] != hex[hash[i] >> 4] || kDigest[2 * i + 1] != hex[hash[i] & 15])
            return false;
    }
    return true;
}

bool ReadU32(std::span<const BYTE>& remaining, uint32_t& value) {
    if (remaining.size() < sizeof(value)) return false;
    value = static_cast<uint32_t>(remaining[0]) |
        (static_cast<uint32_t>(remaining[1]) << 8) |
        (static_cast<uint32_t>(remaining[2]) << 16) |
        (static_cast<uint32_t>(remaining[3]) << 24);
    remaining = remaining.subspan(sizeof(value));
    return true;
}

bool IsDeviceName(std::wstring_view name) {
    name = name.substr(0, name.find(L'.'));
    const auto equals = [&](std::wstring_view candidate) {
        return CompareStringOrdinal(name.data(), static_cast<int>(name.size()),
            candidate.data(), static_cast<int>(candidate.size()), TRUE) == CSTR_EQUAL;
    };
    if (equals(L"CON") || equals(L"PRN") || equals(L"AUX") || equals(L"NUL") ||
        equals(L"CONIN$") || equals(L"CONOUT$")) return true;
    if (name.size() != 4 || std::wstring_view(L"123456789¹²³").find(name.back()) == name.npos)
        return false;
    name.remove_suffix(1);
    return equals(L"COM") || equals(L"LPT");
}

bool SafeRelativePath(std::span<const BYTE> input, fs::path& result) {
    if (input.empty() || input.size() > 32767) return false;
    const auto* utf8 = reinterpret_cast<const char*>(input.data());
    const auto size = static_cast<int>(input.size());
    const auto count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, size, nullptr, 0);
    if (count <= 0) return false;
    std::wstring decoded(count, L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, size, decoded.data(), count) != count)
        return false;

    std::wstring_view remaining(decoded);
    for (;;) {
        const auto separator = remaining.find(L'/');
        const auto part = remaining.substr(0, separator);
        if (part.empty() || part.back() == L'.' || part.back() == L' ' ||
            part.find_first_of(L"\\:<>\"|?*") != part.npos || IsDeviceName(part)) return false;
        for (const wchar_t ch : part) {
            if (ch < 32) return false;
        }
        result /= part;
        if (separator == remaining.npos) return true;
        remaining.remove_prefix(separator + 1);
    }
}

bool MakeParentDirectories(const fs::path& staging, const fs::path& relative) {
    auto parent = staging;
    for (const auto& part : relative.parent_path()) {
        parent /= part;
        if (!MakeDirectory(parent)) return false;
    }
    return true;
}

// CAPSRT01 contains a LE entry count, then each file's UTF-8 path length,
// raw length and stored length followed by its path and file data.
bool Unpack(std::span<const BYTE> bytes, const fs::path& staging) {
    if (bytes.size() < kMagic.size() ||
        std::string_view(reinterpret_cast<const char*>(bytes.data()), kMagic.size()) != kMagic)
        return false;
    bytes = bytes.subspan(kMagic.size());
    uint32_t count = 0;
    if (!ReadU32(bytes, count) || count == 0 || count > 20000) return false;

    DECOMPRESSOR_HANDLE handle = nullptr;
    if (!CreateDecompressor(COMPRESS_ALGORITHM_XPRESS_HUFF, nullptr, &handle)) return false;
    const std::unique_ptr<std::remove_pointer_t<DECOMPRESSOR_HANDLE>, decltype(&CloseDecompressor)>
        decompressor(handle, CloseDecompressor);
    std::vector<BYTE> output;
    uint64_t total = 0;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t path_size = 0, raw_size = 0, stored_size = 0;
        if (!ReadU32(bytes, path_size) || !ReadU32(bytes, raw_size) || !ReadU32(bytes, stored_size) ||
            path_size > bytes.size() || stored_size > bytes.size() - path_size ||
            stored_size > raw_size || (total += raw_size) > (2ull << 30) || raw_size > (512u << 20))
            return false;

        fs::path relative;
        if (!SafeRelativePath(bytes.first(path_size), relative) ||
            !MakeParentDirectories(staging, relative)) return false;
        auto data = bytes.subspan(path_size, stored_size);
        bytes = bytes.subspan(static_cast<size_t>(path_size) + stored_size);

        if (stored_size < raw_size) {
            output.resize(raw_size);
            SIZE_T written = 0;
            if (!Decompress(handle, const_cast<BYTE*>(data.data()), data.size(),
                            output.data(), output.size(), &written) || written != output.size())
                return false;
            data = output;
        }
        if (!WriteNewFile(staging / relative, data)) return false;
    }
    return bytes.empty();
}

struct StagingDirectory {
    fs::path path;
    ~StagingDirectory() {
        if (!path.empty()) {
            std::error_code error;
            fs::remove_all(path, error);
        }
    }
};

fs::path CacheDirectory() {
    PWSTR folder = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &folder))) return {};
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> local(folder, CoTaskMemFree);
    auto product = fs::path(local.get()) / L"CapsWriter";
    if (!MakeDirectory(product)) return {};
    auto cache = product / L"Runtime";
    return MakeDirectory(cache) ? cache : fs::path{};
}
} // namespace
#endif

fs::path EnsureBundledRuntime(std::wstring& error) {
#ifndef CAPSWRITER_RUNTIME_SHA256
    error = L"这个 CapsWriter.exe 未包含运行组件。请使用正式发布的 CapsWriter.exe。";
    return {};
#else
    const auto cache = CacheDirectory();
    if (cache.empty()) {
        error = L"无法访问 CapsWriter 运行组件的本地缓存。请检查当前用户的本地应用数据目录。";
        return {};
    }
    const auto destination = cache / kDigest;
    if (IsReady(destination)) return destination / kExecutable;

    const auto archive = RuntimeResource();
    if (archive.empty() || !VerifyDigest(archive)) {
        error = L"CapsWriter.exe 的运行组件不完整。请重新下载程序。";
        return {};
    }

    GUID id{};
    wchar_t name[40]{};
    error = L"无法写入 CapsWriter 运行组件。请检查本地应用数据目录的权限和可用磁盘空间。";
    if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, name, static_cast<int>(std::size(name)))) return {};
    auto temporary = cache / (std::wstring(L"extract-") + name);
    if (!CreateDirectoryW(temporary.c_str(), nullptr)) return {};
    StagingDirectory staging{std::move(temporary)};
    if (!Unpack(archive, staging.path) || !WriteNewFile(staging.path / kComplete, {}) ||
        !IsReady(staging.path)) return {};

    // The cache is exposed as a directory only after extraction completes.
    if (MoveFileExW(staging.path.c_str(), destination.c_str(), MOVEFILE_WRITE_THROUGH)) {
        staging.path.clear();
    } else if (!IsReady(destination)) {
        error += L"\n\n缓存位置：" + destination.native();
        return {};
    }
    error.clear();
    return destination / kExecutable;
#endif
}
