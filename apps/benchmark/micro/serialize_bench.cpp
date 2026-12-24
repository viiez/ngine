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

// Szenen lesen und schreiben (WORLD-05): als JSON (Quelle im Editor) und binär (gekocht).

using namespace ngine;

TEST_CASE("Serialize", "[serialize]") {
    reflect::TypeRegistry types;
    world::register_types(types);
    world::World world{types};
    constexpr i32 count = 1000;
    for (i32 i = 0; i < count; ++i) {
        // Krumme Zahlen, wie sie der Editor schreibt.
        const f64 x = static_cast<f64>(i) * 1.37;
        world.create(std::format("Kiste {}", i))
            .set(world::Transform{
                .position = {x, x * 0.11, -x},
                .rotation = math::angle_axis(static_cast<f32>(i) * 0.1f, {0.0f, 1.0f, 0.0f})});
    }
    const std::string text = world::save_scene(world);
    const std::vector<std::byte> binary = world::save_scene_binary(world);
    const auto value = json::parse(text);
    REQUIRE(value);

    BENCHMARK("JSON lesen, Szene mit 1.000 Entities") {
        return json::parse(text);
    };
    BENCHMARK("JSON schreiben, Szene mit 1.000 Entities") {
        return json::write(*value);
    };
    BENCHMARK("Szene als JSON speichern, 1.000 Entities") {
        return world::save_scene(world);
    };
    BENCHMARK("Szene aus JSON in eine neue Welt laden, 1.000 Entities") {
        world::World loaded{types};
        return world::load_scene(loaded, text);
    };
    BENCHMARK("Szene binär speichern, 1.000 Entities") {
        return world::save_scene_binary(world);
    };
    BENCHMARK("Szene binär in eine neue Welt laden, 1.000 Entities") {
        world::World loaded{types};
        return world::load_scene_binary(loaded, binary);
    };

    world::World check{types};
    REQUIRE(world::load_scene_binary(check, binary) == usize{count});
}
