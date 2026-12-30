#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

import ngine.core;
import ngine.filesystem;
import ngine.math;
import ngine.serialize;
import benchmark.compare;
import benchmark.path;
import benchmark.report;
import benchmark.rules;
import benchmark.scene;
import benchmark.stress;

using Catch::Approx;
using ngine::f64;
using ngine::u32;
using ngine::usize;
using ngine::math::DVec3;
namespace json = ngine::json;

namespace {

std::string error_of(std::string_view text) {
    const auto value = json::parse(text);
    REQUIRE(value);
    const auto desc = benchmark::parse_stress(*value);
    REQUIRE_FALSE(desc);
    return desc.error();
}

benchmark::StressDesc lights() {
    return {.kind = benchmark::StressKind::Lights, .stages = {0, 100, 200}, .goal = 1024};
}

// Lauf mit 10 Frames: Bildzeit ms, Hauptthread die Hälfte, zwei Pässe und ein Abschnitt.
benchmark::Run run_of(f64 ms, f64 reached) {
    benchmark::Run run;
    for (int i = 0; i < 10; ++i) {
        run.frame_ms.push_back(ms);
        run.main_thread_ms.push_back(ms / 2.0);
        run.gpu.values.insert(run.gpu.values.end(), {1.0, ms - 2.0});
        run.cpu.values.push_back(0.25);
    }
    run.gpu.names = {"Sky", "Forward"};
    run.cpu.names = {"Renderer"};
    run.reached = reached;
    run.terrain_lag_m = 1.5;
    return run;
}

benchmark::StressResult measured_lights() {
    benchmark::SceneResult measured{.scene = "lights", .runs = {}, .load_ms = 700.0};
    for (const auto& [ms, reached] :
         {std::pair{4.0, 0.0}, std::pair{4.0, 0.0}, std::pair{6.0, 100.0}, std::pair{6.0, 100.0},
          std::pair{10.0, 200.0}, std::pair{10.0, 200.0}}) {
        measured.runs.push_back(run_of(ms, reached));
    }
    return benchmark::split_stages(std::move(measured), "Lights", lights(), 2);
}

} // namespace

TEST_CASE("Benchmark stress test parses its load", "[benchmark]") {
    const auto value = json::parse(R"({"kind": "bodies", "stages": [500, 1000.5], "goal": 5000,
        "budget_ms": 16, "seconds": 2.5, "spacing": 1.6})");
    REQUIRE(value);
    const auto desc = benchmark::parse_stress(*value);
    REQUIRE(desc);
    CHECK(desc->kind == benchmark::StressKind::Bodies);
    CHECK(desc->stages == std::vector<f64>{500.0, 1000.5});
    CHECK(desc->goal == 5000.0);
    CHECK(desc->budget_ms == 16.0);
    CHECK(desc->seconds == 2.5);
    CHECK(desc->spacing == 1.6);
    // Was geschrieben wird, liest sich gleich wieder.
    const auto again = benchmark::parse_stress(benchmark::to_json(*desc));
    REQUIRE(again);
    CHECK(*again == *desc);

    CHECK(error_of(R"({"stages": [1]})").find("kind") != std::string::npos);
    CHECK(error_of(R"({"kind": "water", "stages": [1]})").find("lights") != std::string::npos);
    CHECK(error_of(R"({"kind": "lights", "stages": []})").find("stages") != std::string::npos);
    CHECK(error_of(R"({"kind": "lights", "stages": [2, 2]})").find("increase") !=
          std::string::npos);
    CHECK(error_of(R"({"kind": "lights", "stages": [-1]})").find("increase") != std::string::npos);
    CHECK(error_of(R"({"kind": "lights", "stages": [1], "secs": 3})").find("secs") !=
          std::string::npos);
    CHECK(error_of(R"({"kind": "lights", "stages": [1], "seconds": 0})").find("seconds") !=
          std::string::npos);
}

TEST_CASE("Benchmark stress loads stand on a square around the center", "[benchmark]") {
    DVec3 sum;
    std::set<std::pair<f64, f64>> places;
    for (u32 i = 0; i < 16; ++i) {
        const DVec3 offset = benchmark::grid_offset(i, 16, 2.0);
        CHECK(std::max(std::abs(offset.x), std::abs(offset.z)) <= 3.0);
        sum = sum + offset;
        places.emplace(offset.x, offset.z);
    }
    CHECK(places.size() == 16);
    CHECK(ngine::math::length(sum) == Approx(0.0).margin(1e-9));
    CHECK(benchmark::grid_offset(0, 1, 5.0) == DVec3{0.0, 0.0, 0.0});
}

