#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>

import ngine.core;
import ngine.filesystem;
import ngine.math;
import ngine.serialize;
import benchmark.path;
import benchmark.scene;

using Catch::Approx;
using ngine::f64;
namespace json = ngine::json;

namespace {

benchmark::SceneDesc parsed(std::string_view text) {
    const auto value = json::parse(text);
    REQUIRE(value);
    auto scene = benchmark::parse_scene(*value);
    if (!scene) {
        FAIL(scene.error());
    }
    return *scene;
}

std::string error_of(std::string_view text) {
    const auto value = json::parse(text);
    REQUIRE(value);
    const auto scene = benchmark::parse_scene(*value);
    REQUIRE_FALSE(scene);
    return scene.error();
}

constexpr std::string_view valley = R"({
    "format": "ngine.benchmark-scene", "version": 1, "title": "Valley",
    "world": {"format": "ngine.scene", "version": 1, "entities": []},
    "edits": [
        {"mode": "remove", "at": [5, -2, 5], "radius": 3},
        {"mode": "remove", "from": [0, -4, 0], "to": [0, -4, 10], "radius": 4, "spacing": 2.5},
        {"mode": "add", "at": [1, 1, 1], "radius": 2, "material": 7}
    ],
    "path": [
        {"t": 0, "eye": [0, 10, 0], "target": [10, 0, 0]},
        {"t": 30, "eye": [100, 20, 0], "target": [110, 0, 0]}
    ]
})";

} // namespace

TEST_CASE("Benchmark scene parses world, edits and flight", "[benchmark]") {
    const benchmark::SceneDesc scene = parsed(valley);
    CHECK(scene.title == "Valley");
    CHECK(scene.heights_above_ground);
    CHECK(scene.world.find("format") != nullptr);
    REQUIRE(scene.edits.size() == 3);
    CHECK(scene.edits[0].mode == benchmark::EditMode::Remove);
    CHECK(scene.edits[0].from.x == scene.edits[0].to.x);
    CHECK(scene.edits[1].spacing == 2.5);
    CHECK(scene.edits[2].mode == benchmark::EditMode::Add);
    CHECK(scene.edits[2].material == 7);
    REQUIRE(scene.path.size() == 2);
    CHECK(scene.path[1].time == 30.0);
    CHECK(scene.path[1].eye.y == 20.0);
}

TEST_CASE("Benchmark scene heights follow the ground", "[benchmark]") {
    const benchmark::SceneDesc scene = parsed(valley);
    // Boden steigt mit x: 0,5 m je Meter.
    const benchmark::GroundHeight ground = [](f64 x, f64 /*z*/) { return 0.5 * x; };
    const benchmark::CameraPath path = benchmark::resolve_path(scene, ground);
    CHECK(path.at(0.0).eye.y == 10.0);
    CHECK(path.at(30.0).eye.y == 70.0);
    CHECK(path.at(30.0).target.y == 55.0);
    // Strecke: Enden über dem Boden, dazwischen gerade; Abstand höchstens spacing.
    const auto spheres = benchmark::resolve_edits(scene, ground);
    REQUIRE(spheres.size() == 1 + 5 + 1);
    CHECK(spheres[0].center.y == Approx(0.5));
    CHECK(spheres[1].center.z == 0.0);
    CHECK(spheres[5].center.z == 10.0);
    CHECK(spheres[3].center.z == Approx(5.0));
    CHECK(spheres[6].material == 7);
    // Absolute Höhen bleiben, wie sie sind.
    benchmark::SceneDesc absolute = scene;
    absolute.heights_above_ground = false;
    CHECK(benchmark::resolve_path(absolute, ground).at(30.0).eye.y == 20.0);
}

