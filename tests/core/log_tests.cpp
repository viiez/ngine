#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

import ngine.core;

namespace {

struct CapturedRecord {
    ngine::log::Level level;
    std::string message;
};

class CaptureSink final : public ngine::log::Sink {
public:
    void write(const ngine::log::Record& record) override {
        records.push_back({record.level, std::string{record.message}});
    }

    std::vector<CapturedRecord> records;
};

// Ersetzt für die Dauer eines Tests alle Sinks durch einen CaptureSink.
struct CaptureScope {
    CaptureScope() {
        ngine::log::clear_sinks();
        ngine::log::add_sink(sink);
        ngine::log::set_level(ngine::log::Level::Trace);
    }

    ~CaptureScope() {
        ngine::log::clear_sinks();
        ngine::log::add_sink(std::make_shared<ngine::log::ConsoleSink>());
        ngine::log::set_level(ngine::log::Level::Info);
    }

    CaptureScope(const CaptureScope&) = delete;
    CaptureScope& operator=(const CaptureScope&) = delete;

    std::shared_ptr<CaptureSink> sink = std::make_shared<CaptureSink>();
};

} // namespace

TEST_CASE("Log formats messages and forwards them to sinks", "[core][log]") {
    const CaptureScope scope;

    ngine::log::info("Chunk {} loaded in {} ms", 42, 3);

    REQUIRE(scope.sink->records.size() == 1);
    CHECK(scope.sink->records[0].level == ngine::log::Level::Info);
    CHECK(scope.sink->records[0].message == "Chunk 42 loaded in 3 ms");
}

TEST_CASE("Log drops messages below the minimum level", "[core][log]") {
    const CaptureScope scope;
    ngine::log::set_level(ngine::log::Level::Warn);

    ngine::log::debug("invisible");
    ngine::log::info("invisible");
    ngine::log::warn("visible");
    ngine::log::error("also visible");

    REQUIRE(scope.sink->records.size() == 2);
    CHECK(scope.sink->records[0].level == ngine::log::Level::Warn);
    CHECK(scope.sink->records[1].level == ngine::log::Level::Error);
}

TEST_CASE("Level Off turns logging off", "[core][log]") {
    const CaptureScope scope;
    ngine::log::set_level(ngine::log::Level::Off);

    ngine::log::fatal("invisible");

    CHECK(scope.sink->records.empty());
    CHECK_FALSE(ngine::log::enabled(ngine::log::Level::Fatal));
}

TEST_CASE("Levels have readable names", "[core][log]") {
    CHECK(ngine::log::to_string(ngine::log::Level::Trace) == "trace");
    CHECK(ngine::log::to_string(ngine::log::Level::Warn) == "warn");
    CHECK(ngine::log::to_string(ngine::log::Level::Fatal) == "fatal");
}

namespace {

ngine::log::Record record(ngine::log::Level level, std::string_view message) {
    return {level, message, std::chrono::milliseconds{1500}};
}

} // namespace

TEST_CASE("Level names read back", "[core][log]") {
    using ngine::log::Level;
    for (const Level level : {Level::Trace, Level::Debug, Level::Info, Level::Warn, Level::Error,
                              Level::Fatal, Level::Off}) {
        CHECK(ngine::log::parse_level(ngine::log::to_string(level)) == level);
    }
    CHECK_FALSE(ngine::log::parse_level("verbose").has_value());
    CHECK_FALSE(ngine::log::parse_level("").has_value());
}

TEST_CASE("RingSink keeps the newest messages up to its capacity", "[core][log]") {
    ngine::log::RingSink ring{3};
    const auto start = ring.version();
    for (const char* message : {"one", "two", "three", "four"}) {
        ring.write(record(ngine::log::Level::Info, message));
    }

    const auto entries = ring.snapshot();
    REQUIRE(entries.size() == 3);
    CHECK(entries[0].message == "two");
    CHECK(entries[2].message == "four");
    CHECK(entries[2].uptime == std::chrono::milliseconds{1500});
    CHECK(ring.dropped() == 1);
    CHECK(ring.version() == start + 4);

    ring.clear();
    CHECK(ring.snapshot().empty());
    CHECK(ring.version() == start + 5);
}

