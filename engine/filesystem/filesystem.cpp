module;

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

module ngine.filesystem;

import ngine.core;
import :platform;

namespace ngine::filesystem {

namespace fs = std::filesystem;

namespace {

fs::path to_path(std::string_view utf8) {
    // Der Konstruktor mit char interpretiert den Text unter Windows in der Codepage des Systems,
    // der mit char8_t immer als UTF-8.
    return fs::path{std::u8string{utf8.begin(), utf8.end()}};
}

std::string error_text(std::string_view action, std::string_view path, const std::error_code& ec) {
    return std::format("{} '{}': {}", action, path, ec.message());
}

// Endung für temporäre Dateien, je Aufruf und Prozess anders: Schreiben zwei dieselbe Datei, hat
// jeder seine eigene, und eine der beiden Fassungen gewinnt ganz. Endet auf „.tmp“, damit der
// FileWatcher sie übergeht.
std::string temporary_suffix() {
    static const u32 process = std::random_device{}();
    static std::atomic<u32> counter{0};
    return std::format(".{:08x}-{}.tmp", process, counter.fetch_add(1, std::memory_order_relaxed));
}

template <typename Container>
Result<Container> read_into(std::string_view path) {
    const fs::path native = to_path(path);
    std::error_code status_ec;
    if (fs::is_directory(native, status_ec)) {
        // Unter Linux lässt sich ein Ordner öffnen und nennt eine unsinnige Größe.
        return std::unexpected(std::format("Cannot read file '{}': it is a folder", path));
    }
    std::ifstream file{native, std::ios::binary | std::ios::ate};
    if (!file) {
        // Vor allem fehlende Rechte sind etwas anderes als eine fehlende Datei.
        std::error_code ec;
        const fs::file_status state = fs::status(native, ec);
        if (state.type() == fs::file_type::not_found) {
            return std::unexpected(std::format("File '{}' does not exist", path));
        }
        return std::unexpected(ec ? error_text("Cannot open file", path, ec)
                                  : std::format("Cannot open file '{}'", path));
    }
    const std::streamoff size = file.tellg();
    if (size < 0) {
        return std::unexpected(std::format("Size of '{}' unknown", path));
    }
    Container data(static_cast<usize>(size), typename Container::value_type{});
    file.seekg(0);
    if (size > 0 && !file.read(reinterpret_cast<char*>(data.data()), size)) {
        return std::unexpected(std::format("Cannot read file '{}'", path));
    }
    return data;
}

} // namespace

std::string path_to_utf8(const fs::path& path) {
    const std::u8string text = path.u8string();
    return std::string{text.begin(), text.end()};
}

// Wie path_to_utf8, aber mit „/“ als Trenner auf allen Plattformen.
std::string generic_utf8(const fs::path& path) {
    const std::u8string text = path.generic_u8string();
    return std::string{text.begin(), text.end()};
}

Result<std::vector<std::byte>> read_file(std::string_view path) {
    return read_into<std::vector<std::byte>>(path);
}

Result<std::string> read_text(std::string_view path) {
    return read_into<std::string>(path);
}

Result<void> write_file(std::string_view path, std::span<const std::byte> data, Sync sync) {
    const fs::path target = to_path(path);
    std::error_code ec;
    if (target.has_parent_path()) {
        fs::create_directories(target.parent_path(), ec);
        if (ec) {
            return std::unexpected(error_text("Folder for", path, ec));
        }
    }

    fs::path temporary = target;
    temporary += temporary_suffix();
    {
        std::ofstream file{temporary, std::ios::binary | std::ios::trunc};
        if (!file) {
            return std::unexpected(std::format("Cannot create file '{}'", path_to_utf8(temporary)));
        }
        file.write(reinterpret_cast<const char*>(data.data()),
                   static_cast<std::streamsize>(data.size()));
        file.flush();
        if (!file) {
            file.close();
            fs::remove(temporary, ec);
            return std::unexpected(std::format("Writing to '{}' failed", path));
        }
    }

    if (sync == Sync::Yes) {
        // Ohne das darf das Dateisystem den neuen Namen vor dem Inhalt speichern.
        if (auto synced = platform_sync(path_to_utf8(temporary), false); !synced) {
            fs::remove(temporary, ec);
            return std::unexpected(std::format("Writing to '{}' failed: {}", path, synced.error()));
        }
    }

    // Ersetzt eine vorhandene Datei, auch unter Windows (MoveFileEx mit REPLACE_EXISTING).
    fs::rename(temporary, target, ec);
    if (ec) {
        std::error_code ignored;
        fs::remove(temporary, ignored);
        return std::unexpected(error_text("Rename to", path, ec));
    }
    if (sync == Sync::Yes) {
        // Der neue Name steht im Ordner, nicht in der Datei.
        const fs::path folder = target.has_parent_path() ? target.parent_path() : fs::path{"."};
        if (auto synced = platform_sync(path_to_utf8(folder), true); !synced) {
            return std::unexpected(std::format("Folder for '{}': {}", path, synced.error()));
        }
    }
    return {};
}

Result<void> write_text(std::string_view path, std::string_view text, Sync sync) {
    return write_file(path, std::as_bytes(std::span{text.data(), text.size()}), sync);
}

bool exists(std::string_view path) noexcept {
    std::error_code ec;
    try {
        return fs::exists(to_path(path), ec);
    } catch (...) {
        // Nur bei Speichermangel beim Umwandeln des Pfads.
        return false;
    }
}

bool is_directory(std::string_view path) noexcept {
    std::error_code ec;
    try {
        return fs::is_directory(to_path(path), ec);
    } catch (...) {
        return false;
    }
}

Result<void> create_directories(std::string_view path) {
    std::error_code ec;
    fs::create_directories(to_path(path), ec);
    if (ec) {
        return std::unexpected(error_text("Folder", path, ec));
    }
    return {};
}

Result<void> remove(std::string_view path) {
    std::error_code ec;
    fs::remove_all(to_path(path), ec);
    if (ec) {
        return std::unexpected(error_text("Deletion of", path, ec));
    }
    return {};
}

Result<void> rename(std::string_view from, std::string_view to) {
    std::error_code ec;
    fs::rename(to_path(from), to_path(to), ec);
    if (ec) {
        return std::unexpected(error_text("Rename of", from, ec));
    }
    return {};
}

std::string join(std::string_view path, std::string_view name) {
    return path_to_utf8(to_path(path) / to_path(name));
}

std::string normalize(std::string_view path) {
    std::error_code ec;
    fs::path absolute = fs::absolute(to_path(path), ec);
    if (ec) {
        absolute = to_path(path);
    }
    std::string text = generic_utf8(absolute.lexically_normal());
    // „ordner/“ und „ordner“ sollen gleich aussehen.
    while (text.size() > 1 && text.back() == '/' && text[text.size() - 2] != ':') {
        text.pop_back();
    }
    return text;
}

std::string relative(std::string_view path, std::string_view base) {
    const fs::path normal_path = to_path(normalize(path));
    const fs::path normal_base = to_path(normalize(base));
    const fs::path result = normal_path.lexically_relative(normal_base);
    if (result.empty()) {
        return {};
    }
    std::string text = generic_utf8(result);
    if (text == "." || text == ".." || text.starts_with("../")) {
        return {};
    }
    return text;
}

std::string parent_path(std::string_view path) {
    return path_to_utf8(to_path(path).parent_path());
}

std::string file_name(std::string_view path) {
    return path_to_utf8(to_path(path).filename());
}

std::string extension(std::string_view path) {
    std::string text = path_to_utf8(to_path(path).extension());
    std::ranges::transform(text, text.begin(), [](char c) {
        return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    });
    return text;
}

namespace {

i64 ticks(const fs::file_time_type& time) {
    return static_cast<i64>(time.time_since_epoch().count());
}

bool hidden(const fs::path& name) {
    const std::u8string text = name.filename().u8string();
    return !text.empty() && text.front() == u8'.';
}

// Zwischen Auflisten und Abfragen gelöscht, oder ein Link ohne Ziel bzw. auf sich selbst: Den
// Eintrag gibt es für uns nicht. Andere Fehler (Rechte, Datenträger) sagen das nicht.
bool gone(const std::error_code& ec) {
    return ec == std::errc::no_such_file_or_directory || ec == std::errc::not_a_directory ||
           ec == std::errc::too_many_symbolic_link_levels;
}

} // namespace

Result<std::vector<FileEntry>> list_directory(std::string_view path, bool recursive) {
    const fs::path root = to_path(path);
    std::vector<FileEntry> entries;
    // Unterordner, die noch zu lesen sind: Index in entries. Eigene Liste statt
    // recursive_directory_iterator, weil der beim ersten Fehler die ganze Suche beendet.
    std::vector<usize> folders;
    const auto add = [&](const fs::directory_entry& entry) -> std::error_code {
        FileEntry file;
        file.path = generic_utf8(entry.path().lexically_relative(root));
        std::error_code ec;
        const fs::file_status state = entry.status(ec);
        file.directory = fs::is_directory(state);
        if (!ec && !file.directory) {
            file.size = static_cast<u64>(entry.file_size(ec));
            if (ec && !gone(ec) && !fs::is_regular_file(state)) {
                // Geräte und Sockets haben keine Größe.
                return {};
            }
        }
        if (!ec) {
            file.modified = ticks(entry.last_write_time(ec));
        }
        if (ec) {
            return gone(ec) ? std::error_code{} : ec;
        }
        // Links auf Ordner stehen in der Liste, ihr Inhalt nicht: Sie könnten im Kreis führen.
        std::error_code ignored;
        if (recursive && file.directory && !entry.is_symlink(ignored)) {
            folders.push_back(entries.size());
        }
        entries.push_back(std::move(file));
        return {};
    };
    const auto list = [&](const fs::path& folder) {
        std::error_code ec;
        std::error_code failed;
        for (fs::directory_iterator it{folder, ec}; !ec && it != fs::directory_iterator{};
             it.increment(ec)) {
            if (recursive && hidden(it->path())) {
                continue;
            }
            if (const std::error_code entry_ec = add(*it)) {
                failed = entry_ec;
            }
        }
        return ec ? ec : failed;
    };

    if (const std::error_code ec = list(root)) {
        return std::unexpected(gone(ec) ? std::format("Folder '{}' does not exist", path)
                                        : error_text("Folder", path, ec));
    }
    std::vector<usize> vanished;
    while (!folders.empty()) {
        const usize index = folders.back();
        folders.pop_back();
        if (const std::error_code ec = list(root / to_path(entries[index].path)); gone(ec)) {
            vanished.push_back(index);
        } else if (ec) {
            entries[index].unreadable = true;
        }
    }
    std::ranges::sort(vanished, std::greater{});
    for (const usize index : vanished) {
        entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(index));
    }
    std::ranges::sort(entries, {}, &FileEntry::path);
    return entries;
}

