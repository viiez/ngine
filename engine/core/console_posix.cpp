module;

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <string>
#include <string_view>

module ngine.core;

import :console;

namespace ngine::log::detail {

// Terminals unter Linux erwarten UTF-8; nichts zu tun.
void prepare_console() noexcept {}

std::FILE* open_log_file(std::string_view utf8_path) noexcept {
    const std::string path{utf8_path};
    // Erst sperren, dann leeren: fopen() mit "w" würde das Log einer laufenden Instanz löschen.
    // O_CLOEXEC, damit gestartete Programme die Sperre nicht behalten.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): open() gibt es nur so.
    const int file = open(path.c_str(), O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
    if (file < 0) {
        return nullptr;
    }
    // Andere Fehler: Dieses Dateisystem kennt keine Sperren; dann eben ohne.
    if (flock(file, LOCK_EX | LOCK_NB) != 0 && errno == EWOULDBLOCK) {
        close(file);
        return nullptr;
    }
    struct stat info{};
    if (fstat(file, &info) == 0 && S_ISREG(info.st_mode) && ftruncate(file, 0) != 0) {
        close(file);
        return nullptr;
    }
    std::FILE* stream = fdopen(file, "wb");
    if (stream == nullptr) {
        close(file);
    }
    return stream;
}

} // namespace ngine::log::detail