TEST_CASE("RingSink receives messages through the log", "[core][log]") {
    const CaptureScope scope;
    const auto ring = std::make_shared<ngine::log::RingSink>();
    ngine::log::add_sink(ring);
    ngine::log::warn("Attention {}", 7);
    ngine::log::remove_sink(ring);
    ngine::log::warn("no longer");

    const auto entries = ring->snapshot();
    REQUIRE(entries.size() == 1);
    CHECK(entries[0].level == ngine::log::Level::Warn);
    CHECK(entries[0].message == "Attention 7");
    CHECK(scope.sink->records.size() == 2);
}

TEST_CASE("FileSink writes formatted lines into a file", "[core][log]") {
    const auto dir = std::filesystem::temp_directory_path() / "ngine-log-tests";
    std::filesystem::remove_all(dir);
    const auto path = dir / "below" / "test.log";
    const auto utf8 = path.u8string();
    {
        auto sink = ngine::log::FileSink::create(
            std::string_view{reinterpret_cast<const char*>(utf8.data()), utf8.size()});
        REQUIRE(sink);
        (*sink)->write(record(ngine::log::Level::Info, "Hello file"));
        (*sink)->write(record(ngine::log::Level::Error, "Error with ümlaut"));
    }

    std::ifstream file{path, std::ios::binary};
    REQUIRE(file);
    std::string first;
    std::string second;
    std::getline(file, first);
    std::getline(file, second);
    CHECK(first == "[     1.500] [info ] Hello file");
    CHECK(second == "[     1.500] [error] Error with ümlaut");
    file.close();
    std::filesystem::remove_all(dir);
}

TEST_CASE("FileSink has every line in the file before the program ends", "[core][log]") {
    const auto path = std::filesystem::temp_directory_path() / "ngine-log-crash.log";
    const auto utf8 = path.u8string();
    auto sink = ngine::log::FileSink::create(
        std::string_view{reinterpret_cast<const char*>(utf8.data()), utf8.size()});
    REQUIRE(sink);
    (*sink)->write(record(ngine::log::Level::Info, "Last words"));
    CHECK_FALSE((*sink)->failed());

    // Die Datei ist noch offen, wie nach einem Absturz ohne Destruktoren.
    std::ifstream file{path, std::ios::binary};
    std::string line;
    std::getline(file, line);
    CHECK(line == "[     1.500] [info ] Last words");
    file.close();
    sink->reset();
    std::filesystem::remove(path);
}

TEST_CASE("A second FileSink leaves the log of the first one alone", "[core][log]") {
    const auto path = std::filesystem::temp_directory_path() / "ngine-log-second.log";
    const auto utf8 = path.u8string();
    const std::string_view name{reinterpret_cast<const char*>(utf8.data()), utf8.size()};
    auto first = ngine::log::FileSink::create(name);
    REQUIRE(first);
    (*first)->write(record(ngine::log::Level::Info, "First"));

    const auto second = ngine::log::FileSink::create(name);
    REQUIRE_FALSE(second);
    CHECK(second.error().find("in use") != std::string::npos);
    CHECK(std::filesystem::file_size(path) > 0);

    // Nach dem Ende der ersten geht es wieder, mit leerer Datei.
    first->reset();
    CHECK(ngine::log::FileSink::create(name).has_value());
    CHECK(std::filesystem::file_size(path) == 0);
    std::filesystem::remove(path);
}

#ifdef __linux__
TEST_CASE("FileSink notices a full disk", "[core][log]") {
    auto sink = ngine::log::FileSink::create("/dev/full");
    REQUIRE(sink);
    (*sink)->write(record(ngine::log::Level::Info, "Nowhere to go"));
    CHECK((*sink)->failed());
}
#endif
