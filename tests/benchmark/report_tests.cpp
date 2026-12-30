#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <string>
#include <utility>
#include <vector>

import ngine.core;
import ngine.serialize;
import benchmark.report;
import benchmark.rules;

using Catch::Approx;
using ngine::f64;
using ngine::u32;
using ngine::u64;
namespace json = ngine::json;

namespace {

// Ein Lauf mit frames Frames zu je ms Millisekunden.
benchmark::Run constant_run(u32 frames, f64 ms) {
    return {.frame_ms = std::vector<f64>(frames, ms), .cpu = {}, .gpu = {}};
}

benchmark::Report sample_report() {
    benchmark::Report report;
    report.engine_version = "0.1.0";
    report.preset = "1080p High";
    report.time_base = "fixed";
    report.width = 1920;
    report.height = 1080;
    report.quality = "high";
    report.scene_scale = 0.5;
    report.view_distance = 400.0;
    report.assets_from_source = 3;
    report.startup_ms = 812.0;
    report.hardware.system.cpu = {.model = "Test-CPU",
                                  .physical_cores = 8,
                                  .logical_cores = 16,
                                  .simd_features = {"sse4.2", "avx2"}};
    report.hardware.system.memory_bytes = u64{16} << 30;
    report.hardware.system.os = "Test system";
    report.hardware.gpu = {.name = "Test-GPU",
                           .vendor_id = 0x10DE,
                           .device_id = 0x2489,
                           .driver = "NVIDIA 566.36",
                           .api_version = "1.3.289",
                           .memory_bytes = u64{8} << 30};
    // Tal: drei Läufe mit 100, 125 und 80 Bildern pro Sekunde.
    benchmark::SceneResult valley{.scene = "valley", .runs = {}};
    valley.load_ms = 1500.0;
    for (const f64 ms : {10.0, 8.0, 12.5}) {
        benchmark::Run run = constant_run(60, ms);
        // Das oberste Bit gesetzt: Die Prüfsumme muss als ganze 64 Bit durch JSON kommen.
        run.camera_hash = 0xFEDC'BA98'7654'3210u;
        run.terrain_wait_ms = 42.5;
        run.terrain_wait_frames = 7;
        run.gpu_memory_bytes = u64{3} << 30;
        run.ram_bytes = u64{2} << 30;
        valley.runs.push_back(std::move(run));
    }
    // Höhle: ein Lauf mit 50 Bildern pro Sekunde und Aufschlüsselung je Frame.
    benchmark::Run cave = constant_run(4, 20.0);
    cave.frame_ms[2] = 35.0;
    cave.cpu = {.names = {"Physics", "Terrain"},
                .values = {1.0, 2.0, 1.0, 2.0, 9.0, 3.0, 1.0, 2.0}};
    cave.allocations = {500.0, 520.0, 900.0, 500.0};
    cave.section_allocations = {.names = {"Physics"}, .values = {10.0, 12.0, 300.0, 12.0}};
    report.scenes = {valley, {.scene = "cave", .runs = {cave}}};
    return report;
}

} // namespace

TEST_CASE("Benchmark scene metrics aggregate the runs", "[benchmark]") {
    const benchmark::Report report = sample_report();
    const auto fps =
        benchmark::scene_metric(report.scenes[0], benchmark::Metric::AverageFps, report.rules);
    // Median von 100, 125 und 80.
    CHECK(fps.value == Approx(100.0));
    CHECK(fps.spread > 0.0);
    const auto p99 =
        benchmark::scene_metric(report.scenes[0], benchmark::Metric::P99Ms, report.rules);
    CHECK(p99.value == Approx(10.0));
    CHECK(benchmark::higher_is_better(benchmark::Metric::Low1Fps));
    CHECK_FALSE(benchmark::higher_is_better(benchmark::Metric::MaxMs));
}

TEST_CASE("Benchmark score is ten times the geometric mean of the scene FPS", "[benchmark]") {
    benchmark::Report report = sample_report();
    // Höhle: 4 Frames in 95 ms.
    const f64 cave_fps = 4000.0 / 95.0;
    CHECK(benchmark::score(report.scenes, report.rules) ==
          Approx(10.0 * std::sqrt(100.0 * cave_fps)));
    // 100 Bilder pro Sekunde überall ergeben 1000 Punkte.
    report.scenes = {{.scene = "a", .runs = {constant_run(10, 10.0)}},
                     {.scene = "b", .runs = {constant_run(10, 10.0)}}};
    CHECK(benchmark::score(report.scenes, report.rules) == Approx(1000.0));
    report.scenes.push_back({.scene = "empty", .runs = {}});
    CHECK(benchmark::score(report.scenes, report.rules) == 0.0);
    CHECK(benchmark::score({}, report.rules) == 0.0);
}

