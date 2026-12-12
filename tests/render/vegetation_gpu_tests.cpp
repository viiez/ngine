#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cstdlib>
#include <memory>
#include <optional>
#include <vector>

import ngine.core;
import ngine.math;
import ngine.reflect;
import ngine.rhi;
import ngine.rhi.vulkan;
import ngine.asset;
import ngine.jobs;
import ngine.voxel;
import ngine.world;
import ngine.render;

// Vegetation und Wind (R6.5) über lavapipe: Bäume und Büsche als Instanzen, Gras im eigenen Pass,
// Wind bewegt beides, Schalter des Renderers nehmen sie heraus. Mit und ohne Mesh Shader, ohne
// Fehler der Validation Layers.

using namespace ngine;
using math::DVec3;
using math::Vec3;

namespace {

reflect::TypeRegistry make_types() {
    reflect::TypeRegistry types;
    world::register_types(types);
    render::register_types(types);
    return types;
}

bool gpu_required() {
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
    const char* value = std::getenv("NGINE_REQUIRE_GPU");
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    return value != nullptr && *value != '\0';
}

struct PlantScene {
    std::unique_ptr<rhi::Device> device;
    std::unique_ptr<rhi::Texture> target;
    std::unique_ptr<render::Renderer> renderer;
    static constexpr u32 size = 96;

    static std::optional<PlantScene> create(bool baseline) {
        auto created = rhi::vulkan::create_device({.application_name = "NGine Tests",
                                                   .enable_validation = true,
                                                   .disabled_features = {.mesh_shader = baseline}});
        if (!created) {
            if (gpu_required()) {
                FAIL("Kein nutzbares Vulkan-Gerät: " + created.error());
            }
            return std::nullopt;
        }
        PlantScene scene;
        scene.device = *std::move(created);
        auto target = scene.device->create_texture(
            {.extent = {size, size},
             .format = rhi::Format::RGBA8Unorm,
             .usage = rhi::TextureUsage::RenderTarget | rhi::TextureUsage::TransferSrc});
        REQUIRE(target);
        scene.target = *std::move(target);
        auto renderer = render::Renderer::create(*scene.device, rhi::Format::RGBA8Unorm);
        REQUIRE(renderer);
        scene.renderer = *std::move(renderer);
        scene.renderer->shadows.resolution = 512;
        scene.renderer->temporal_aa = false;
        scene.renderer->bloom = false;
        scene.renderer->auto_exposure = false;
        scene.renderer->fog = false;
        scene.renderer->frame_time = 1.0f / 60.0f;
        return scene;
    }

    std::vector<u8> render(world::World& world) {
        render::apply_time_of_day(world);
        world::update_transforms(world);
        render::TexturePool pool{*device};
        render::RenderGraph graph;
        const auto output = graph.import_texture("Ziel", *target, rhi::ResourceState::Undefined,
                                                 rhi::ResourceState::TransferSrc);
        renderer->add_passes(graph, world, output);
        device->execute([&](rhi::CommandList& commands) { graph.execute(commands, pool); });
        return device->read_texture(*target, rhi::ResourceState::TransferSrc);
    }
};

// Wie viele Bytes sich zwischen zwei Bildern unterscheiden.
usize changed(const std::vector<u8>& a, const std::vector<u8>& b) {
    usize count = 0;
    for (usize i = 0; i < a.size() && i < b.size(); ++i) {
        count += a[i] != b[i] ? 1 : 0;
    }
    return count;
}

// Ebenes Gras mit dichtem Wald und Gras aus der eingebauten Tabelle, Himmel mit Wind, Kamera
// knapp über dem Boden.
struct Meadow {
    world::VegetationTable table;
    world::Entity terrain;
    world::Entity camera;
};

Meadow build_meadow(world::World& world, jobs::JobSystem& jobs) {
    Meadow meadow;
    meadow.table = world::standard_vegetation();
    for (world::VegetationKind& kind : meadow.table.kinds) {
        kind.density = 1.0f;
        kind.cluster = 0.0f;
        kind.spacing *= 0.6f;
        kind.materials |= 1u << voxel::sand;
    }
    meadow.table.grass.materials |= 1u << voxel::sand;
    meadow.terrain = world.create("Terrain")
                         .set(world::Terrain{.size_x = 4,
                                             .size_y = 1,
                                             .size_z = 4,
                                             .shape = world::TerrainShape::Flat,
                                             .ground = 4.0f})
                         .set(world::Vegetation{});
    (void)world::update_terrains(world, jobs, {.vegetation = &meadow.table});
    world::Entity sky = render::create_sky(world, render::TimeOfDay{.hours = 13.0},
                                           render::Atmosphere{.fog = false});
    sky.set(render::Wind{.speed = 9.0f});
    meadow.camera =
        world.create("Kamera")
            .set(world::Transform{.position = {0.0, 5.6, 14.0},
                                  .rotation = math::look_rotation(
                                      math::normalize(Vec3{0.0f, -0.25f, -1.0f}), {0, 1, 0})})
            .set(render::Camera{.fov_y = math::radians(60.0f)});
    return meadow;
}

} // namespace

