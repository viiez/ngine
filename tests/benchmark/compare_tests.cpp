#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <vector>

import ngine.core;
import benchmark.compare;
import benchmark.report;
import benchmark.rules;

using Catch::Approx;
using ngine::f64;

namespace {

// Szene mit einem Lauf je Bildzeit in runs_ms, jeder Lauf 100 Frames gleicher Zeit.
benchmark::SceneResult scene(const char* name, const std::vector<f64>& runs_ms) {
    benchmark::SceneResult result{.scene = name, .runs = {}};
    for (const f64 ms : runs_ms) {
        result.runs.push_back({.frame_ms = std::vector<f64>(100, ms), .cpu = {}, .gpu = {}});
    }
    return result;
}

const benchmark::MetricComparison& find(const benchmark::Comparison& comparison,
                                        const std::string& scene_name, benchmark::Metric metric) {
    const auto entry = std::ranges::find_if(comparison.metrics, [&](const auto& m) {
        return m.scene == scene_name && m.metric == metric;
    });
    REQUIRE(entry != comparison.metrics.end());
    return *entry;
}

} // namespace

TEST_CASE("Benchmark changes count only above threshold and spread", "[benchmark]") {
    const benchmark::Rules rules; // 2 % und doppelte Streuung
    using benchmark::Change;
    using benchmark::Metric;
    // 100 → 110 Bilder pro Sekunde ohne Streuung: besser.
    CHECK(benchmark::classify(Metric::AverageFps, 100.0, 110.0, 0.0, rules) == Change::Better);
    // Kürzere Bildzeit ist besser, längere schlechter.
    CHECK(benchmark::classify(Metric::P99Ms, 10.0, 9.0, 0.0, rules) == Change::Better);
    CHECK(benchmark::classify(Metric::P99Ms, 10.0, 11.0, 0.0, rules) == Change::Worse);
    // Unter 2 %: keine Änderung.
    CHECK(benchmark::classify(Metric::AverageFps, 100.0, 101.5, 0.0, rules) == Change::None);
    // 10 % Änderung, aber die Läufe streuen um 6: 2 × 6 = 12 > 10.
    CHECK(benchmark::classify(Metric::AverageFps, 100.0, 110.0, 6.0, rules) == Change::None);
    CHECK(benchmark::classify(Metric::AverageFps, 100.0, 90.0, 4.0, rules) == Change::Worse);
}

TEST_CASE("Benchmark comparison of identical reports reports no change", "[benchmark]") {
    benchmark::Report report;
    report.scenes = {scene("valley", {10.0, 10.1, 9.9}), scene("night", {16.0, 16.2, 15.9})};
    const auto comparison = benchmark::compare(report, report, report.rules);
    CHECK(comparison.count(benchmark::Change::Better) == 0);
    CHECK(comparison.count(benchmark::Change::Worse) == 0);
    CHECK(comparison.metrics.size() == 2 * benchmark::all_metrics.size());
    CHECK(comparison.base_score == Approx(comparison.current_score));
    CHECK(comparison.unmatched_scenes.empty());
}

TEST_CASE("Benchmark comparison finds a known change", "[benchmark]") {
    benchmark::Report base;
    base.scenes = {scene("valley", {10.0, 10.1, 9.9}), scene("nur-vorher", {5.0})};
    benchmark::Report current;
    // Tal 25 % langsamer; die Streuung der Läufe ist klein dagegen.
    current.scenes = {scene("valley", {12.5, 12.6, 12.4}), scene("nur-nachher", {5.0})};
    const auto comparison = benchmark::compare(base, current, current.rules);

    const auto& fps = find(comparison, "valley", benchmark::Metric::AverageFps);
    CHECK(fps.base == Approx(100.0));
    CHECK(fps.current == Approx(80.0));
    CHECK(fps.relative == Approx(-0.2));
    CHECK(fps.change == benchmark::Change::Worse);
    CHECK(find(comparison, "valley", benchmark::Metric::P50Ms).change == benchmark::Change::Worse);
    // Punktzahl nur über gemeinsame Szenen.
    CHECK(comparison.base_score == Approx(1000.0));
    CHECK(comparison.current_score == Approx(800.0));
    CHECK(comparison.unmatched_scenes == std::vector<std::string>{"nur-nachher", "nur-vorher"});

    // Mit 30 % Schwelle zählt die Änderung nicht mehr.
    benchmark::Rules loose = current.rules;
    loose.threshold = 0.3;
    CHECK(benchmark::compare(base, current, loose).count(benchmark::Change::Worse) == 0);

    const std::string text = benchmark::to_markdown(comparison);
    CHECK(text.find("Punktzahl 1000 → 800") != std::string::npos);
    CHECK(text.find("| valley | fps | 100.00 | 80.00 | -20.0 % |") != std::string::npos);
    CHECK(text.find("**schlechter**") != std::string::npos);
    CHECK(text.find("Nur in einem der Berichte: nur-nachher nur-vorher") != std::string::npos);
}
