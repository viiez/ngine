module;

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <knownfolders.h>
#include <shlobj.h>

#include <expected>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

module ngine.filesystem;

import :platform;

namespace ngine::filesystem {

// Roaming-AppData, z. B. C:\Users\<Name>\AppData\Roaming.
std::expected<std::string, std::string> platform_user_data_dir() {
    PWSTR folder = nullptr;
    const HRESULT result =
        SHGetKnownFolderPath(FOLDERID_RoamingAppData, KF_FLAG_CREATE, nullptr, &folder);
    if (FAILED(result)) {
        CoTaskMemFree(folder);
        return std::unexpected(std::string{"AppData folder not found"});
    }
    const std::u8string utf8 = std::filesystem::path{folder}.u8string();
    CoTaskMemFree(folder);
    return std::string{utf8.begin(), utf8.end()};
}

// Über GetModuleFileNameW; der Puffer wächst, bis der Pfad hineinpasst.
std::expected<std::string, std::string> platform_executable_path() {
    std::vector<wchar_t> buffer(MAX_PATH);
    while (true) {
        const DWORD length =
            GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (length == 0) {
            return std::unexpected(std::string{"Path of the application unknown"});
        }
        if (length < buffer.size()) {
            const std::u8string utf8 =
                std::filesystem::path{std::wstring{buffer.data(), length}}.u8string();
            return std::string{utf8.begin(), utf8.end()};
        }
        buffer.resize(buffer.size() * 2);
    }
}

// Ordner brauchen unter Windows nichts: NTFS führt über Namen ein Journal und speichert sie nicht
// vor dem Inhalt, der mit FlushFileBuffers() schon auf dem Datenträger ist.
std::expected<void, std::string> platform_sync(const std::string& path, bool folder) {
    if (folder) {
        return {};
    }
    const std::filesystem::path native{std::u8string{path.begin(), path.end()}};
    const HANDLE file = CreateFileW(native.c_str(), GENERIC_WRITE,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return std::unexpected(std::system_category().message(static_cast<int>(GetLastError())));
    }
    const bool flushed = FlushFileBuffers(file) != 0;
    const DWORD error = flushed ? ERROR_SUCCESS : GetLastError();
    CloseHandle(file);
    if (!flushed) {
        return std::unexpected(std::system_category().message(static_cast<int>(error)));
    }
    return {};
}

} // namespace ngine::filesystem