std::optional<FileEntry> status(std::string_view path) {
    const fs::path native = to_path(path);
    std::error_code ec;
    const fs::file_status state = fs::status(native, ec);
    if (ec || !fs::exists(state)) {
        return std::nullopt;
    }
    FileEntry entry;
    entry.path = std::string{path};
    entry.directory = fs::is_directory(state);
    if (!entry.directory) {
        entry.size = static_cast<u64>(fs::file_size(native, ec));
    }
    entry.modified = ticks(fs::last_write_time(native, ec));
    if (ec) {
        return std::nullopt;
    }
    return entry;
}

Result<std::string> executable_dir() {
    auto path = platform_executable_path();
    if (!path) {
        return std::unexpected(std::move(path.error()));
    }
    return path_to_utf8(to_path(*path).parent_path());
}

Result<std::string> user_data_dir(std::string_view application) {
    auto base = platform_user_data_dir();
    if (!base) {
        return std::unexpected(std::move(base.error()));
    }
    const fs::path directory = to_path(*base) / to_path(application);
    std::error_code ec;
    fs::create_directories(directory, ec);
    if (ec) {
        return std::unexpected(error_text("User folder", path_to_utf8(directory), ec));
    }
    return path_to_utf8(directory);
}

} // namespace ngine::filesystem
