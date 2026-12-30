#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <random>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

import ngine.core;
import ngine.filesystem;

using namespace ngine;

namespace {

// Eigener Ordner pro Test unter dem temporären Verzeichnis; wird am Ende gelöscht.
class TempDir {
public:
    TempDir() {
        std::random_device random;
        const auto name = "ngine_tests_" + std::to_string(random());
        const auto base = std::filesystem::temp_directory_path() / name;
        const std::u8string text = base.u8string();
        path_.assign(text.begin(), text.end());
    }
    ~TempDir() {
        static_cast<void>(filesystem::remove(path_));
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    [[nodiscard]] std::string file(std::string_view name) const {
        return filesystem::join(path_, name);
    }
    [[nodiscard]] const std::string& path() const noexcept {
        return path_;
    }

private:
    std::string path_;
};

} // namespace

TEST_CASE("Text files round trip and create missing directories", "[filesystem]") {
    const TempDir dir;
    const auto path = dir.file("sub/folder/scene.json");
    REQUIRE(filesystem::write_text(path, "{\"hello\": \"world\"}"));
    CHECK(filesystem::exists(path));

    const auto text = filesystem::read_text(path);
    REQUIRE(text);
    CHECK(*text == "{\"hello\": \"world\"}");
}

TEST_CASE("Binary files keep every byte", "[filesystem]") {
    const TempDir dir;
    const auto path = dir.file("data.bin");
    std::vector<std::byte> data;
    for (int i = 0; i < 512; ++i) {
        data.push_back(static_cast<std::byte>(i % 256));
    }
    REQUIRE(filesystem::write_file(path, data));

    const auto read = filesystem::read_file(path);
    REQUIRE(read);
    CHECK(*read == data);
}

TEST_CASE("Writing replaces an existing file and leaves no temporary file", "[filesystem]") {
    const TempDir dir;
    const auto path = dir.file("file.txt");
    REQUIRE(filesystem::write_text(path, "old and long"));
    REQUIRE(filesystem::write_text(path, "new"));
    CHECK(filesystem::read_text(path).value_or("") == "new");
    const auto files = filesystem::list_directory(dir.path());
    REQUIRE(files);
    CHECK(files->size() == 1);
}

TEST_CASE("Writers of the same file do not share a temporary file", "[filesystem]") {
    const TempDir dir;
    const auto path = dir.file("file.txt");
    REQUIRE(filesystem::write_text(path, "start"));
    // Jeder schreibt seine eigene Fassung; am Ende steht eine davon ganz da.
    constexpr u32 writers = 4;
    constexpr u32 rounds = 50;
    std::atomic<u32> failed{0};
    {
        std::vector<std::jthread> threads;
        for (u32 writer = 0; writer < writers; ++writer) {
            threads.emplace_back([&, writer] {
                const std::string text(4096 + writer, static_cast<char>('a' + writer));
                for (u32 i = 0; i < rounds; ++i) {
                    if (!filesystem::write_text(path, text)) {
                        ++failed;
                    }
                }
            });
        }
    }
#ifndef _WIN32
    // Windows lehnt das Ersetzen ab, solange ein anderer dieselbe Datei gerade ersetzt.
    CHECK(failed == 0);
#endif
    const auto text = filesystem::read_text(path);
    REQUIRE(text);
    REQUIRE(text->size() >= 4096);
    CHECK(text->size() == 4096 + static_cast<usize>(text->front() - 'a'));
    CHECK(text->find_first_not_of(text->front()) == std::string::npos);
    const auto files = filesystem::list_directory(dir.path());
    REQUIRE(files);
    CHECK(files->size() == 1);
}

TEST_CASE("Empty files can be written and read", "[filesystem]") {
    const TempDir dir;
    const auto path = dir.file("empty");
    REQUIRE(filesystem::write_text(path, ""));
    const auto text = filesystem::read_text(path);
    REQUIRE(text);
    CHECK(text->empty());
}

TEST_CASE("Reading a missing file reports an error", "[filesystem]") {
    const TempDir dir;
    const auto result = filesystem::read_text(dir.file("does-not-exist.txt"));
    REQUIRE_FALSE(result);
    CHECK(result.error().find("does-not-exist.txt") != std::string::npos);
}

TEST_CASE("Reading a directory reports an error instead of throwing", "[filesystem]") {
    const TempDir dir;
    REQUIRE(filesystem::create_directories(dir.file("folder")));
    const auto bytes = filesystem::read_file(dir.file("folder"));
    REQUIRE_FALSE(bytes);
    CHECK(bytes.error().find("is a folder") != std::string::npos);
    CHECK_FALSE(filesystem::read_text(dir.file("folder")));
}

TEST_CASE("Paths with non-ASCII characters work", "[filesystem]") {
    const TempDir dir;
    // UTF-8 für "Größe/Übung.txt"; unter Windows darf daraus kein Codepage-Salat werden.
    const auto path = dir.file("Gr\xC3\xB6\xC3\x9F"
                               "e/\xC3\x9C"
                               "bung.txt");
    REQUIRE(filesystem::write_text(path, "ok"));
    CHECK(filesystem::read_text(path).value_or("") == "ok");
}

TEST_CASE("Removing deletes directories with content", "[filesystem]") {
    const TempDir dir;
    const auto folder = dir.file("gone");
    REQUIRE(filesystem::write_text(filesystem::join(folder, "a.txt"), "a"));
    REQUIRE(filesystem::remove(folder));
    CHECK_FALSE(filesystem::exists(folder));
}

TEST_CASE("User data directory exists and contains the application", "[filesystem]") {
    const auto dir = filesystem::user_data_dir("NGineTests");
    REQUIRE(dir);
    CHECK(filesystem::exists(*dir));
    CHECK(dir->find("NGineTests") != std::string::npos);
    static_cast<void>(filesystem::remove(*dir));
}

TEST_CASE("Paths normalize to absolute forward-slash form", "[filesystem]") {
    const TempDir dir;
    const auto base = filesystem::normalize(dir.path());
    CHECK(base.find('\\') == std::string::npos);
    CHECK(filesystem::normalize(dir.path() + "/a/../b/") == base + "/b");
    CHECK(filesystem::relative(base + "/b/c.txt", base) == "b/c.txt");
    CHECK(filesystem::file_name(base + "/b/c.TXT") == "c.TXT");
    CHECK(filesystem::extension(base + "/b/c.TXT") == ".txt");
    CHECK(filesystem::parent_path(base + "/b/c.txt") == base + "/b");
    // Zwei Punkte am Anfang eines Namens führen nicht nach oben.
    CHECK(filesystem::relative(base + "/..b/c.txt", base) == "..b/c.txt");
    CHECK(filesystem::relative(base, base + "/b").empty());
    CHECK(filesystem::relative(base + "/c", base + "/b").empty());
}

TEST_CASE("Directories list recursively, sorted and without hidden entries", "[filesystem]") {
    const TempDir dir;
    REQUIRE(filesystem::write_text(dir.file("b.txt"), "bb"));
    REQUIRE(filesystem::write_text(dir.file("a/c.txt"), "c"));
    REQUIRE(filesystem::write_text(dir.file(".git/config"), "x"));
    REQUIRE(filesystem::write_text(dir.file(".hidden"), "x"));

    const auto entries = filesystem::list_directory(dir.path(), true);
    REQUIRE(entries);
    REQUIRE(entries->size() == 3);
    CHECK((*entries)[0].path == "a");
    CHECK((*entries)[0].directory);
    CHECK((*entries)[1].path == "a/c.txt");
    CHECK((*entries)[2].path == "b.txt");
    CHECK((*entries)[2].size == 2);
    CHECK_FALSE(filesystem::list_directory(dir.file("missing"), true));
}

#ifndef _WIN32
// Unter Windows brauchen symbolische Links besondere Rechte.
TEST_CASE("Listing survives links that point to themselves", "[filesystem]") {
    const TempDir dir;
    REQUIRE(filesystem::write_text(dir.file("a.txt"), "a"));
    std::filesystem::create_symlink("loop", dir.file("loop"));
    std::filesystem::create_symlink(".loop", dir.file(".loop"));
    const auto entries = filesystem::list_directory(dir.path(), true);
    REQUIRE(entries);
    REQUIRE(entries->size() == 1);
    CHECK((*entries)[0].path == "a.txt");
}
#endif

TEST_CASE("Unreadable folders are listed as unreadable", "[filesystem]") {
    const TempDir dir;
    REQUIRE(filesystem::write_text(dir.file("a.txt"), "a"));
    REQUIRE(filesystem::write_text(dir.file("locked/b.txt"), "b"));
    filesystem::FileWatcher watcher{dir.path()};
    CHECK(watcher.scan().empty());

    namespace fs = std::filesystem;
    fs::permissions(dir.file("locked"), fs::perms::none);
    std::error_code ec;
    const fs::directory_iterator probe{dir.file("locked"), ec};
    if (!ec) {
        fs::permissions(dir.file("locked"), fs::perms::owner_all);
        SKIP("This user may read every folder (root) or the system ignores the permission");
    }
    const auto entries = filesystem::list_directory(dir.path(), true);
    const auto events = watcher.scan();
    const auto text = filesystem::read_text(dir.file("locked/b.txt"));
    fs::permissions(dir.file("locked"), fs::perms::owner_all);

    REQUIRE(entries);
    REQUIRE(entries->size() == 2);
    CHECK((*entries)[1].path == "locked");
    CHECK((*entries)[1].unreadable);
    // Was darin liegt, ist nicht weg.
    CHECK(events.empty());
    REQUIRE_FALSE(text);
    CHECK(text.error().find("does not exist") == std::string::npos);
}

TEST_CASE("Executable directory exists", "[filesystem]") {
    const auto dir = filesystem::executable_dir();
    REQUIRE(dir);
    CHECK(filesystem::is_directory(*dir));
}

TEST_CASE("WatchedFile reports only its own file", "[filesystem]") {
    const TempDir dir;
    REQUIRE(filesystem::write_text(dir.file("table.txt"), "1"));
    REQUIRE(filesystem::write_text(dir.file("other.txt"), "1"));
    filesystem::WatchedFile file{dir.file("table.txt"), 0.0};
    CHECK(file.path() == filesystem::normalize(dir.file("table.txt")));
    // Eine Änderung zählt erst, wenn sie einen Durchlauf lang gleich geblieben ist.
    const auto changed = [&] {
        const bool first = file.poll();
        return file.poll() || first;
    };
    CHECK_FALSE(changed());

    REQUIRE(filesystem::write_text(dir.file("other.txt"), "22"));
    CHECK_FALSE(changed());
    REQUIRE(filesystem::write_text(dir.file("table.txt"), "22"));
    CHECK(changed());
    CHECK_FALSE(changed());

    // Fehlt sie am Anfang, meldet er sie, sobald es sie gibt.
    filesystem::WatchedFile late{dir.file("late.txt"), 0.0};
    CHECK_FALSE(late.poll());
    REQUIRE(filesystem::write_text(dir.file("late.txt"), "1"));
    CHECK_FALSE(late.poll());
    CHECK(late.poll());
}

TEST_CASE("File watcher reports settled changes once", "[filesystem]") {
    using filesystem::FileChange;
    const TempDir dir;
    REQUIRE(filesystem::write_text(dir.file("a.txt"), "a"));
    filesystem::FileWatcher watcher{dir.path()};
    CHECK(watcher.scan().empty()); // erster Durchlauf merkt sich nur den Stand

    REQUIRE(filesystem::write_text(dir.file("sub/b.txt"), "b"));
    REQUIRE(filesystem::write_text(dir.file("c.tmp"), "c"));
    REQUIRE(filesystem::write_text(dir.file(".d"), "d"));
    CHECK(watcher.scan().empty()); // noch nicht ruhig
    auto events = watcher.scan();
    REQUIRE(events.size() == 1);
    CHECK(events[0].path == filesystem::normalize(dir.file("sub/b.txt")));
    CHECK(events[0].change == FileChange::Added);
    CHECK(watcher.scan().empty());

    REQUIRE(filesystem::write_text(dir.file("a.txt"), "aaaa"));
    CHECK(watcher.scan().empty());
    events = watcher.scan();
    REQUIRE(events.size() == 1);
    CHECK(events[0].path == filesystem::normalize(dir.file("a.txt")));
    CHECK(events[0].change == FileChange::Modified);

    REQUIRE(filesystem::remove(dir.file("sub/b.txt")));
    events = watcher.scan();
    REQUIRE(events.size() == 1);
    CHECK(events[0].change == FileChange::Removed);
}

TEST_CASE("File watcher on a missing directory stays quiet", "[filesystem]") {
    const TempDir dir;
    filesystem::FileWatcher watcher{dir.file("missing")};
    CHECK(watcher.scan().empty());
    CHECK(watcher.scan().empty());
}

TEST_CASE("File watcher keeps its state while the directory is gone", "[filesystem]") {
    using filesystem::FileChange;
    const TempDir dir;
    REQUIRE(filesystem::write_text(dir.file("assets/a.txt"), "a"));
    REQUIRE(filesystem::write_text(dir.file("assets/b.txt"), "b"));
    filesystem::FileWatcher watcher{dir.file("assets")};
    CHECK(watcher.scan().empty());

    REQUIRE(filesystem::rename(dir.file("assets"), dir.file("moved")));
    CHECK(watcher.scan().empty());
    REQUIRE(filesystem::remove(dir.file("moved/b.txt")));
    REQUIRE(filesystem::rename(dir.file("moved"), dir.file("assets")));
    const auto events = watcher.scan();
    REQUIRE(events.size() == 1);
    CHECK(events[0].path == filesystem::normalize(dir.file("assets/b.txt")));
    CHECK(events[0].change == FileChange::Removed);
}

TEST_CASE("File watcher ignores folders that vanish while it lists", "[filesystem]") {
    const TempDir dir;
    constexpr u32 files = 50;
    for (u32 i = 0; i < files; ++i) {
        REQUIRE(filesystem::write_text(dir.file("keep/" + std::to_string(i) + ".txt"), "x"));
    }
    filesystem::FileWatcher watcher{dir.path()};
    CHECK(watcher.scan().empty());

    std::atomic<bool> stop{false};
    std::jthread churn{[&] {
        while (!stop) {
            for (u32 i = 0; i < 20; ++i) {
                static_cast<void>(
                    filesystem::create_directories(dir.file("churn" + std::to_string(i))));
            }
            for (u32 i = 0; i < 20; ++i) {
                static_cast<void>(filesystem::remove(dir.file("churn" + std::to_string(i))));
            }
        }
    }};
    usize events = 0;
    usize failed = 0;
    for (u32 round = 0; round < 1000; ++round) {
        events += watcher.scan().size();
        failed += filesystem::list_directory(dir.path(), true).has_value() ? 0 : 1;
    }
    stop = true;
    CHECK(events == 0);
    CHECK(failed == 0);
}
