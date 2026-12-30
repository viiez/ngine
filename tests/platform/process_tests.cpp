#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <csignal>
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

TEST_CASE("Processes end without waiting for what they left running", "[platform]") {
    // Wie "dotnet build": Der Bau ist fertig, sein Dienst läuft weiter und hält die Ausgabe offen.
#ifdef _WIN32
    const std::string shell = "cmd";
    const std::vector<std::string> arguments{"/c", "start /b ping -n 20 127.0.0.1 & echo done"};
#else
    const std::string shell = "sh";
    const std::vector<std::string> arguments{"-c", "sleep 20 & echo done"};
#endif
    const auto start = std::chrono::steady_clock::now();
    const auto result = platform::run_process(shell, arguments);
    const std::chrono::duration<f64> elapsed = std::chrono::steady_clock::now() - start;
    REQUIRE(result);
    CHECK(result->exit_code == 0);
    CHECK(result->output.find("done") != std::string::npos);
    CHECK(elapsed.count() < 10.0);
}

TEST_CASE("Output larger than the pipe arrives completely", "[platform]") {
    const std::string line(1000, 'x');
    std::vector<std::string> arguments{"-E", "echo"};
    arguments.insert(arguments.end(), 25, line);
    for (i32 i = 0; i < 5; ++i) {
        const auto result = platform::run_process(NGINE_CMAKE_COMMAND, arguments);
        REQUIRE(result);
        CHECK(static_cast<usize>(std::ranges::count(result->output, 'x')) == 25 * line.size());
    }
}

#ifndef _WIN32
TEST_CASE("A process whose exit code is lost is not a success", "[platform]") {
    // Mit SIG_IGN räumt der Kernel Kindprozesse selbst weg; waitpid() findet keinen mehr.
    auto* const before = std::signal(SIGCHLD, SIG_IGN);
    const std::vector<std::string> arguments{"-c", "exit 3"};
    const auto result = platform::run_process("sh", arguments);
    std::signal(SIGCHLD, before);
    REQUIRE_FALSE(result);
    CHECK(result.error().find("exit code") != std::string::npos);
}
#endif
