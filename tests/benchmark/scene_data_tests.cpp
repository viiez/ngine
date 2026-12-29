#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <optional>
#include <string>

import ngine.core;
import ngine.filesystem;
import ngine.math;
import ngine.reflect;
import ngine.render;
import ngine.serialize;
import ngine.voxel;
import ngine.world;
import ngine.scene;
import benchmark.path;
import benchmark.scene;

using ngine::f64;
using ngine::i64;
using ngine::math::DVec3;
namespace json = ngine::json;

// Wächter für die Daten der Szenen (R7.2): Der Flug bleibt in der Luft oder im ausgehöhlten
// Stollen. Ändert sich der Generator, fällt hier auf, wenn eine Kamera in den Fels fliegt.
// Geprüft am Generator ohne GPU, wie die App die Welt lädt (scene::load_scene()).
TEST_CASE("Benchmark flights stay out of solid ground", "[benchmark]") {
    ngine::reflect::TypeRegistry types;
    ngine::scene::register_types(types);
    ngine::render::register_types(types);
    const std::string folder = NGINE_BENCHMARK_ASSETS "/scenes";
    const auto entries = ngine::filesystem::list_directory(folder);
    REQUIRE(entries);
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
        // Stresstests liegen in einem eigenen Ordner; Szenen zählen zur Punktzahl.
        CHECK_FALSE(scene->stress);
        ngine::world::World world{types};
        REQUIRE(ngine::scene::load_scene(world, json::write(scene->world)));
        std::optional<ngine::voxel::Generator> generator;
        DVec3 origin;
        world.each<ngine::world::Terrain>(
            [&](ngine::world::Entity terrain, ngine::world::Terrain& desc) {
                generator.emplace(ngine::world::generator_desc(desc));
                if (const auto* transform = terrain.get<ngine::world::Transform>()) {
                    origin = transform->position;
                }
            });
        REQUIRE(generator);
        const auto voxel = [&](f64 meters, f64 offset) {
            return static_cast<i64>(std::round((meters - offset) / ngine::voxel::voxel_size));
        };
        const benchmark::GroundHeight ground = [&](f64 x, f64 z) {
            return origin.y + generator->height(voxel(x, origin.x), voxel(z, origin.z)) *
                                  ngine::voxel::voxel_size;
        };
        const auto spheres = benchmark::resolve_edits(*scene, ground);
        const auto carved = [&](DVec3 point) {
            for (const benchmark::SphereEdit& sphere : spheres) {
                if (sphere.mode == benchmark::EditMode::Remove &&
                    ngine::math::length(point - sphere.center) < sphere.radius) {
                    return true;
                }
            }
            return false;
        };
        const auto solid = [&](DVec3 point) {
            return generator
                           ->sample(voxel(point.x, origin.x), voxel(point.y, origin.y),
                                    voxel(point.z, origin.z))
                           .density > 0 &&
                   !carved(point);
        };
        const benchmark::CameraPath path = benchmark::resolve_path(*scene, ground);
        // Alle 50 ms die Kamera und ihre Nachbarn im Abstand von 1 m.
        int blocked = 0;
        for (f64 time = 0.0; time <= path.duration(); time += 0.05) {
            const DVec3 eye = path.at(time).eye;
            for (const DVec3 offset :
                 {DVec3{0, 0, 0}, DVec3{1, 0, 0}, DVec3{-1, 0, 0}, DVec3{0, 1, 0}, DVec3{0, -1, 0},
                  DVec3{0, 0, 1}, DVec3{0, 0, -1}}) {
                blocked += solid(eye + offset) ? 1 : 0;
            }
        }
        CHECK(blocked == 0);
    }
}
