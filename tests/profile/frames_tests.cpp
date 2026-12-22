#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <vector>

import ngine.core;
import ngine.profile;

using Catch::Approx;
using ngine::f64;
using ngine::u32;
namespace profile = ngine::profile;

TEST_CASE("Frame time summary of an empty sequence is zero", "[profile]") {
    const auto summary = profile::summarize_frame_times({});
    CHECK(summary.frames == 0);
    CHECK(summary.average_fps == 0.0);
    CHECK(summary.low_1_fps == 0.0);
    CHECK(summary.max_ms == 0.0);
}

TEST_CASE("Frame time summary of constant frames", "[profile]") {
    const std::vector<f64> frames(40, 10.0);
    const auto summary = profile::summarize_frame_times(frames);
    CHECK(summary.frames == 40);
    CHECK(summary.total_ms == Approx(400.0));
    CHECK(summary.average_fps == Approx(100.0));
    CHECK(summary.low_1_fps == Approx(100.0));
    CHECK(summary.low_01_fps == Approx(100.0));
    CHECK(summary.p50_ms == Approx(10.0));
    CHECK(summary.p999_ms == Approx(10.0));
    CHECK(summary.max_ms == Approx(10.0));
}

TEST_CASE("Frame time percentiles interpolate between ranks", "[profile]") {
    // 1, 2, ..., 100 ms in umgekehrter Reihenfolge: Die Statistik sortiert selbst.
    std::vector<f64> frames;
    for (u32 i = 100; i >= 1; --i) {
        frames.push_back(static_cast<f64>(i));
    }
    const auto summary = profile::summarize_frame_times(frames);
    CHECK(summary.total_ms == Approx(5050.0));
    // Frames durch Zeit: 100 Frames in 5,05 s.
    CHECK(summary.average_fps == Approx(100.0 / 5.05));
    // Rang (n - 1) * p, linear zwischen den Nachbarn.
    CHECK(summary.p50_ms == Approx(50.5));
    CHECK(summary.p95_ms == Approx(95.05));
    CHECK(summary.p99_ms == Approx(99.01));
    CHECK(summary.p999_ms == Approx(99.901));
    CHECK(summary.max_ms == Approx(100.0));
    // 1 % von 100 Frames ist ein Frame: der langsamste mit 100 ms.
    CHECK(summary.low_1_fps == Approx(10.0));
    CHECK(summary.low_01_fps == Approx(10.0));
}

TEST_CASE("Frame time lows average the slowest frames", "[profile]") {
    // 990 Frames mit 10 ms und 10 Ausreißer mit 50 ms.
    std::vector<f64> frames(990, 10.0);
    frames.insert(frames.begin() + 500, 10, 50.0);
    const auto summary = profile::summarize_frame_times(frames);
    CHECK(summary.frames == 1000);
    CHECK(summary.average_fps == Approx(1000.0 / 10.4));
    // Die langsamsten 10 (1 %) sind alle Ausreißer, ebenso der langsamste (0,1 %).
    CHECK(summary.low_1_fps == Approx(20.0));
    CHECK(summary.low_01_fps == Approx(20.0));
    CHECK(summary.p50_ms == Approx(10.0));
    CHECK(summary.max_ms == Approx(50.0));

    const std::vector<f64> sorted{1.0, 2.0, 3.0, 4.0};
    CHECK(profile::slowest_mean_of_sorted(sorted, 0.5) == Approx(3.5));
    // Mindestens ein Wert, auch bei winzigem Anteil.
    CHECK(profile::slowest_mean_of_sorted(sorted, 0.0) == Approx(4.0));
    CHECK(profile::percentile_of_sorted(sorted, 0.0) == Approx(1.0));
    CHECK(profile::percentile_of_sorted(sorted, 1.0) == Approx(4.0));
    // Unsortierte Folge: sortiert eine Kopie.
    const std::vector<f64> unsorted{3.0, 1.0, 4.0, 2.0};
    CHECK(profile::percentile(unsorted, 0.5) == Approx(2.5));
    CHECK(unsorted.front() == 3.0);
}

TEST_CASE("Slowest frames come first, earlier frames win ties", "[profile]") {
    const std::vector<f64> frames{5.0, 9.0, 9.0, 1.0};
    CHECK(profile::slowest_frames(frames, 3) == std::vector<u32>{1, 2, 0});
    CHECK(profile::slowest_frames(frames, 10) == std::vector<u32>{1, 2, 0, 3});
    CHECK(profile::slowest_frames({}, 3).empty());
}
