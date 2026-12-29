#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>

import ngine.core;
import ngine.math;
import ngine.asset;
import ngine.reflect;
import ngine.render;
import ngine.scene;
import ngine.world;
import ngine.terrain;

// Wind und Formen der Pflanzen im Renderer ohne GPU (R6.5, NAT-01, NAT-02, ADR 0060): dieselben
// Rechnungen wie wind.slang.

using namespace ngine;

namespace {

f32 length2(math::Vec2 v) {
    return std::sqrt(v.x * v.x + v.y * v.y);
}

} // namespace

TEST_CASE("Gusts are smooth noise between 0 and 1 that repeats every few cells", "[render]") {
    f32 low = 1.0f;
    f32 high = 0.0f;
    for (int i = 0; i < 4000; ++i) {
        const math::Vec2 p{static_cast<f32>(i) * 0.173f - 300.0f,
                           static_cast<f32>(i % 53) * 0.311f - 7.0f};
        const f32 g = render::wind_gust(p);
        low = std::min(low, g);
        high = std::max(high, g);
        // Periodisch mit wind_cells Zellen.
        const auto period = static_cast<f32>(render::wind_cells);
        CHECK(std::abs(render::wind_gust({p.x + period, p.y}) - g) < 1e-3f);
        CHECK(std::abs(render::wind_gust({p.x, p.y - period * 2.0f}) - g) < 1e-3f);
        // Glatt: kleine Schritte, kleine Änderungen.
        CHECK(std::abs(render::wind_gust({p.x + 0.01f, p.y}) - g) < 0.05f);
    }
    CHECK(low >= 0.0f);
    CHECK(high <= 1.0f);
    CHECK(high - low > 0.4f);
}

TEST_CASE("Wind bends plants downwind within the bound and the gusts travel with it", "[render]") {
    const scene::Wind wind{
        .direction = {1.0f, 0.0f, 0.0f}, .speed = 8.0f, .gusts = 0.5f, .gust_size = 20.0f};
    const math::Vec3 velocity = render::wind_velocity(wind);
    CHECK(velocity.x == 8.0f);
    CHECK(velocity.y == 0.0f);
    CHECK(velocity.z == 0.0f);
    const f32 bound = render::wind_max_bend(wind);
    CHECK(bound > 0.8f * 1.5f);

    const math::DVec3 camera{1234.5, 10.0, -987.25};
    const render::WindFrame frame = render::wind_frame(wind, camera, 100.0, 99.98);
    CHECK(frame.wind.x == 1.0f);
    CHECK(frame.wind.y == 0.0f);
    CHECK(frame.wind.z == 0.8f);
    CHECK(frame.wind.w == 0.5f);
    CHECK(frame.noise.z == 1.0f / 20.0f);
    // Versatz eingerastet auf eine Periode des Felds.
    const f32 period = static_cast<f32>(render::wind_cells) * 20.0f;
    CHECK(frame.noise.x >= 0.0f);
    CHECK(frame.noise.x < period);
    CHECK(frame.noise.y >= 0.0f);
    CHECK(frame.noise.y < period);

    f32 along = 0.0f;
    for (int i = 0; i < 500; ++i) {
        const math::Vec3 root{static_cast<f32>(i % 25) * 3.1f - 40.0f, 0.0f,
                              static_cast<f32>(i / 25) * 2.7f - 30.0f};
        const f32 phase = static_cast<f32>(i % 17) / 17.0f;
        const math::Vec2 bend = render::wind_bend(frame, root, phase);
        CHECK(length2(bend) <= bound + 1e-4f);
        along += bend.x;
    }
    // Im Mittel in Windrichtung.
    CHECK(along / 500.0f > 0.3f);

    // Eine Böe, die jetzt an x liegt, liegt nach dt Sekunden an x + v·dt. Nach 4 s schwingt das
    // Flattern (0,5 Hz und 1,25 Hz) wieder gleich.
    const render::WindFrame later = render::wind_frame(wind, camera, 104.0, 103.98);
    for (int i = 0; i < 50; ++i) {
        const math::Vec3 root{static_cast<f32>(i) * 1.7f - 30.0f, 0.0f,
                              static_cast<f32>(i) * -0.9f};
        const math::Vec3 moved{root.x + 32.0f, 0.0f, root.z};
        const f32 before = length2(render::wind_bend(frame, root, 0.25f));
        const f32 after = length2(render::wind_bend(later, moved, 0.25f));
        CHECK(std::abs(before - after) < 2e-3f);
    }

    // Der letzte Frame: gleiche Zeit wie previous_time.
    const render::WindFrame back = render::wind_frame(wind, camera, 99.98, 99.96);
    for (int i = 0; i < 20; ++i) {
        const math::Vec3 root{static_cast<f32>(i) * 2.3f, 0.0f, 5.0f};
        const math::Vec2 a = render::wind_bend(frame, root, 0.6f, true);
        const math::Vec2 b = render::wind_bend(back, root, 0.6f);
        CHECK(std::abs(a.x - b.x) < 1e-4f);
        CHECK(std::abs(a.y - b.y) < 1e-4f);
    }

    // Ohne Wind steht alles still.
    const render::WindFrame calm = render::wind_frame({.speed = 0.0f}, camera, 5.0, 4.9);
    const math::Vec2 still = render::wind_bend(calm, {1.0f, 0.0f, 2.0f}, 0.3f);
    CHECK(still.x == 0.0f);
    CHECK(still.y == 0.0f);
    CHECK(render::wind_max_bend({.speed = 0.0f}) == 0.0f);
}