TEST_CASE("Trees, bushes and grass are drawn and the wind moves them", "[render][gpu]") {
    const bool baseline = GENERATE(false, true);
    auto scene = PlantScene::create(baseline);
    if (!scene) {
        SKIP("Kein nutzbares Vulkan-Gerät");
    }
    const auto types = make_types();
    world::World world{types};
    jobs::JobSystem jobs{{.worker_count = 2}};
    const Meadow meadow = build_meadow(world, jobs);
    const world::TerrainData& data = *meadow.terrain.get<world::TerrainState>()->data;
    REQUIRE(data.stats.plants > 10);

    render::Renderer& r = *scene->renderer;
    const std::vector<u8> full = scene->render(world);
    const render::RenderStats stats = r.stats();
    CHECK(stats.plants > 10);
    CHECK(stats.plant_shadows > 0);
    CHECK(stats.grass_chunks > 0);
    CHECK(stats.grass_blades > 0);
    CHECK(stats.instances > stats.terrain_chunks);

    // Der Wind bewegt Halme und Kronen zwischen zwei Bildern.
    const std::vector<u8> later = scene->render(world);
    CHECK(changed(full, later) > 50);

    // Ohne Wind steht alles still: zwei Bilder nacheinander sind gleich.
    r.wind = false;
    const std::vector<u8> calm = scene->render(world);
    CHECK(changed(calm, scene->render(world)) == 0);

    // Ohne Gras und ohne Bäume ändert sich das Bild jeweils deutlich.
    r.grass = false;
    const std::vector<u8> no_grass = scene->render(world);
    CHECK(r.stats().grass_chunks == 0);
    CHECK(changed(calm, no_grass) > 300);
    r.vegetation = false;
    const std::vector<u8> bare = scene->render(world);
    CHECK(r.stats().plants == 0);
    CHECK(changed(no_grass, bare) > 300);

    // Weite 0 heißt ebenfalls nichts; Schatten der Pflanzen nur in der Nähe.
    r.vegetation = true;
    r.vegetation_shadows = 0.0f;
    (void)scene->render(world);
    CHECK(r.stats().plants > 0);
    CHECK(r.stats().plant_shadows == 0);
    CHECK(scene->device->validation_errors() == 0);
}

TEST_CASE("Plants fade out in the distance and follow the quality level", "[render][gpu]") {
    auto scene = PlantScene::create(false);
    if (!scene) {
        SKIP("Kein nutzbares Vulkan-Gerät");
    }
    const auto types = make_types();
    world::World world{types};
    jobs::JobSystem jobs{{.worker_count = 2}};
    const Meadow meadow = build_meadow(world, jobs);
    render::Renderer& r = *scene->renderer;
    (void)scene->render(world);
    const u32 all = r.stats().plants;
    REQUIRE(all > 10);

    // Weniger Weite, weniger Pflanzen; Stufe Niedrig zeichnet nur einen Teil.
    r.vegetation_distance = 15.0f;
    (void)scene->render(world);
    CHECK(r.stats().plants < all);
    r.vegetation_distance = 250.0f;
    r.apply_settings(render::quality_settings(render::Quality::Low));
    r.temporal_aa = false;
    r.bloom = false;
    r.auto_exposure = false;
    r.fog = false;
    (void)scene->render(world);
    CHECK(r.stats().plants < all);
    CHECK(r.stats().plants > 0);
    CHECK(r.stats().grass_chunks > 0);
    CHECK(scene->device->validation_errors() == 0);
}