TEST_CASE("Benchmark digging spreads over the circle and repeats", "[benchmark]") {
    std::set<std::pair<f64, f64>> places;
    for (u32 i = 0; i < 64; ++i) {
        const DVec3 offset = benchmark::dig_offset(i, 40.0, 64);
        CHECK(ngine::math::length(offset) <= 40.0);
        CHECK(benchmark::dig_offset(i + 64, 40.0, 64) == offset);
        places.emplace(offset.x, offset.z);
        // Der nächste Eingriff trifft eine andere Stelle.
        CHECK(ngine::math::length(benchmark::dig_offset(i + 1, 40.0, 64) - offset) > 3.0);
    }
    CHECK(places.size() == 64);
}

TEST_CASE("Benchmark budget crosses the curve between two stages", "[benchmark]") {
    const std::vector<f64> loads{0.0, 100.0, 200.0};
    const auto within = [&](const std::vector<f64>& cost) {
        return benchmark::load_within_budget(loads, cost, 8.0);
    };
    CHECK(within({4.0, 6.0, 10.0}).load == Approx(150.0));
    CHECK_FALSE(within({4.0, 6.0, 10.0}).held);
    // Der erste Übertritt zählt, auch wenn eine spätere Stufe wieder darunter liegt.
    CHECK(within({4.0, 12.0, 5.0}).load == Approx(50.0));
    CHECK(within({4.0, 5.0, 8.0}).held);
    CHECK(within({4.0, 5.0, 8.0}).load == 200.0);
    CHECK(within({9.0, 9.0, 9.0}).load == 0.0);
    CHECK_FALSE(within({9.0, 9.0, 9.0}).held);
}

TEST_CASE("Benchmark stress runs split into stages with their cost", "[benchmark]") {
    const benchmark::StressResult result = measured_lights();
    CHECK(result.name == "lights");
    CHECK(result.load_ms == 700.0);
    REQUIRE(result.stages.size() == 3);
    CHECK(result.stages[1].load == 100.0);
    CHECK(result.stages[1].result.scene == "lights/100");
    REQUIRE(result.stages[1].result.runs.size() == 2);

    const benchmark::StageCost cost = benchmark::stage_cost(result.stages[1], benchmark::Rules{});
    CHECK(cost.p50_ms == Approx(6.0));
    CHECK(cost.main_thread_ms == Approx(3.0));
    CHECK(cost.gpu_ms == Approx(5.0));
    CHECK(cost.top_pass == "Forward");
    CHECK(cost.top_pass_ms == Approx(4.0));
    CHECK(cost.top_section == "Renderer");
    CHECK(cost.reached == 100.0);
    CHECK(cost.max_ms == Approx(6.0));
    CHECK(cost.terrain_lag_m == Approx(1.5));
}

