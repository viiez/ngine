#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <expected>
#include <format>
#include <string>
#include <vector>

import ngine.core;
import ngine.math;
import ngine.reflect;
import ngine.serialize;
import ngine.world;
import ngine.scene;

// Szenen lesen und schreiben (WORLD-05): als JSON (Quelle im Editor) und binär (gekocht).

using namespace ngine;

TEST_CASE("Serialize", "[serialize]") {
    reflect::TypeRegistry types;
    scene::register_types(types);
    world::World world{types};
    constexpr i32 count = 1000;
    for (i32 i = 0; i < count; ++i) {
        // Krumme Zahlen, wie sie der Editor schreibt.
        const f64 x = static_cast<f64>(i) * 1.37;
        world.create(std::format("Crate {}", i))
            .set(world::Transform{
                .position = {x, x * 0.11, -x},
                .rotation = math::angle_axis(static_cast<f32>(i) * 0.1f, {0.0f, 1.0f, 0.0f})});
    }
    const std::string text = scene::save_scene(world);
    const std::vector<std::byte> binary = scene::save_scene_binary(world);
    const auto value = json::parse(text);
    REQUIRE(value);

    BENCHMARK("Read JSON, scene with 1,000 entities") {
        return json::parse(text);
    };
    BENCHMARK("Write JSON, scene with 1,000 entities") {
        return json::write(*value);
    };
    BENCHMARK("Save a scene as JSON, 1,000 entities") {
        return scene::save_scene(world);
    };
    BENCHMARK("Load a scene from JSON into a new world, 1,000 entities") {
        world::World loaded{types};
        return scene::load_scene(loaded, text);
    };
    BENCHMARK("Save a binary scene, 1,000 entities") {
        return scene::save_scene_binary(world);
    };
    BENCHMARK("Load a binary scene into a new world, 1,000 entities") {
        world::World loaded{types};
        return scene::load_scene_binary(loaded, binary);
    };

    world::World check{types};
    REQUIRE(scene::load_scene_binary(check, binary) == usize{count});
}