TEST_CASE("Wind far from the origin bends like near it", "[render]") {
    // Das Feld wiederholt sich nach wind_cells Böen; 10 000 km sind ein Vielfaches davon (--far).
    const scene::Wind wind{};
    const render::WindFrame near = render::wind_frame(wind, {12.0, 0.0, -30.0}, 40.0, 39.9);
    const render::WindFrame far =
        render::wind_frame(wind, {1.0e7 + 12.0, 0.0, -1.0e7 - 30.0}, 40.0, 39.9);
    for (int i = 0; i < 40; ++i) {
        const math::Vec3 root{static_cast<f32>(i) * 4.1f - 60.0f, 0.0f, static_cast<f32>(i) * 1.3f};
        const math::Vec2 a = render::wind_bend(near, root, 0.1f);
        const math::Vec2 b = render::wind_bend(far, root, 0.1f);
        CHECK(std::abs(a.x - b.x) < 1e-3f);
        CHECK(std::abs(a.y - b.y) < 1e-3f);
    }
}

TEST_CASE("Built-in plant shapes have their height and a trunk for trees", "[render]") {
    for (const terrain::VegetationKind& kind : terrain::standard_vegetation().kinds) {
        const render::PlantModel model = render::build_plant_model(kind);
        CHECK(model.height == kind.height);
        CHECK_FALSE(model.crown.indices.empty());
        CHECK(model.crown.indices.size() % 3 == 0);
        CHECK(model.radius > 0.0f);
        CHECK(model.radius < kind.height);
        f32 top = -1e9f;
        f32 bottom = 1e9f;
        for (const asset::Vertex& v : model.crown.vertices) {
            top = std::max(top, v.position.y);
            bottom = std::min(bottom, v.position.y);
            CHECK(std::abs(math::length(v.normal) - 1.0f) < 1e-3f);
        }
        for (const asset::Vertex& v : model.trunk.vertices) {
            bottom = std::min(bottom, v.position.y);
        }
        CHECK(top <= kind.height * 1.02f);
        CHECK(top >= kind.height * 0.85f);
        // Der Stamm reicht etwas in den Boden, der Busch sitzt darauf.
        CHECK(bottom <= 0.05f);
        if (kind.shape == terrain::PlantShape::Bush) {
            CHECK(model.trunk.indices.empty());
        } else {
            CHECK_FALSE(model.trunk.indices.empty());
        }
        // Außen gegen den Uhrzeigersinn: Die Flächennormale zeigt wie die Eckpunkte nach außen.
        u32 outward = 0;
        u32 total = 0;
        for (usize i = 0; i + 2 < model.crown.indices.size(); i += 3) {
            const asset::Vertex& a = model.crown.vertices[model.crown.indices[i]];
            const asset::Vertex& b = model.crown.vertices[model.crown.indices[i + 1]];
            const asset::Vertex& c = model.crown.vertices[model.crown.indices[i + 2]];
            const math::Vec3 face = math::cross(b.position - a.position, c.position - a.position);
            if (math::length(face) < 1e-8f) {
                continue;
            }
            ++total;
            outward += math::dot(face, a.normal + b.normal + c.normal) > 0.0f ? 1u : 0u;
        }
        CHECK(outward == total);
    }
    // Kleine Pflanzen enden früher.
    const terrain::VegetationKind& bush = terrain::standard_vegetation().kinds[0];
    const terrain::VegetationKind& tree = terrain::standard_vegetation().kinds[1];
    CHECK(render::plant_distance(bush, 250.0f) < 250.0f);
    CHECK(render::plant_distance(tree, 250.0f) == 250.0f);
}

TEST_CASE("Grass slots thin out with distance", "[render]") {
    CHECK(render::grass_slots(10.0f, 30.0f, 50.0f, 24.0f) == 6);
    CHECK(render::grass_slots(0.0f, 30.0f, 50.0f, 100.0f) == render::max_grass_slots);
    CHECK(render::grass_slots(40.0f, 30.0f, 50.0f, 24.0f) == 3);
    CHECK(render::grass_slots(49.9f, 30.0f, 50.0f, 24.0f) == 1);
    CHECK(render::grass_slots(50.0f, 30.0f, 50.0f, 24.0f) == 0);
    CHECK(render::grass_slots(5.0f, 30.0f, 50.0f, 0.0f) == 0);
    u32 previous = render::max_grass_slots;
    for (f32 d = 0.0f; d < 60.0f; d += 0.5f) {
        const u32 slots = render::grass_slots(d, 30.0f, 50.0f, 24.0f);
        CHECK(slots <= previous);
        previous = slots;
    }
}

TEST_CASE("Quality levels scale vegetation and the wind is a replicated component", "[render]") {
    const render::RenderSettings low = render::quality_settings(render::Quality::Low);
    const render::RenderSettings high = render::quality_settings(render::Quality::High);
    const render::RenderSettings ultra = render::quality_settings(render::Quality::Ultra);
    CHECK(low.vegetation_distance < high.vegetation_distance);
    CHECK(low.vegetation_density < high.vegetation_density);
    CHECK(low.grass_distance < high.grass_distance);
    CHECK(ultra.grass_distance > high.grass_distance);
    CHECK(ultra.vegetation_shadows > high.vegetation_shadows);

    reflect::TypeRegistry types;
    scene::register_types(types);
    const reflect::TypeInfo* info = types.find<scene::Wind>();
    REQUIRE(info != nullptr);
    CHECK(info->replicated);
    CHECK(info->name == "Wind");
}
