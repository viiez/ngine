#include <catch2/catch_test_macros.hpp>

#include <ngine/profile.hpp>

#include <string>
#include <thread>
#include <vector>

import ngine.core;
import ngine.profile;

using ngine::u32;
namespace profile = ngine::profile;

namespace {

std::vector<profile::SectionTime> take_all() {
    std::vector<profile::SectionTime> times(profile::max_sections);
    times.resize(profile::take_section_times(times));
    return times;
}

void measured_step() {
    NGINE_PROFILE_SECTION("Test: gemessener Schritt");
}

void measured_system() {
    NGINE_PROFILE_SYSTEM("Test: System");
}

} // namespace

TEST_CASE("Profiling sections are registered once per name", "[profile]") {
    const auto a = profile::register_section("Test: Abschnitt A");
    const auto b = profile::register_section("Test: Abschnitt B");
    CHECK(a != b);
    CHECK(profile::register_section("Test: Abschnitt A") == a);
    CHECK(profile::section_name(a) == "Test: Abschnitt A");
    CHECK(profile::section_count() > b);
    CHECK(
        profile::section_name(static_cast<profile::SectionId>(profile::max_sections - 1)).empty());
}

TEST_CASE("Profiling sections sum per frame and reset when taken", "[profile]") {
    const auto id = profile::register_section("Test: Summe");
    static_cast<void>(take_all());
    profile::add_section_time(id, 100);
    profile::add_section_time(id, 50);
    auto times = take_all();
    REQUIRE(times.size() > id);
    CHECK(times[id].ns == 150);
    CHECK(times[id].calls == 2);
    times = take_all();
    CHECK(times[id].ns == 0);
    CHECK(times[id].calls == 0);
}

TEST_CASE("Profiling section scopes measure only while enabled", "[profile]") {
    profile::set_sections_enabled(false);
    measured_step();
    measured_system();
    const auto step = profile::register_section("Test: gemessener Schritt");
    const auto system = profile::register_section("Test: System");
    auto times = take_all();
    CHECK(times[step].calls == 0);
    CHECK(times[system].calls == 0);

    profile::set_sections_enabled(true);
    CHECK(profile::sections_enabled());
    measured_step();
    measured_step();
    measured_system();
    times = take_all();
    CHECK(times[step].calls == 2);
    CHECK(times[system].calls == 1);
    profile::set_sections_enabled(false);
}

TEST_CASE("Profiling sections add up across threads", "[profile]") {
    const auto id = profile::register_section("Test: Threads");
    static_cast<void>(take_all());
    std::vector<std::thread> threads;
    for (u32 t = 0; t < 4; ++t) {
        threads.emplace_back([id] {
            for (u32 i = 0; i < 1000; ++i) {
                profile::add_section_time(id, 1);
            }
        });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    const auto times = take_all();
    CHECK(times[id].ns == 4000);
    CHECK(times[id].calls == 4000);
}

// Füllt die Plätze des ganzen Prozesses; deshalb als letzter Testfall der Datei (ctest startet
// jeden Testfall ohnehin in einem eigenen Prozess).
TEST_CASE("Profiling sections beyond the limit share the overflow slot", "[profile]") {
    for (u32 i = profile::section_count(); i < profile::overflow_section; ++i) {
        CHECK(profile::register_section("Test: Platz " + std::to_string(i)) == i);
    }
    CHECK(profile::register_section("Test: einer zu viel") == profile::overflow_section);
    CHECK(profile::register_section("Test: noch einer") == profile::overflow_section);
    CHECK(profile::section_name(profile::overflow_section) == "(weitere)");
    CHECK(profile::section_count() == profile::max_sections);
}
