module;

#include <fcntl.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstdlib>
#include <expected>
#include <string>
#include <system_error>

module ngine.filesystem;

import :platform;

namespace ngine::filesystem {

// Nach der XDG Base Directory Specification: $XDG_DATA_HOME, wenn es ein absoluter Pfad ist,
// sonst ~/.local/share. Pfade unter Linux sind Bytes; wir nehmen sie als UTF-8.
std::expected<std::string, std::string> platform_user_data_dir() {
    // Niemand ändert die Umgebung, während das Programm läuft.
    // NOLINTNEXTLINE(concurrency-mt-unsafe)
    if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg != nullptr && xdg[0] == '/') {
        return std::string{xdg};
    }
    // NOLINTNEXTLINE(concurrency-mt-unsafe)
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
                               std::generic_category().message(errno));
    }
    return std::string{buffer.data(), static_cast<std::size_t>(length)};
}

// fsync() wirkt auf die Datei, nicht auf den Deskriptor: Es schreibt auch, was über einen anderen
// geschrieben wurde. Ordner lassen sich genauso behandeln.
std::expected<void, std::string> platform_sync(const std::string& path, bool folder) {
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): open() gibt es nur so.
    const int file = open(path.c_str(), O_RDONLY | O_CLOEXEC | (folder ? O_DIRECTORY : 0));
    if (file < 0) {
        return std::unexpected(std::generic_category().message(errno));
    }
    int result = 0;
    do {
        result = fsync(file);
    } while (result != 0 && errno == EINTR);
    const int error = result != 0 ? errno : 0;
    close(file);
    // EINVAL: Dieses Dateisystem kann es nicht (z. B. manche Netzlaufwerke); dann eben ohne.
    if (error != 0 && error != EINVAL) {
        return std::unexpected(std::generic_category().message(error));
    }
    return {};
}

} // namespace ngine::filesystem
