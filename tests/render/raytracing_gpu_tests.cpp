#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

import ngine.core;
import ngine.math;
import ngine.reflect;
import ngine.rhi;
import ngine.rhi.vulkan;
import ngine.asset;
import ngine.world;
import ngine.render;

// Raytracing und globale Beleuchtung im Renderer (R6.6, ADR 0061) über lavapipe: Strukturen,
// Verdeckung, indirektes Licht in einem Raum mit Öffnung, Bau mit Budget und der Rückfall ohne
// die Stufe Raytracing.

using namespace ngine;
using math::DVec3;
using math::Vec3;
using math::Vec4;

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

struct RayScene {
    std::unique_ptr<rhi::Device> device;
    std::unique_ptr<rhi::Texture> target;
    std::unique_ptr<render::Renderer> renderer;
    // Nach dem Renderer, damit die Modelle vor ihm freigegeben werden.
    std::unique_ptr<asset::ResourceManager> resources;
    u32 models = 0;
    static constexpr u32 size = 96;

    // without_rays: Gerät ohne die Stufe Raytracing (Rückfallpfad).
    static std::optional<RayScene> create(bool without_rays = false) {
        auto created =
            rhi::vulkan::create_device({.application_name = "NGine Tests",
                                        .enable_validation = true,
                                        .disabled_features = {.ray_tracing = without_rays}});
        if (!created) {
            if (gpu_required()) {
                FAIL("No usable Vulkan device: " + created.error());
            }
            return std::nullopt;
        }
        RayScene scene;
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
        scene.resources = std::make_unique<asset::ResourceManager>();
        scene.renderer->set_resources(scene.resources.get());
        // Klein und schnell für lavapipe; kaum Umgebungslicht.
        render::Renderer& r = *scene.renderer;
        r.shadows.resolution = 512;
        r.temporal_aa = false;
        r.bloom = false;
        r.lighting = {.sky_color = {0.01f, 0.01f, 0.01f}, .ground_color = {0.01f, 0.01f, 0.01f}};
        r.gi_probes = {12, 6, 12};
        r.gi_spacing = 1.0f;
        r.gi_cascades = 1;
        r.gi_rays = 64;
        r.gi_update_period = 1;
        return scene;
    }

    [[nodiscard]] bool rays() const {
        return device->capabilities().features.ray_tracing;
    }

    asset::AssetRef mesh(const asset::Primitive& primitive, const render::Material& material) {
        const u32 index = renderer->materials().add(material);
        const std::vector<render::SubmeshData> submeshes{
            {.vertices = primitive.vertices, .indices = primitive.indices, .material = index}};
        auto added = renderer->meshes().add(submeshes);
        REQUIRE(added);
        render::ModelInstance instance;
        instance.meshes.push_back(*added);
        instance.materials.push_back(index);
        const asset::AssetId id = asset::generated_id("test.rays." + std::to_string(++models));
        resources->add(id, render::GpuModel{*renderer, std::move(instance), {}});
        return {.asset = id, .index = 0};
    }

    std::vector<u8> render(world::World& world) {
        world::update_transforms(world);
        render::TexturePool pool{*device};
        render::RenderGraph graph;
        const auto output = graph.import_texture("Target", *target, rhi::ResourceState::Undefined,
                                                 rhi::ResourceState::TransferSrc);
        renderer->add_passes(graph, world, output);
        device->execute([&](rhi::CommandList& commands) { graph.execute(commands, pool); });
        return device->read_texture(*target, rhi::ResourceState::TransferSrc);
    }
};

// Rotwert des Pixels, auf das ein Weltpunkt fällt.
int red_at(const std::vector<u8>& pixels, world::World& world, DVec3 point) {
    const auto camera = render::find_camera(world);
    REQUIRE(camera);
    const Vec4 clip = render::view_projection(*camera, 1.0f) *
                      math::extend(math::to_f32(point - camera->position), 1.0f);
    const f32 size = static_cast<f32>(RayScene::size);
    const auto x = static_cast<usize>((clip.x / clip.w * 0.5f + 0.5f) * size);
    const auto y = static_cast<usize>((0.5f - clip.y / clip.w * 0.5f) * size);
    REQUIRE(x < RayScene::size);
    REQUIRE(y < RayScene::size);
    return pixels[(y * RayScene::size + x) * 4];
}

world::Entity look_at(world::World& world, DVec3 eye, DVec3 target) {
    const Vec3 forward = math::to_f32(target - eye);
    return world.create("Camera")
        .set(world::Transform{.position = eye,
                              .rotation = math::look_rotation(forward, {0.0f, 1.0f, 0.0f})})
        .set(render::Camera{.fov_y = math::radians(60.0f)});
}

