#include <catch2/catch_test_macros.hpp>

#include <string>

import ngine.core;
import ngine.serialize;
import benchmark.micro;

// Bericht der Mikrobenchmarks (R7.2, ngine_bench). Die Messungen selbst laufen nicht in ctest.

using namespace ngine;

namespace {

benchmark::MicroReport sample_report() {
    benchmark::MicroReport report;
    report.engine_version = "0.1.0 (abc)";
    report.system = {.cpu = {.model = "Test-CPU",
                             .physical_cores = 8,
                             .logical_cores = 16,
                             .simd_features = {"avx2"}},
                     .memory_bytes = u64{16} << 30,
                     .os = "Testsystem"};
    report.results = {{.group = "Terrain",
                       .name = "Chunk vermaschen",
                       .mean_ns = 200'000.0,
                       .low_ns = 198'000.0,
                       .high_ns = 203'000.0,
                       .deviation_ns = 10'000.0,
                       .samples = 100}};
    return report;
}

} // namespace

TEST_CASE("Durations use the unit that keeps three digits", "[benchmark]") {
    CHECK(benchmark::duration_text(0.0) == "0.00 ns");
    CHECK(benchmark::duration_text(4.214) == "4.21 ns");
    CHECK(benchmark::duration_text(42.14) == "42.1 ns");
    CHECK(benchmark::duration_text(999.4) == "999 ns");
    CHECK(benchmark::duration_text(999.6) == "1.00 µs");
    CHECK(benchmark::duration_text(12'345.0) == "12.3 µs");
    CHECK(benchmark::duration_text(4.5e6) == "4.50 ms");
    CHECK(benchmark::duration_text(2.0e9) == "2.00 s");
}

TEST_CASE("Micro benchmark report holds machine, commit and every result", "[benchmark]") {
    const benchmark::MicroReport report = sample_report();
    const json::Value value = benchmark::to_json(report);
    REQUIRE(value.find("format") != nullptr);
    CHECK(*value.find("format") == json::Value{benchmark::micro_format});
    CHECK(*value.find("version") == json::Value{benchmark::micro_format_version});
    CHECK(*value.find("engine_version") == json::Value{"0.1.0 (abc)"});
    CHECK(*value.find("hardware")->find("cpu")->find("model") == json::Value{"Test-CPU"});
    const json::Array* results = value.find("results")->array();
    REQUIRE(results != nullptr);
    REQUIRE(results->size() == 1);
    CHECK(*results->front().find("name") == json::Value{"Chunk vermaschen"});
    CHECK(*results->front().find("mean_ns") == json::Value{200'000.0});
    CHECK(*results->front().find("samples") == json::Value{100});

    const std::string text = benchmark::to_markdown(report);
    CHECK(text.find("| CPU | Test-CPU (8 Kerne, 16 Threads; avx2) |") != std::string::npos);
    CHECK(text.find("| Terrain | Chunk vermaschen | 200 µs | 198 µs bis 203 µs | 5.0 % |") !=
          std::string::npos);
}

TEST_CASE("Micro benchmark report without results is valid", "[benchmark]") {
    // Eine Auswahl ohne Treffer oder nur Listen: leere Liste statt null.
    const json::Value value = benchmark::to_json(benchmark::MicroReport{});
    REQUIRE(value.find("results")->array() != nullptr);
    CHECK(value.find("results")->array()->empty());
}
