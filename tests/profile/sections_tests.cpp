#include <catch2/catch_test_macros.hpp>

#include <ngine/profile.hpp>

#include <string>
#include <thread>
#include <vector>

import ngine.core;
import ngine.profile;

using ngine::u32;
using ngine::u64;
namespace profile = ngine::profile;

namespace {

std::vector<profile::SectionTime> take_all() {
    std::vector<profile::SectionTime> times(profile::max_sections);
    times.resize(profile::take_section_times(times));
    return times;
}

// Der letzte Testfall füllt alle Plätze des Prozesses. Diese Namen sind deshalb vor main()
// angemeldet: Mit ThreadSanitizer laufen alle Fälle in einem Prozess und in zufälliger Reihenfolge.
const profile::SectionId id_a = profile::register_section("Test: section A");
const profile::SectionId id_b = profile::register_section("Test: section B");
const profile::SectionId id_sum = profile::register_section("Test: sum");
const profile::SectionId id_step = profile::register_section("Test: measured step");
const profile::SectionId id_system = profile::register_section("Test: System");
const profile::SectionId id_threads = profile::register_section("Test: Threads");
const profile::SectionId id_allocations = profile::register_section("Test: allocations");

// Zähler wie im Benchmark, nur von Hand gestellt.
thread_local u64 counted = 0;

void measured_allocations(u64 count) {
    NGINE_PROFILE_SECTION("Test: allocations");
    counted += count;
}

void measured_step() {
    NGINE_PROFILE_SECTION("Test: measured step");
}

void measured_system() {
    NGINE_PROFILE_SYSTEM("Test: System");
}

} // namespace

TEST_CASE("Profiling sections are registered once per name", "[profile]") {
    CHECK(id_a != id_b);
    CHECK(profile::register_section("Test: section A") == id_a);
    CHECK(profile::section_name(id_a) == "Test: section A");
    CHECK(profile::section_count() > id_b);
}

TEST_CASE("Profiling sections sum per frame and reset when taken", "[profile]") {
    static_cast<void>(take_all());
    profile::add_section_time(id_sum, 100);
    profile::add_section_time(id_sum, 50);
    auto times = take_all();
    REQUIRE(times.size() > id_sum);
    CHECK(times[id_sum].ns == 150);
    CHECK(times[id_sum].calls == 2);
    times = take_all();
    CHECK(times[id_sum].ns == 0);
    CHECK(times[id_sum].calls == 0);
}

TEST_CASE("Profiling section scopes measure only while enabled", "[profile]") {
    profile::set_sections_enabled(false);
    measured_step();
    measured_system();
    auto times = take_all();
    CHECK(times[id_step].calls == 0);
    CHECK(times[id_system].calls == 0);

    profile::set_sections_enabled(true);
    CHECK(profile::sections_enabled());
    measured_step();
    measured_step();
    measured_system();
    times = take_all();
    CHECK(times[id_step].calls == 2);
    CHECK(times[id_system].calls == 1);
    profile::set_sections_enabled(false);
}

TEST_CASE("Profiling sections add up across threads", "[profile]") {
    static_cast<void>(take_all());
    std::vector<std::thread> threads;
    for (u32 t = 0; t < 4; ++t) {
        threads.emplace_back([] {
            for (u32 i = 0; i < 1000; ++i) {
                profile::add_section_time(id_threads, 1);
            }
        });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    const auto times = take_all();
    CHECK(times[id_threads].ns == 4000);
    CHECK(times[id_threads].calls == 4000);
}

TEST_CASE("Profiling sections count the heap requests of their thread", "[profile]") {
    static_cast<void>(take_all());
    profile::set_sections_enabled(true);
    // Ohne Zähler bleibt es bei der Zeit.
    measured_allocations(5);
    CHECK(profile::thread_allocations() == 0);
    CHECK(take_all()[id_allocations].allocations == 0);

    profile::set_allocation_counter([]() noexcept { return counted; });
    measured_allocations(5);
    // Außerhalb des Abschnitts zählt nichts dazu.
    counted += 100;
    std::thread{[] { measured_allocations(2); }}.join();
    profile::set_allocation_counter(nullptr);
    profile::set_sections_enabled(false);
    const auto times = take_all();
    CHECK(times[id_allocations].allocations == 7);
    CHECK(times[id_allocations].calls == 2);
    CHECK(take_all()[id_allocations].allocations == 0);
}

// Füllt die Plätze des ganzen Prozesses.
TEST_CASE("Profiling sections beyond the limit share the overflow slot", "[profile]") {
    CHECK(profile::section_name(profile::overflow_section).empty());
    for (u32 i = profile::section_count(); i < profile::overflow_section; ++i) {
        CHECK(profile::register_section("Test: slot " + std::to_string(i)) == i);
    }
    CHECK(profile::register_section("Test: one too many") == profile::overflow_section);
    CHECK(profile::register_section("Test: another one") == profile::overflow_section);
    CHECK(profile::section_name(profile::overflow_section) == "(others)");
    CHECK(profile::section_count() == profile::max_sections);
}