world::Entity sun_from_above(world::World& world, f32 intensity = 3.0f) {
    return world.create("Sun")
        .set(world::Transform{.rotation = math::look_rotation({0, -1, 0}, {0, 0, -1})})
        .set(render::DirectionalLight{.intensity = intensity});
}

} // namespace

TEST_CASE("Ray tracing builds structures and falls back without the tier", "[render][gpu][rays]") {
    const bool without_rays = GENERATE(false, true);
    auto scene = RayScene::create(without_rays);
    if (!scene) {
        SKIP("No usable Vulkan device");
    }
    const bool rays = scene->rays();
    INFO("Raytracing: " << rays);
    const render::Material grey{.base_color = {0.8f, 0.8f, 0.8f, 1.0f}, .roughness = 0.9f};
    const asset::AssetRef ground = scene->mesh(asset::make_box({10.0f, 0.1f, 10.0f}), grey);
    const asset::AssetRef cube = scene->mesh(asset::make_box({0.5f, 0.5f, 0.5f}), grey);
    const auto types = make_types();
    world::World world{types};
    const DVec3 origin{-2.0e6, 20.0, 5.0e6};
    world.create("Ground")
        .set(world::Transform{.position = origin + DVec3{0.0, -0.1, 0.0}})
        .set(render::MeshRenderer{.mesh = ground});
    world.create("Cube")
        .set(world::Transform{.position = origin + DVec3{0.0, 1.5, 0.0}})
        .set(render::MeshRenderer{.mesh = cube});
    sun_from_above(world);
    look_at(world, origin + DVec3{0.0, 3.0, 6.0}, origin);

    render::Renderer& r = *scene->renderer;
    const auto pixels = scene->render(world);
    const int shadow = red_at(pixels, world, origin + DVec3{0.0, 0.0, 0.2});
    const int lit = red_at(pixels, world, origin + DVec3{2.0, 0.0, 0.5});
    INFO("Shadow " << shadow << ", light " << lit);
    // Mit Strahlen wie mit Kaskaden: Schatten unter dem Würfel.
    CHECK(lit > 150);
    CHECK(shadow < 60);
    const render::RenderStats stats = r.stats();
    CHECK(stats.ray_tracing == rays);
    CHECK(stats.soft_shadows == rays);
    if (rays) {
        CHECK(stats.ray_instances == 2);
        CHECK(stats.blas_count == 2);
        CHECK(stats.blas_builds == 2);
        CHECK(stats.blas_triangles == 24);
        CHECK(stats.ambient_occlusion == 2);
        CHECK(stats.probes == 12 * 6 * 12);
        CHECK(stats.probes_updated == stats.probes);
    } else {
        CHECK(stats.ray_instances == 0);
        CHECK(stats.blas_count == 0);
        CHECK(stats.ambient_occlusion == 1);
        CHECK(stats.probes == 0);
    }

    // Das zweite Bild baut nichts neu.
    (void)scene->render(world);
    CHECK(r.stats().blas_builds == 0);
    CHECK(r.stats().blas_count == (rays ? 2u : 0u));

    // Abgeschaltet wie ohne die Stufe: Kaskaden, Verdeckung im Bildraum; die BLAS fallen nach
    // einigen Bildern weg.
    r.ray_tracing = false;
    std::vector<u8> fallback;
    for (int frame = 0; frame < 6; ++frame) {
        fallback = scene->render(world);
    }
    CHECK_FALSE(r.stats().ray_tracing);
    CHECK(r.stats().ambient_occlusion == 1);
    CHECK(r.stats().probes == 0);
    CHECK(r.stats().blas_count == 0);
    CHECK(red_at(fallback, world, origin + DVec3{0.0, 0.0, 0.2}) < 60);
    CHECK(red_at(fallback, world, origin + DVec3{2.0, 0.0, 0.5}) > 150);

    // Und wieder an.
    r.ray_tracing = true;
    (void)scene->render(world);
    CHECK(r.stats().ray_tracing == rays);
    CHECK(scene->device->validation_errors() == 0);
}

