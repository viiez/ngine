#include <catch2/catch_test_macros.hpp>

#include <stdexcept>
#include <string>
#include <vector>

import ngine.core;
import ngine.filesystem;
import ngine.platform;

using namespace ngine;

#ifndef _WIN32
namespace {

[[noreturn]] void fail() {
    throw std::runtime_error{"nobody catches this"};
}

} // namespace

// Läuft nur als eigener Prozess aus dem Test darunter.
TEST_CASE("Child process that dies of an exception", "[.][platform-child]") {
    log_unhandled_exceptions();
    []() noexcept { fail(); }();
}

TEST_CASE("Unhandled exceptions end up in the log", "[platform]") {
    const auto dir = filesystem::executable_dir();
    REQUIRE(dir);
    const std::vector<std::string> arguments{"[platform-child]"};
    const auto died = platform::run_process(*dir + "/ngine_tests", arguments);
    REQUIRE(died);
    CHECK(died->exit_code != 0);
    CHECK(died->output.find("Unhandled exception: nobody catches this") != std::string::npos);
}
#endif

// CMake liegt auf jeder Plattform vor, auf der die Tests gebaut werden.
TEST_CASE("Processes run without a shell and report output and exit code", "[platform]") {
    const std::vector<std::string> echo{"-E", "echo", "Hello world", "with \"quotes\""};
    const auto result = platform::run_process(NGINE_CMAKE_COMMAND, echo);
    REQUIRE(result.has_value());
    CHECK(result->exit_code == 0);
    CHECK(result->output.find("Hello world with \"quotes\"") != std::string::npos);

    // Ein Exit-Code ungleich 0 ist ein Ergebnis, kein Fehler; stderr kommt mit.
    const std::vector<std::string> fail{"-E", "cat", "does-not-exist.txt"};
    const auto failed = platform::run_process(NGINE_CMAKE_COMMAND, fail);
    REQUIRE(failed.has_value());
    CHECK(failed->exit_code != 0);
    CHECK(failed->output.find("does-not-exist.txt") != std::string::npos);

    // Arbeitsordner.
    const std::vector<std::string> pwd{"-E", "echo_append", "x"};
    CHECK(platform::run_process(NGINE_CMAKE_COMMAND, pwd, NGINE_TEST_DIR).has_value());

    CHECK_FALSE(platform::run_process("ngine-does-not-exist", {}).has_value());
}
