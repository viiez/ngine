#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>

import ngine.core;
import ngine.filesystem;
import ngine.serialize;
import benchmark.presets;

namespace json = ngine::json;

namespace {

auto parse(std::string_view text) {
    const auto value = json::parse(text);
    REQUIRE(value);
    return benchmark::parse_presets(*value);
}

} // namespace

TEST_CASE("Benchmark presets parse size, quality and scene scale", "[benchmark]") {
    const auto presets = parse(R"({"format": "ngine.benchmark-presets", "version": 1, "presets": [
        {"name": "1080p Hoch", "width": 1920, "height": 1080, "quality": "hoch"},
        {"name": "4K Hochskaliert", "width": 3840, "height": 2160, "quality": "hoch",
         "scene_scale": 0.5}]})");
    REQUIRE(presets);
    REQUIRE(presets->size() == 2);
    CHECK((*presets)[0].name == "1080p Hoch");
    CHECK((*presets)[0].width == 1920);
    CHECK((*presets)[0].scene_scale == 1.0);
    CHECK((*presets)[1].height == 2160);
    CHECK((*presets)[1].scene_scale == 0.5);
}

TEST_CASE("Benchmark presets reject bad entries", "[benchmark]") {
    const auto doubled = parse(R"({"format": "ngine.benchmark-presets", "version": 1, "presets": [
        {"name": "A", "width": 1920, "height": 1080}, {"name": "A", "width": 640, "height": 480}]})");
    REQUIRE_FALSE(doubled);
    CHECK(doubled.error().find("doppelt") != std::string::npos);
    const auto tiny = parse(R"({"format": "ngine.benchmark-presets", "version": 1, "presets": [
        {"name": "A", "width": 16, "height": 1080}]})");
    REQUIRE_FALSE(tiny);
    CHECK(tiny.error().find("width") != std::string::npos);
    const auto scale = parse(R"({"format": "ngine.benchmark-presets", "version": 1, "presets": [
        {"name": "A", "width": 1920, "height": 1080, "scene_scale": 0.1}]})");
    REQUIRE_FALSE(scale);
    CHECK_FALSE(parse(R"({"format": "ngine.benchmark-presets", "version": 1, "presets": []})"));
}

TEST_CASE("Benchmark presets shipped with the engine are valid", "[benchmark]") {
    const auto text = ngine::filesystem::read_text(NGINE_BENCHMARK_ASSETS "/vorgaben.json");
    REQUIRE(text);
    const auto presets = parse(*text);
    REQUIRE(presets);
    CHECK(presets->size() == 5);
}
