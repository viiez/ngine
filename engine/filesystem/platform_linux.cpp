module;

#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <expected>
#include <string>

module ngine.filesystem;

import :platform;

namespace ngine::filesystem {

// Nach der XDG Base Directory Specification: $XDG_DATA_HOME, wenn es ein absoluter Pfad ist,
// sonst ~/.local/share. Pfade unter Linux sind Bytes; wir nehmen sie als UTF-8.
std::expected<std::string, std::string> platform_user_data_dir() {
    if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg != nullptr && xdg[0] == '/') {
        return std::string{xdg};
    }
    if (const char* home = std::getenv("HOME"); home != nullptr && home[0] != '\0') {
        return std::string{home} + "/.local/share";
    }
    return std::unexpected(std::string{"Neither XDG_DATA_HOME nor HOME is set"});
}

// Über den Verweis /proc/self/exe.
std::expected<std::string, std::string> platform_executable_path() {
    std::array<char, 4096> buffer{};
    const ssize_t length = readlink("/proc/self/exe", buffer.data(), buffer.size() - 1);
    if (length <= 0) {
        return std::unexpected(std::string{"Path of the application unknown: "} +
                               std::strerror(errno));
    }
    return std::string{buffer.data(), static_cast<std::size_t>(length)};
}

} // namespace ngine::filesystem
