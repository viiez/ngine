#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <vector>

import ngine.core;
import ngine.math;
import ngine.reflect;
import ngine.render;
import ngine.world;

// CPU-Seite des Renderers (R6.1, R6.3). Objekte, Meshlets und Lichter je Zelle sortiert die GPU aus
// (gemessen mit ngine_benchmark); auf der CPU bleiben die Tabelle der Instanzen und die Auswahl der
// Lichter. Ohne GPU messbar.

using namespace ngine;

TEST_CASE("Instance table", "[render]") {
    constexpr u32 count = 100'000;
    constexpr u32 slots = 2;
    render::InstanceTable table{slots};
    std::vector<render::GpuInstance> instances(count);
    for (u32 i = 0; i < count; ++i) {
        instances[i].model[0] = {1.0f, 0.0f, 0.0f, static_cast<f32>(i)};
        instances[i].model[1] = {0.0f, 1.0f, 0.0f, 0.0f};
        instances[i].model[2] = {0.0f, 0.0f, 1.0f, 0.0f};
        instances[i].meshlet_count = 4;
    }
    u32 frame = 0;
    // Ein Frame wie im Renderer: alle setzen, dann die Änderungen für den Platz dieses Frames.
    const auto run = [&](u32 moving) {
        for (u32 i = 0; i < moving; ++i) {
            instances[i].model[1].w += 0.01f;
        }
        table.begin_frame();
        for (u32 i = 0; i < count; ++i) {
            table.set({.owner = u64{i} + 1}, instances[i], {});
        }
        table.end_frame();
        return table.take_dirty(++frame % slots).indices.size();
    };
    run(0);
    run(0);
    REQUIRE(table.size() == count);
    REQUIRE(run(0) == 0);

    BENCHMARK("100.000 Instanzen in Ruhe") {
        return run(0);
    };
    BENCHMARK("100.000 Instanzen, 1 % bewegt") {
        return run(count / 100);
    };
    BENCHMARK("100.000 Instanzen, alle bewegt") {
        return run(count);
    };
    REQUIRE(table.size() == count);
}

TEST_CASE("Lights", "[render]") {
    reflect::TypeRegistry types;
    world::register_types(types);
    render::register_types(types);
    world::World world{types};
    // So viele Lichter, wie der Renderer höchstens nimmt (das Ziel von R7 sind 1.024), in einem
    // Raster um die Kamera.
    constexpr usize side = 16;
    static_assert(side * side == render::max_lights);
    for (usize z = 0; z < side; ++z) {
        for (usize x = 0; x < side; ++x) {
            world.create()
                .set(world::Transform{.position = {static_cast<f64>(x) * 4.0 - 32.0, 2.0,
                                                   static_cast<f64>(z) * 4.0 - 32.0}})
                .set(render::PointLight{.range = 6.0f, .cast_shadows = true, .flicker = 0.2f});
        }
    }
    world::update_transforms(world);
    REQUIRE(render::collect_lights(world, {}).lights.size() == side * side);
    BENCHMARK("256 Lichter sammeln") {
        return render::collect_lights(world, {}, 1.0);
    };

    const render::LightList lights = render::collect_lights(world, {});
    const std::array<math::Vec4, 6> planes =
        render::frustum_planes(math::perspective(math::radians(60.0f), 16.0f / 9.0f, 0.1f, 500.0f));
    const render::LocalShadowSettings settings;
    REQUIRE(render::select_shadow_lights(lights.shadows, planes, settings).size() ==
            settings.max_point);
    BENCHMARK("Schattenlichter aus 256 im Sichtstumpf wählen") {
        return render::select_shadow_lights(lights.shadows, planes, settings);
    };
}