// Die ersten Bilder einer Szene haben noch keine Instanzen, weil das Terrain noch lädt (R7.2).
// Probes und Schatten verfolgen die TLAS trotzdem, also muss sie auch dann gebaut sein. lavapipe
// verzeiht eine ungebaute, deshalb zählt der Test die Plätze.
TEST_CASE("Rays trace a scene without any instance", "[render][gpu][rays]") {
    auto scene = RayScene::create();
    if (!scene) {
        SKIP("No usable Vulkan device");
    }
    if (!scene->rays()) {
        SKIP("The device does not have the raytracing feature");
    }
    const auto types = make_types();
    world::World world{types};
    const DVec3 origin{0.0, 20.0, 0.0};
    sun_from_above(world);
    look_at(world, origin + DVec3{0.0, 3.0, 6.0}, origin);
    render::Renderer& r = *scene->renderer;
    for (int frame = 0; frame < 3; ++frame) {
        (void)scene->render(world);
        INFO("Image " << frame);
        CHECK(r.stats().ray_tracing);
        CHECK(r.stats().tlas_slots == 1);
        CHECK(r.stats().ray_instances == 0);
        CHECK(r.stats().probes_updated > 0);
    }

    // Kommt etwas dazu, treffen es die Strahlen im selben Bild.
    const render::Material grey{.base_color = {0.8f, 0.8f, 0.8f, 1.0f}, .roughness = 0.9f};
    world.create("Ground")
        .set(world::Transform{.position = origin + DVec3{0.0, -0.1, 0.0}})
        .set(
            render::MeshRenderer{.mesh = scene->mesh(asset::make_box({10.0f, 0.1f, 10.0f}), grey)});
    world.create("Cube")
        .set(world::Transform{.position = origin + DVec3{0.0, 1.5, 0.0}})
        .set(render::MeshRenderer{.mesh = scene->mesh(asset::make_box({0.5f, 0.5f, 0.5f}), grey)});
    const auto pixels = scene->render(world);
    CHECK(r.stats().ray_instances == 2);
    CHECK(red_at(pixels, world, origin + DVec3{2.0, 0.0, 0.5}) > 150);
    CHECK(red_at(pixels, world, origin + DVec3{0.0, 0.0, 0.2}) < 60);
    CHECK(scene->device->validation_errors() == 0);
}

TEST_CASE("Ambient occlusion darkens the corner next to a box", "[render][gpu][rays]") {
    // Per Strahl mit Raytracing, im Bildraum ohne.
    const bool without_rays = GENERATE(false, true);
    auto scene = RayScene::create(without_rays);
    if (!scene) {
        SKIP("No usable Vulkan device");
    }
    render::Renderer& r = *scene->renderer;
    // Nur Umgebungslicht, hell: Die Verdeckung wirkt nur darauf.
    r.lighting = {.sky_color = {0.8f, 0.8f, 0.8f}, .ground_color = {0.8f, 0.8f, 0.8f}};
    r.global_illumination = false;
    const render::Material grey{.base_color = {0.8f, 0.8f, 0.8f, 1.0f}, .roughness = 1.0f};
    const asset::AssetRef ground = scene->mesh(asset::make_box({10.0f, 0.1f, 10.0f}), grey);
    const asset::AssetRef cube = scene->mesh(asset::make_box({1.0f, 1.0f, 1.0f}), grey);
    const auto types = make_types();
    world::World world{types};
    const DVec3 origin{1.0e6, 0.0, 1.0e6};
    world.create("Ground")
        .set(world::Transform{.position = origin + DVec3{0.0, -0.1, 0.0}})
        .set(render::MeshRenderer{.mesh = ground});
    world.create("Crate")
        .set(world::Transform{.position = origin + DVec3{0.0, 1.0, 0.0}})
        .set(render::MeshRenderer{.mesh = cube});
    look_at(world, origin + DVec3{2.5, 3.5, 5.0}, origin + DVec3{0.0, 0.5, 1.0});

    const DVec3 corner = origin + DVec3{0.0, 0.0, 1.08};
    const DVec3 open = origin + DVec3{1.8, 0.0, 2.8};
    const auto occluded = scene->render(world);
    const int dark = red_at(occluded, world, corner);
    const int bright = red_at(occluded, world, open);
    INFO("Corner " << dark << ", open " << bright);
    CHECK(r.stats().ambient_occlusion == (scene->rays() ? 2u : 1u));
    CHECK(bright > 60);
    CHECK(dark < bright - 15);

    // Ohne Verdeckung ist die Ecke so hell wie der freie Boden.
    r.ambient_occlusion = false;
    const auto plain = scene->render(world);
    CHECK(r.stats().ambient_occlusion == 0);
    INFO("without: corner " << red_at(plain, world, corner) << ", open "
                            << red_at(plain, world, open));
    CHECK(red_at(plain, world, corner) > red_at(plain, world, open) - 8);
    CHECK(scene->device->validation_errors() == 0);
}

