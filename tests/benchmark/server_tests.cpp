#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

import ngine.core;
import ngine.filesystem;
import ngine.serialize;
import benchmark.report;
import benchmark.rules;
import benchmark.scene;
import benchmark.server;
import benchmark.stress;

using Catch::Approx;
using ngine::f64;
namespace json = ngine::json;

namespace {

constexpr std::string_view valid =
    R"({"format": "ngine.benchmark-server", "version": 1, "title": "Test",
        "scene": "scenes/test.json",
        "stress": {"kind": "players", "stages": [2, 8], "goal": 8, "budget_ms": 16.67}})";

std::string error_of(std::string_view from, std::string_view to) {
    std::string text{valid};
    const auto at = text.find(from);
    REQUIRE(at != std::string::npos);
    text.replace(at, from.size(), to);
    const auto value = json::parse(text);
    REQUIRE(value);
    const auto desc = benchmark::parse_server(*value);
    REQUIRE_FALSE(desc);
    return desc.error();
}

// Ein Lauf mit 20 Ticks zu ms und einem Ausreißer.
benchmark::Run run_of(f64 ms, f64 longest, f64 players) {
    benchmark::Run run;
    run.frame_ms.assign(20, ms);
    run.frame_ms.back() = longest;
    // Je Tick zwei Abschnitte; der Ausreißer kommt vom Terrain, sonst ist die Physik am teuersten.
    run.cpu = {.names = {"Physics", "Terrain"}, .values = {}};
    for (const f64 tick : run.frame_ms) {
        run.cpu.values.insert(run.cpu.values.end(), {ms / 2.0, tick - ms});
    }
    run.reached = players;
    run.net = benchmark::NetLoad{.to_player = 20.0 * 1024.0,
                                 .to_player_peak = 30.0 * 1024.0,
                                 .from_player = 5.0 * 1024.0,
                                 .entities = 120.0,
                                 .late = 0.25};
    return run;
}

} // namespace

TEST_CASE("Benchmark server test parses its scene and players", "[benchmark]") {
    const auto value = json::parse(valid);
    REQUIRE(value);
    const auto desc = benchmark::parse_server(*value);
    REQUIRE(desc);
    CHECK(desc->title == "Test");
    CHECK(desc->scene == "scenes/test.json");
    CHECK(desc->stress.kind == benchmark::StressKind::Players);
    CHECK(desc->stress.stages == std::vector<f64>{2.0, 8.0});

    CHECK(error_of("ngine.benchmark-server", "ngine.scene").find("format") != std::string::npos);
    CHECK(error_of("\"version\": 1", "\"version\": 2").find("version") != std::string::npos);
    CHECK(error_of("\"scene\"", "\"place\"").find("place") != std::string::npos);
    CHECK(error_of("scenes/test.json", "").find("scene") != std::string::npos);
    CHECK(error_of("\"players\"", "\"flight\"").find("players") != std::string::npos);
    CHECK(error_of("[2, 8]", "[0, 8]").find("integers") != std::string::npos);
    CHECK(error_of("[2, 8]", "[2, 8.5]").find("integers") != std::string::npos);
    CHECK(error_of("[2, 8]", "[2, 5000]").find("integers") != std::string::npos);
}

TEST_CASE("Benchmark comes with a server test up to the goal of 64 players", "[benchmark]") {
    const auto text =
        ngine::filesystem::read_text(NGINE_BENCHMARK_ASSETS "/server/playground.json");
    REQUIRE(text);
    const auto value = json::parse(*text);
    REQUIRE(value);
    const auto desc = benchmark::parse_server(*value);
    REQUIRE(desc);
    CHECK(desc->stress.stages == std::vector<f64>{16.0, 32.0, 64.0});
    CHECK(desc->stress.goal == 64.0);
    CHECK(desc->stress.budget_ms == Approx(1000.0 / 60.0).margin(0.01));
    CHECK(ngine::filesystem::exists(std::string{NGINE_BENCHMARK_ASSETS "/../"} + desc->scene));
}

TEST_CASE("Benchmark comes with a game to host, alone and with other players", "[benchmark]") {
    const auto text = ngine::filesystem::read_text(NGINE_BENCHMARK_ASSETS "/host/playground.json");
    REQUIRE(text);
    const auto value = json::parse(*text);
    REQUIRE(value);
    const auto desc = benchmark::parse_server(*value, benchmark::StressKind::Hosting);
    REQUIRE(desc);
    CHECK(desc->stress.stages == std::vector<f64>{1.0, 4.0, 8.0, 16.0});
    CHECK(ngine::filesystem::exists(std::string{NGINE_BENCHMARK_ASSETS "/../"} + desc->scene));

    const auto server = benchmark::parse_server(*value);
    REQUIRE_FALSE(server);
    CHECK(server.error().find("kind must be players") != std::string::npos);
}

TEST_CASE("Benchmark scenes do not take the load of a server or host", "[benchmark]") {
    const auto file = ngine::filesystem::read_text(NGINE_BENCHMARK_ASSETS "/stress/flight.json");
    REQUIRE(file);
    const auto at = file->find("\"flight\"");
    REQUIRE(at != std::string::npos);
    for (const std::string_view kind : {"\"players\"", "\"hosting\""}) {
        CAPTURE(kind);
        std::string text = *file;
        text.replace(at, std::string_view{"\"flight\""}.size(), kind);
        const auto value = json::parse(text);
        REQUIRE(value);
        const auto scene = benchmark::parse_scene(*value);
        REQUIRE_FALSE(scene);
        CHECK(scene.error().find("benchmark/host") != std::string::npos);
    }
}

TEST_CASE("Benchmark report lists ticks and bandwidth of a server without GPU", "[benchmark]") {
    benchmark::SceneResult measured{.scene = "server-test", .runs = {}};
    measured.runs.push_back(run_of(4.0, 10.0, 16.0));
    measured.runs.push_back(run_of(8.0, 20.0, 31.0));
    benchmark::Report report;
    report.preset = "Server";
    report.rules.runs = 1;
    report.stress.push_back(benchmark::split_stages(
        std::move(measured), "Server",
        {.kind = benchmark::StressKind::Players, .stages = {16, 32}, .goal = 64, .budget_ms = 15.0},
        1));

    const auto read = benchmark::report_from_json(benchmark::to_json(report, false));
    REQUIRE(read);
    const auto& run = read->stress.at(0).stages.at(1).result.runs.at(0);
    REQUIRE(run.net);
    CHECK(run.net->to_player == 20.0 * 1024.0);
    CHECK(run.net->to_player_peak == 30.0 * 1024.0);
    CHECK(run.net->from_player == 5.0 * 1024.0);
    CHECK(run.net->entities == 120.0);
    CHECK(run.net->late == 0.25);

    // Das Budget gilt für den längsten Tick: 10 ms bei 16 und 20 ms bei 32 Spielern.
    const std::string text = benchmark::to_markdown(report);
    CHECK(text.find(
              "15 ms in the longest tick is enough for about 24 players. Target: 64 players.") !=
          std::string::npos);
    CHECK(text.find("| 32 | 31 | 8.00 | 17.72 | 20.00 | Physics 4.00 | Terrain 12.00 | 120 | 20.0 "
                    "| 30.0 | 5.0 | 25 % |") != std::string::npos);
    CHECK(text.find("GPU") == std::string::npos);
    CHECK(text.find("Settings") == std::string::npos);
}