TEST_CASE("Benchmark report round-trips through JSON", "[benchmark]") {
    const benchmark::Report report = sample_report();
    for (const bool detail : {false, true}) {
        const json::Value value = benchmark::to_json(report, detail);
        const auto text = json::write(value);
        const auto reparsed = json::parse(text);
        REQUIRE(reparsed.has_value());
        const auto loaded = benchmark::report_from_json(*reparsed);
        REQUIRE(loaded.has_value());
        CHECK(loaded->preset == "1080p High");
        CHECK(loaded->hardware.gpu.vendor_id == 0x10DE);
        CHECK(loaded->hardware.gpu.driver == "NVIDIA 566.36");
        CHECK(loaded->hardware.system.cpu.simd_features ==
              report.hardware.system.cpu.simd_features);
        REQUIRE(loaded->scenes.size() == 2);
        CHECK(loaded->scenes[0].runs.size() == 3);
        CHECK(loaded->scenes[1].runs[0].frame_ms == report.scenes[1].runs[0].frame_ms);
        CHECK(loaded->width == 1920);
        CHECK(loaded->height == 1080);
        CHECK(loaded->quality == "high");
        CHECK(loaded->scene_scale == 0.5);
        CHECK(loaded->view_distance == 400.0);
        CHECK(loaded->assets_from_source == 3);
        CHECK(loaded->startup_ms == 812.0);
        CHECK(loaded->scenes[0].load_ms == 1500.0);
        const benchmark::Run& valley_run = loaded->scenes[0].runs[2];
        CHECK(valley_run.camera_hash == 0xFEDC'BA98'7654'3210u);
        CHECK(valley_run.terrain_wait_ms == 42.5);
        CHECK(valley_run.terrain_wait_frames == 7);
        CHECK(valley_run.gpu_memory_bytes == u64{3} << 30);
        CHECK(valley_run.ram_bytes == u64{2} << 30);
        CHECK(valley_run.allocations.empty());
        CHECK(loaded->scenes[1].runs[0].allocations == report.scenes[1].runs[0].allocations);
        // Ohne Prüfsumme (Echtzeit) bleibt sie 0.
        CHECK(loaded->scenes[1].runs[0].camera_hash == 0);
        // Die Aufschlüsselung jedes Frames nur mit detail.
        CHECK(loaded->scenes[1].runs[0].cpu.empty() == !detail);
        CHECK(benchmark::score(loaded->scenes, loaded->rules) ==
              Approx(benchmark::score(report.scenes, report.rules)));
    }
}

TEST_CASE("Benchmark report names the slowest frames with their breakdown", "[benchmark]") {
    const json::Value value = benchmark::to_json(sample_report(), false);
    const json::Value* scenes = value.find("scenes");
    REQUIRE(scenes != nullptr);
    const json::Value& cave = (*scenes->array())[1];
    const json::Value& run = (*cave.find("runs")->array())[0];
    const json::Value& slowest = (*run.find("slowest_frames")->array())[0];
    CHECK(slowest.find("frame")->to_u64() == 2u);
    CHECK(slowest.find("ms")->to_f64() == 35.0);
    CHECK(slowest.find("cpu_ms")->find("Physics")->to_f64() == 9.0);
    CHECK(run.find("section_allocations_median")->find("Physics")->to_f64() == 12.0);
    // Ohne detail fehlt die Aufschlüsselung aller Frames.
    CHECK(run.find("cpu") == nullptr);
}

TEST_CASE("Benchmark report rejects unknown formats and broken data", "[benchmark]") {
    json::Value value = benchmark::to_json(sample_report(), true);
    value["format"] = 99;
    CHECK_FALSE(benchmark::report_from_json(value).has_value());

    value = benchmark::to_json(sample_report(), true);
    // Aufschlüsselung mit falscher Länge.
    json::Value& cave_run = (*(*value["scenes"].array())[1]["runs"].array())[0];
    cave_run["cpu"]["ms"].array()->pop_back();
    CHECK_FALSE(benchmark::report_from_json(value).has_value());

    CHECK_FALSE(benchmark::report_from_json(json::Value{json::Array{}}).has_value());
}

TEST_CASE("Benchmark report summary lists hardware and scenes as Markdown", "[benchmark]") {
    const std::string text = benchmark::to_markdown(sample_report());
    CHECK(text.find("# Benchmark: 1080p High") != std::string::npos);
    CHECK(text.find("Test-CPU (8 cores, 16 threads; sse4.2, avx2)") != std::string::npos);
    CHECK(text.find("Test-GPU (8.0 GiB, driver NVIDIA 566.36") != std::string::npos);
    CHECK(text.find("| Settings | 1920 × 1080, high, scene at 50 %, view 400 m, 3 assets from "
                    "their sources instead of cooked |") != std::string::npos);
    CHECK(text.find("| Start | 812 ms |") != std::string::npos);
    CHECK(text.find("| valley | 180 | 1500 | unchanged | 3.00 |") != std::string::npos);
    CHECK(text.find("| cave | 4 | 0 | – | 0.00 |") != std::string::npos);
}

TEST_CASE("Benchmark camera check compares the checksums of all runs", "[benchmark]") {
    benchmark::SceneResult scene = sample_report().scenes[0];
    CHECK(benchmark::camera_check(scene) == "unchanged");
    scene.runs[1].camera_hash ^= 1u;
    CHECK(benchmark::camera_check(scene) == "different");
    // Ohne Prüfsumme oder ohne Läufe gibt es nichts zu vergleichen.
    for (benchmark::Run& run : scene.runs) {
        run.camera_hash = 0;
    }
    CHECK(benchmark::camera_check(scene) == "–");
    scene.runs.clear();
    CHECK(benchmark::camera_check(scene) == "–");
}