TEST_CASE("Ambient occlusion settles over frames with temporal AA", "[render][gpu][rays]") {
    // TD-85: Mit TAA wandert das Rauschen der Verdeckung über die Bilder, ihr Verlauf glättet es.
    // Bei stiller Kamera ändern sich aufeinanderfolgende Bilder kaum, die Ecke bleibt dunkel.
    const bool without_rays = GENERATE(false, true);
    auto scene = RayScene::create(without_rays);
    if (!scene) {
        SKIP("No usable Vulkan device");
    }
    render::Renderer& r = *scene->renderer;
    r.lighting = {.sky_color = {0.8f, 0.8f, 0.8f}, .ground_color = {0.8f, 0.8f, 0.8f}};
    r.global_illumination = false;
    r.temporal_aa = true;
    r.show_occlusion = true;
    const render::Material grey{.base_color = {0.8f, 0.8f, 0.8f, 1.0f}, .roughness = 1.0f};
    const asset::AssetRef ground = scene->mesh(asset::make_box({10.0f, 0.1f, 10.0f}), grey);
    const asset::AssetRef cube = scene->mesh(asset::make_box({1.0f, 1.0f, 1.0f}), grey);
    const auto types = make_types();
    world::World world{types};
    const DVec3 origin{-2.0e6, 0.0, 3.0e6};
    world.create("Ground")
        .set(world::Transform{.position = origin + DVec3{0.0, -0.1, 0.0}})
        .set(render::MeshRenderer{.mesh = ground});
    world.create("Crate")
        .set(world::Transform{.position = origin + DVec3{0.0, 1.0, 0.0}})
        .set(render::MeshRenderer{.mesh = cube});
    look_at(world, origin + DVec3{2.5, 3.5, 5.0}, origin + DVec3{0.0, 0.5, 1.0});

    std::vector<u8> previous;
    std::vector<u8> last;
    for (int i = 0; i < 12; ++i) {
        previous = std::move(last);
        last = scene->render(world);
    }
    CHECK(r.stats().ambient_occlusion == (scene->rays() ? 2u : 1u));
    // Mittlere Änderung je Pixel zwischen den letzten beiden Bildern (Rotkanal).
    f64 change = 0.0;
    for (usize i = 0; i < last.size(); i += 4) {
        change += std::abs(static_cast<int>(last[i]) - static_cast<int>(previous[i]));
    }
    change /= static_cast<f64>(last.size() / 4);
    const int dark = red_at(last, world, origin + DVec3{0.0, 0.0, 1.08});
    const int open = red_at(last, world, origin + DVec3{1.8, 0.0, 2.8});
    INFO("Change " << change << ", corner " << dark << ", open " << open);
    CHECK(change < 2.0);
    CHECK(open > 150);
    CHECK(dark < open - 10);
    CHECK(scene->device->validation_errors() == 0);
}

