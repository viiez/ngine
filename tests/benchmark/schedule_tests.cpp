#include <catch2/catch_test_macros.hpp>

#include <vector>

import ngine.core;
import benchmark.schedule;

using ngine::f64;
using ngine::u32;

namespace {

struct Visit {
    benchmark::Phase phase;
    u32 run;
    u32 frame;
    f64 time;
};

// Alle Frames eines Ablaufs, jeder dauert frame_seconds.
std::vector<Visit> walk(const benchmark::TimeBase& time_base, const benchmark::ScheduleDesc& desc,
                        f64 frame_seconds) {
    std::vector<Visit> visits;
    for (benchmark::RunSchedule schedule{time_base, desc}; !schedule.done();
         schedule.advance(frame_seconds)) {
        const benchmark::FrameTicket& ticket = schedule.current();
        visits.push_back({ticket.phase, ticket.run, ticket.frame, ticket.time});
    }
    return visits;
}

u32 count(const std::vector<Visit>& visits, benchmark::Phase phase, u32 run) {
    u32 frames = 0;
    for (const Visit& visit : visits) {
        frames += visit.phase == phase && visit.run == run ? 1u : 0u;
    }
    return frames;
}

} // namespace

TEST_CASE("Fixed time base draws the same frames in every run", "[benchmark]") {
    const benchmark::FixedStep fixed;
    CHECK(fixed.reproducible());
    const benchmark::ScheduleDesc desc{.duration = 2.0, .warmup_seconds = 1.0, .runs = 3};
    // Schnelle Frames (1/128 s, im Binärsystem exakt): Aufwärmen zählt Sekunden der Uhr, also 128
    // Frames.
    const std::vector<Visit> visits = walk(fixed, desc, 1.0 / 128.0);
    CHECK(count(visits, benchmark::Phase::Warmup, 0) == 128);
    const u32 frames = benchmark::fixed_frame_count(2.0);
    CHECK(frames == 121);
    for (u32 run = 0; run < 3; ++run) {
        CHECK(count(visits, benchmark::Phase::Measure, run) == frames);
    }
    // Läufe beginnen bei 0 und enden auf der Dauer; dieselbe Zeit je Frame in jedem Lauf.
    std::vector<f64> first;
    std::vector<f64> third;
    for (const Visit& visit : visits) {
        if (visit.phase == benchmark::Phase::Measure && visit.run == 0) {
            first.push_back(visit.time);
        }
        if (visit.phase == benchmark::Phase::Measure && visit.run == 2) {
            third.push_back(visit.time);
        }
    }
    CHECK(first == third);
    CHECK(first.front() == 0.0);
    CHECK(first.back() > 2.0 - 1e-6);
    CHECK(first.back() < 2.0 + 1e-6);
    // Langsamere Frames ändern nichts an der Zahl der gemessenen Frames.
    const std::vector<Visit> slow = walk(fixed, desc, 1.0 / 16.0);
    CHECK(count(slow, benchmark::Phase::Warmup, 0) == 16);
    CHECK(count(slow, benchmark::Phase::Measure, 1) == frames);
}

TEST_CASE("Every run settles at the start of the flight before it counts", "[benchmark]") {
    const benchmark::FixedStep fixed{0.5};
    const std::vector<Visit> visits =
        walk(fixed, {.duration = 1.0, .warmup_seconds = 1.0, .runs = 2, .settle_frames = 4}, 0.25);
    // 4 Frames Aufwärmen, dann je Lauf 4 Frames Einschwingen und 3 gemessene.
    REQUIRE(visits.size() == 4 + 2 * (4 + 3));
    for (u32 run = 0; run < 2; ++run) {
        const ngine::usize begin = 4 + run * ngine::usize{7};
        for (u32 frame = 0; frame < 4; ++frame) {
            CHECK(visits[begin + frame].phase == benchmark::Phase::Settle);
            CHECK(visits[begin + frame].run == run);
            CHECK(visits[begin + frame].time == 0.0);
        }
        CHECK(visits[begin + 4].phase == benchmark::Phase::Measure);
        CHECK(visits[begin + 4].run == run);
        CHECK(visits[begin + 4].frame == 0);
        CHECK(visits[begin + 4].time == 0.0);
        CHECK(visits[begin + 6].time == 1.0);
    }
}

TEST_CASE("Settling waits for uploads but not forever", "[benchmark]") {
    const benchmark::FixedStep fixed{0.5};
    const auto settle_frames = [&](u32 busy_frames) {
        benchmark::RunSchedule schedule{
            fixed, {.duration = 1.0, .warmup_seconds = 0.0, .runs = 1, .settle_frames = 4}};
        u32 frames = 0;
        while (schedule.current().phase == benchmark::Phase::Settle) {
            ++frames;
            schedule.advance(0.01, frames > busy_frames);
        }
        return frames;
    };
    CHECK(settle_frames(0) == 4);
    CHECK(settle_frames(3) == 4);
    CHECK(settle_frames(9) == 10);
    CHECK(settle_frames(1000) == 4 * benchmark::settle_limit);
}

TEST_CASE("Warmup loops the flight and can be switched off", "[benchmark]") {
    const benchmark::FixedStep fixed{0.5};
    const std::vector<Visit> visits =
        walk(fixed, {.duration = 1.0, .warmup_seconds = 2.0, .runs = 1}, 0.25);
    // 8 Frames Aufwärmen à 0,5 s Szene: 0, 0,5, 0 (im Kreis), …
    REQUIRE(count(visits, benchmark::Phase::Warmup, 0) == 8);
    CHECK(visits[1].time == 0.5);
    CHECK(visits[2].time == 0.0);
    const std::vector<Visit> none =
        walk(fixed, {.duration = 1.0, .warmup_seconds = 0.0, .runs = 1, .settle_frames = 0}, 0.25);
    CHECK(none.front().phase == benchmark::Phase::Measure);
    CHECK(none.size() == 3);
}

TEST_CASE("Realtime time base follows the clock", "[benchmark]") {
    const benchmark::Realtime realtime;
    CHECK_FALSE(realtime.reproducible());
    const benchmark::ScheduleDesc desc{.duration = 1.0, .warmup_seconds = 0.0, .runs = 2};
    // 100 ms je Frame: 0, 0,1, …, 1,0, also 11 Frames je Lauf; 50 ms: 21 Frames.
    CHECK(count(walk(realtime, desc, 0.1), benchmark::Phase::Measure, 1) == 11);
    CHECK(count(walk(realtime, desc, 0.05), benchmark::Phase::Measure, 0) == 21);
}