TEST_CASE("Benchmark scene reports what is wrong", "[benchmark]") {
    CHECK(error_of(R"({"format": "ngine.scene", "version": 1})").find("format") !=
          std::string::npos);
    CHECK(error_of(R"({"format": "ngine.benchmark-scene", "version": 1, "path": []})")
              .find("world") != std::string::npos);
    const std::string unsorted = error_of(R"({
        "format": "ngine.benchmark-scene", "version": 1, "world": {},
        "path": [{"t": 0, "eye": [0, 0, 0], "target": [1, 0, 0]},
                 {"t": 0, "eye": [1, 0, 0], "target": [2, 0, 0]}]})");
    CHECK(unsorted.find("Control point 2") != std::string::npos);
    const std::string late_start = error_of(R"({
        "format": "ngine.benchmark-scene", "version": 1, "world": {},
        "path": [{"t": 1, "eye": [0, 0, 0], "target": [1, 0, 0]},
                 {"t": 2, "eye": [1, 0, 0], "target": [2, 0, 0]}]})");
    CHECK(late_start.find("Control point 1") != std::string::npos);
    const std::string bad_edit = error_of(R"({
        "format": "ngine.benchmark-scene", "version": 1, "world": {},
        "edits": [{"mode": "dig", "at": [0, 0, 0], "radius": 1}],
        "path": [{"t": 0, "eye": [0, 0, 0], "target": [1, 0, 0]},
                 {"t": 1, "eye": [1, 0, 0], "target": [2, 0, 0]}]})");
    CHECK(bad_edit.find("Edit 1") != std::string::npos);
    const std::string bad_vector = error_of(R"({
        "format": "ngine.benchmark-scene", "version": 1, "world": {},
        "path": [{"t": 0, "eye": [0, 0], "target": [1, 0, 0]},
                 {"t": 1, "eye": [1, 0, 0], "target": [2, 0, 0]}]})");
    CHECK(bad_vector.find("eye") != std::string::npos);
}

TEST_CASE("Benchmark view distance can be overridden for all terrains", "[benchmark]") {
    benchmark::SceneDesc scene = parsed(R"({
        "format": "ngine.benchmark-scene", "version": 1,
        "world": {"format": "ngine.scene", "version": 1, "entities": [
            {"id": 1, "components": {"Terrain": {"seed": 3, "view_distance": 2000}}},
            {"id": 2, "components": {"Name": {"value": "Sky"}}}]},
        "path": [{"t": 0, "eye": [0, 0, 0], "target": [1, 0, 0]},
                 {"t": 1, "eye": [1, 0, 0], "target": [2, 0, 0]}]})");
    CHECK(benchmark::override_view_distance(scene, 400.0) == 1);
    const json::Value& terrain = (*scene.world.find("entities")->array())[0];
    CHECK(terrain.find("components")->find("Terrain")->find("view_distance")->to_f64() == 400.0);
    CHECK(terrain.find("components")->find("Terrain")->find("seed")->to_f64() == 3.0);
    CHECK(benchmark::override_view_distance(scene, 400.0) == 1);
    benchmark::SceneDesc empty = parsed(valley);
    CHECK(benchmark::override_view_distance(empty, 400.0) == 0);
}

TEST_CASE("Benchmark scenes shipped with the engine parse", "[benchmark]") {
    const std::string folder = NGINE_BENCHMARK_ASSETS "/scenes";
    const auto entries = ngine::filesystem::list_directory(folder);
    REQUIRE(entries);
    ngine::usize scenes = 0;
    for (const ngine::filesystem::FileEntry& entry : *entries) {
        if (ngine::filesystem::extension(entry.path) != ".json") {
            continue;
        }
        CAPTURE(entry.path);
        const auto text = ngine::filesystem::read_text(ngine::filesystem::join(folder, entry.path));
        REQUIRE(text);
        const benchmark::SceneDesc scene = parsed(*text);
        CHECK_FALSE(scene.title.empty());
        // Rund eine Minute Flug (Plan R7.2).
        CHECK(scene.path.back().time >= 30.0);
        ++scenes;
    }
    CHECK(scenes >= 3);
}