TEST_CASE("Light through an opening brightens a closed room indirectly", "[render][gpu][rays]") {
    auto scene = RayScene::create();
    if (!scene) {
        SKIP("No usable Vulkan device");
    }
    if (!scene->rays()) {
        SKIP("The device does not have the raytracing feature");
    }
    render::Renderer& r = *scene->renderer;
    r.ambient_occlusion = false;
    const render::Material grey{.base_color = {0.8f, 0.8f, 0.8f, 1.0f}, .roughness = 1.0f};
    const asset::AssetRef floor = scene->mesh(asset::make_box({3.0f, 0.1f, 3.0f}), grey);
    const asset::AssetRef side = scene->mesh(asset::make_box({0.1f, 1.5f, 2.2f}), grey);
    const asset::AssetRef end = scene->mesh(asset::make_box({2.2f, 1.5f, 0.1f}), grey);
    const asset::AssetRef roof = scene->mesh(asset::make_box({2.2f, 0.1f, 1.6f}), grey);
    const auto types = make_types();
    world::World world{types};
    // Raum innen 4 × 3 × 4 m; das Dach lässt hinten einen Streifen von 1 m offen. Boden und Wände
    // liegen auf ganzen Metern, zwischen den Probes.
    const DVec3 origin{3.0e6, -40.0, -6.0e6};
    const auto place = [&](const char* name, asset::AssetRef mesh, DVec3 at) {
        world.create(name)
            .set(world::Transform{.position = origin + at})
            .set(render::MeshRenderer{.mesh = mesh});
    };
    place("Ground", floor, {0.0, -0.1, 0.0});
    place("West wall", side, {-2.1, 1.5, 0.0});
    place("East wall", side, {2.1, 1.5, 0.0});
    place("North wall", end, {0.0, 1.5, -2.1});
    place("South wall", end, {0.0, 1.5, 2.1});
    place("Roof", roof, {0.0, 3.1, -0.6});
    sun_from_above(world, 8.0f);
    // Die Kamera steht innen an der Nordwand und blickt zur Öffnung.
    look_at(world, origin + DVec3{0.0, 2.0, -1.9}, origin + DVec3{0.0, 0.0, 1.0});

    // Direkt fällt Licht nur auf den Boden unter der Öffnung, nicht auf die senkrechte Südwand
    // dahinter und nicht auf den Boden unter dem Dach.
    const DVec3 sunlit = origin + DVec3{0.0, 0.0, 1.5};
    const DVec3 wall = origin + DVec3{0.0, 1.0, 1.98};
    const DVec3 shaded = origin + DVec3{0.0, 0.0, -0.5};
    r.global_illumination = false;
    const auto direct = scene->render(world);
    const int dark_wall = red_at(direct, world, wall);
    const int dark_floor = red_at(direct, world, shaded);
    INFO("without probes: wall " << dark_wall << ", ground " << dark_floor << ", light "
                                 << red_at(direct, world, sunlit));
    CHECK(red_at(direct, world, sunlit) > 150);
    CHECK(dark_wall < 10);
    CHECK(dark_floor < 10);
    CHECK(r.stats().probes == 0);

    // Mit Probes: Der helle Fleck hellt die Wand auf (ein Sprung) und über Wände und Decke auch
    // den Boden unter dem Dach (zwei Sprünge, wächst über die Bilder; die Probes mischen ruhig,
    // damit sie nicht flackern, und brauchen dafür einige Bilder).
    r.global_illumination = true;
    std::vector<u8> indirect;
    for (int frame = 0; frame < 24; ++frame) {
        indirect = scene->render(world);
    }
    const int lit_wall = red_at(indirect, world, wall);
    const int lit_floor = red_at(indirect, world, shaded);
    INFO("with probes: wall " << lit_wall << ", ground " << lit_floor << ", light "
                              << red_at(indirect, world, sunlit));
    CHECK(r.stats().probes == 12 * 6 * 12);
    CHECK(lit_wall > dark_wall + 25);
    CHECK(lit_floor > dark_floor + 4);
    CHECK(red_at(indirect, world, sunlit) > 150);

    // Prüfansicht: nur das diffuse Umgebungslicht, ohne Grundfarbe.
    r.show_indirect = true;
    const auto only = scene->render(world);
    CHECK(red_at(only, world, wall) > lit_wall);
    CHECK(scene->device->validation_errors() == 0);
}

TEST_CASE("Structures are built over several frames within the budget", "[render][gpu][rays]") {
    auto scene = RayScene::create();
    if (!scene) {
        SKIP("No usable Vulkan device");
    }
    if (!scene->rays()) {
        SKIP("The device does not have the raytracing feature");
    }
    render::Renderer& r = *scene->renderer;
    r.global_illumination = false;
    r.ambient_occlusion = false;
    // Höchstens ein Dreieck je Bild: Jedes Bild baut genau eine BLAS (mindestens eine).
    r.blas_budget = 1;
    const render::Material grey{.base_color = {0.8f, 0.8f, 0.8f, 1.0f}, .roughness = 0.9f};
    const auto types = make_types();
    world::World world{types};
    const DVec3 origin{0.0, 0.0, 0.0};
    for (int i = 0; i < 4; ++i) {
        const f32 half = 0.2f + 0.1f * static_cast<f32>(i);
        world.create("Crate")
            .set(world::Transform{.position = origin + DVec3{-3.0 + 2.0 * i, half, -2.0 * i}})
            .set(render::MeshRenderer{.mesh =
                                          scene->mesh(asset::make_box({half, half, half}), grey)});
    }
    sun_from_above(world);
    look_at(world, origin + DVec3{0.0, 4.0, 6.0}, origin + DVec3{0.0, 0.0, -3.0});

    for (u32 frame = 1; frame <= 4; ++frame) {
        (void)scene->render(world);
        INFO("Image " << frame);
        CHECK(r.stats().blas_builds == 1);
        CHECK(r.stats().blas_pending == 4 - frame);
        CHECK(r.stats().ray_instances == frame);
    }
    (void)scene->render(world);
    CHECK(r.stats().blas_builds == 0);
    CHECK(r.stats().blas_pending == 0);
    CHECK(r.stats().blas_count == 4);
    CHECK(scene->device->validation_errors() == 0);
}