TEST_CASE("Benchmark report keeps stress tests and compares them by stage", "[benchmark]") {
    benchmark::Report report;
    report.preset = "1080p High";
    report.stress.push_back(measured_lights());
    for (const bool detail : {false, true}) {
        const auto text = json::write(benchmark::to_json(report, detail));
        const auto value = json::parse(text);
        REQUIRE(value);
        const auto loaded = benchmark::report_from_json(*value);
        REQUIRE(loaded);
        REQUIRE(loaded->stress.size() == 1);
        const benchmark::StressResult& stress = loaded->stress[0];
        CHECK(stress.title == "Lights");
        CHECK(stress.desc == lights());
        REQUIRE(stress.stages.size() == 3);
        CHECK(stress.stages[2].load == 200.0);
        CHECK(stress.stages[2].result.runs[1].frame_ms == std::vector<f64>(10, 10.0));
        CHECK(stress.stages[2].result.runs[1].main_thread_ms == std::vector<f64>(10, 5.0));
        CHECK(stress.stages[2].result.runs[1].reached == 200.0);
        CHECK(stress.stages[2].result.runs[1].terrain_lag_m == 1.5);
        // Die Mediane je Pass stehen auch ohne detail darin.
        const json::Value& run =
            (*(*(*value->find("stress")->array())[0].find("stages")->array())[2]
                  .find("runs")
                  ->array())[0];
        CHECK(run.find("gpu_median_ms")->find("Forward")->to_f64() == 8.0);
        CHECK((run.find("gpu") != nullptr) == detail);
    }

    const std::string text = benchmark::to_markdown(report);
    CHECK(text.find("## Stress test: Lights (lights)") != std::string::npos);
    CHECK(text.find("8 ms in the median is enough for about 150 lights. Target: 1024 lights.") !=
          std::string::npos);
    CHECK(text.find("| 200 | 200 | 10.00 | 10.00 | 10.00 | 5.00 | 9.00 | Forward 8.00 |") !=
          std::string::npos);
    // Ohne Szenen gibt es keine Punktzahl.
    CHECK(text.find("Score") == std::string::npos);

    benchmark::Report slower = report;
    for (benchmark::Run& run : slower.stress[0].stages[1].result.runs) {
        std::ranges::fill(run.frame_ms, 9.0);
    }
    slower.stress[0].stages.pop_back();
    const auto comparison = benchmark::compare(report, slower, benchmark::Rules{});
    for (const benchmark::MetricComparison& metric : comparison.metrics) {
        CHECK((metric.change == benchmark::Change::Worse) == (metric.scene == "lights/100"));
    }
    CHECK(comparison.unmatched_scenes == std::vector<std::string>{"lights/200"});
    CHECK(comparison.current_score == 0.0);
}

TEST_CASE("Benchmark tests that follow the clock are judged by their longest frame",
          "[benchmark]") {
    // Median immer 5 ms, der längste Frame wächst mit der Geschwindigkeit: 10, 30 und 50 ms.
    benchmark::SceneResult measured{.scene = "flight", .runs = {}};
    for (const f64 longest : {10.0, 30.0, 50.0}) {
        benchmark::Run run = run_of(5.0, 300.0);
        run.frame_ms.back() = longest;
        run.main_thread_ms = {2.0, 2.0, 7.0};
        measured.runs.push_back(std::move(run));
    }
    const benchmark::StressDesc desc{
        .kind = benchmark::StressKind::Flight, .stages = {25, 50, 100}, .budget_ms = 40.0};
    const std::string text = benchmark::to_markdown(
        benchmark::split_stages(std::move(measured), "Flight", desc, 1), benchmark::Rules{});
    CHECK(text.find("40 ms in the longest frame is enough for about 75 m/s.") != std::string::npos);
    CHECK(text.find("terrain lag (m)") != std::string::npos);
    // Median und 99. Perzentil des Hauptthreads (zwischen den Werten geradlinig).
    CHECK(text.find(" 2.00 | 6.90 |") != std::string::npos);
    CHECK(text.find(" 1.5 |") != std::string::npos);
}

TEST_CASE("Benchmark comes with a stress test for every kind of load", "[benchmark]") {
    const std::string folder = NGINE_BENCHMARK_ASSETS "/stress";
    const auto entries = ngine::filesystem::list_directory(folder);
    REQUIRE(entries);
    std::set<std::string> found;
    for (const ngine::filesystem::FileEntry& entry : *entries) {
        if (ngine::filesystem::extension(entry.path) != ".json") {
            continue;
        }
        CAPTURE(entry.path);
        const auto text = ngine::filesystem::read_text(ngine::filesystem::join(folder, entry.path));
        REQUIRE(text);
        const auto value = json::parse(*text);
        REQUIRE(value);
        const auto scene = benchmark::parse_scene(*value);
        REQUIRE(scene);
        REQUIRE(scene->stress);
        found.emplace(benchmark::to_string(scene->stress->kind));
        const auto path = benchmark::resolve_path(*scene, [](f64, f64) { return 0.0; });
        if (scene->stress->kind == benchmark::StressKind::Flight) {
            // Auch die schnellste Stufe kommt nicht vor dem Ende an.
            CHECK(benchmark::path_length(path) >=
                  scene->stress->stages.back() * scene->stress->seconds);
        } else {
            CHECK(path.duration() == scene->stress->seconds);
        }
    }
    CHECK(found == std::set<std::string>{"objects", "lights", "plants", "view", "bodies", "figures",
                                         "digging", "flight"});
}
