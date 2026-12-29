#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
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
import ngine.jobs;
import ngine.voxel;
import ngine.world;
import ngine.terrain;
import ngine.render;
import ngine.scene;

// Ruhiges Bild und Auflösung (R6.7, ADR 0062) über lavapipe: Denoiser gegen Schlieren der
// Verdeckung (TD-90) und Korn im indirekten Licht (TD-89), Hochskalieren mit TAAU und Auswahl,
// dynamische Auflösung und Impostors für ferne Pflanzen. Ohne Fehler der Validation Layers.

using namespace ngine;
using math::DVec3;
using math::Vec3;
using math::Vec4;

namespace {

reflect::TypeRegistry make_types() {
    reflect::TypeRegistry types;
    scene::register_types(types);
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

struct CalmScene {
    std::unique_ptr<rhi::Device> device;
    std::unique_ptr<rhi::Texture> target;
    std::unique_ptr<render::Renderer> renderer;
    // Nach dem Renderer, damit die Modelle vor ihm freigegeben werden.
    std::unique_ptr<asset::ResourceManager> resources;
    u32 models = 0;
    static constexpr u32 size = 96;

    static std::optional<CalmScene> create(bool without_rays = false) {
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
        CalmScene scene;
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
        // Klein und schnell für lavapipe; Bild ohne Bloom und mit fester Belichtung.
        render::Renderer& r = *scene.renderer;
        r.shadows.resolution = 512;
        r.bloom = false;
        r.auto_exposure = false;
        r.fog = false;
        r.frame_time = 1.0f / 60.0f;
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
        const asset::AssetId id = asset::generated_id("test.calm." + std::to_string(++models));
        resources->add(id, render::GpuModel{*renderer, std::move(instance), {}});
        return {.asset = id, .index = 0};
    }

    std::vector<u8> render(world::World& world) {
        scene::apply_time_of_day(world);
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

// Pixel, auf das ein Weltpunkt fällt.
std::pair<usize, usize> pixel_of(world::World& world, DVec3 point) {
    const auto camera = render::find_camera(world);
    REQUIRE(camera);
    const Vec4 clip = render::view_projection(*camera, 1.0f) *
                      math::extend(math::to_f32(point - camera->position), 1.0f);
    const f32 size = static_cast<f32>(CalmScene::size);
    const auto x = static_cast<usize>((clip.x / clip.w * 0.5f + 0.5f) * size);
    const auto y = static_cast<usize>((0.5f - clip.y / clip.w * 0.5f) * size);
    REQUIRE(x < CalmScene::size);
    REQUIRE(y < CalmScene::size);
    return {x, y};
}

// Mittlerer Rotwert der 3 × 3 Pixel um den Punkt (gegen einzelne Ausreißer im Raster).
int red_at(const std::vector<u8>& pixels, world::World& world, DVec3 point) {
    const auto [x, y] = pixel_of(world, point);
    int sum = 0;
    int count = 0;
    for (usize py = std::max<usize>(y, 1) - 1; py <= std::min<usize>(y + 1, CalmScene::size - 1);
         ++py) {
        for (usize px = std::max<usize>(x, 1) - 1;
             px <= std::min<usize>(x + 1, CalmScene::size - 1); ++px) {
            sum += pixels[(py * CalmScene::size + px) * 4];
            ++count;
        }
    }
    return sum / count;
}

// Mittlere Änderung des Rotkanals je Pixel zwischen zwei Bildern.
f64 mean_change(const std::vector<u8>& a, const std::vector<u8>& b) {
    f64 change = 0.0;
    for (usize i = 0; i < a.size() && i < b.size(); i += 4) {
        change += std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i]));
    }
    return change / static_cast<f64>(a.size() / 4);
}

// Mittlerer Unterschied des Rotkanals zu den Nachbarn rechts und unten in einem Rechteck: Maß für
// Korn auf einer glatten Fläche.
f64 roughness(const std::vector<u8>& pixels, usize x0, usize y0, usize x1, usize y1) {
    f64 sum = 0.0;
    usize count = 0;
    const auto red = [&](usize x, usize y) {
        return static_cast<int>(pixels[(y * CalmScene::size + x) * 4]);
    };
    for (usize y = y0; y < y1; ++y) {
        for (usize x = x0; x < x1; ++x) {
            sum += std::abs(red(x, y) - red(x + 1, y)) + std::abs(red(x, y) - red(x, y + 1));
            count += 2;
        }
    }
    return count > 0 ? sum / static_cast<f64>(count) : 0.0;
}

world::Entity look_at(world::World& world, DVec3 eye, DVec3 target) {
    const Vec3 forward = math::to_f32(target - eye);
    return world.create("Camera")
        .set(world::Transform{.position = eye,
                              .rotation = math::look_rotation(forward, {0.0f, 1.0f, 0.0f})})
        .set(scene::Camera{.fov_y = math::radians(60.0f)});
}

world::Entity sun_from_above(world::World& world, f32 intensity = 3.0f) {
    return world.create("Sun")
        .set(world::Transform{.rotation = math::look_rotation({0, -1, 0}, {0, 0, -1})})
        .set(scene::DirectionalLight{.intensity = intensity});
}

} // namespace

TEST_CASE("Occlusion leaves no trail behind a moving box", "[render][gpu][rays]") {
    // TD-90: Eine Kiste fährt über den Boden. Wo sie stand, ist der Boden wenige Bilder später
    // wieder so hell wie frei; an ihrem neuen Platz ist es dunkel. Ohne Denoiser (Weg aus R6.6)
    // bleibt dort ein Abdruck.
    const bool without_rays = GENERATE(false, true);
    auto scene = CalmScene::create(without_rays);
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
    const asset::AssetRef cube = scene->mesh(asset::make_box({0.75f, 0.75f, 0.75f}), grey);
    const auto types = make_types();
    world::World world{types};
    const DVec3 origin{4.0e6, 0.0, -1.0e6};
    world.create("Ground")
        .set(world::Transform{.position = origin + DVec3{0.0, -0.1, 0.0}})
        .set(scene::MeshRenderer{.mesh = ground});
    world::Entity box = world.create("Crate");
    box.set(scene::MeshRenderer{.mesh = cube});
    look_at(world, origin + DVec3{0.0, 4.0, 5.5}, origin + DVec3{0.0, 0.0, 0.5});
    const DVec3 start_corner = origin + DVec3{-1.5, 0.0, 0.83};
    const DVec3 end_corner = origin + DVec3{1.5, 0.0, 0.83};
    const DVec3 open = origin + DVec3{0.0, 0.0, 2.6};

    struct Result {
        int before = 0;
        int open_before = 0;
        // Alte Ecke zehn Bilder nach dem Anfahren: Die Kiste steht 0,6 m daneben.
        int passing = 0;
        int trail = 0;
        int open = 0;
        int now = 0;
    };
    const auto drive = [&](bool denoise) {
        r.denoise = denoise;
        Result result;
        // Erst stehen lassen, bis der Verlauf voll ist (32 Bilder); dann in 20 Bildern 3 m nach
        // rechts und noch zwei Bilder stehen.
        box.set(world::Transform{.position = origin + DVec3{-1.5, 0.75, 0.0}});
        std::vector<u8> image;
        for (int i = 0; i < 40; ++i) {
            image = scene->render(world);
        }
        result.before = red_at(image, world, start_corner);
        result.open_before = red_at(image, world, open);
        for (int i = 1; i <= 20; ++i) {
            box.set(world::Transform{.position = origin + DVec3{-1.5 + 0.15 * i, 0.75, 0.0}});
            image = scene->render(world);
            if (i == 10) {
                result.passing = red_at(image, world, start_corner);
            }
        }
        for (int i = 0; i < 2; ++i) {
            image = scene->render(world);
        }
        result.trail = red_at(image, world, start_corner);
        result.open = red_at(image, world, open);
        result.now = red_at(image, world, end_corner);
        return result;
    };
    const Result raw = drive(false);
    CHECK_FALSE(r.stats().denoised);
    const Result calm = drive(true);
    CHECK(r.stats().denoised);
    INFO("without denoiser: corner before "
         << raw.before << ", open " << raw.open_before << "; while passing " << raw.passing
         << "; old corner after " << raw.trail << ", open " << raw.open << ", new corner "
         << raw.now);
    INFO("with denoiser: corner before "
         << calm.before << ", open " << calm.open_before << "; while passing " << calm.passing
         << "; old corner after " << calm.trail << ", open " << calm.open << ", new corner "
         << calm.now);
    // Die Ecke ist dunkel, solange die Kiste steht, und wird hell, sobald sie weg ist.
    CHECK(calm.before < calm.open_before - 8);
    CHECK(calm.passing > calm.open - 6);
    CHECK(calm.passing >= raw.passing);
    if (scene->rays()) {
        // Per Strahl hielt der Verlauf aus R6.6 den Abdruck deutlich länger.
        CHECK(calm.passing > raw.passing + 8);
    }
    CHECK(calm.trail > calm.open - 4);
    // Am neuen Platz ist es schon nach zwei Bildern dunkel.
    CHECK(calm.now < calm.open - 6);
    CHECK(scene->device->validation_errors() == 0);
}

TEST_CASE("Indirect light is smooth on a flat wall and steady over frames", "[render][gpu][rays]") {
    // TD-89: Die Prüfansicht des indirekten Lichts auf einer glatten Wand flackert mit Denoiser
    // kaum noch von Bild zu Bild und ist mindestens so glatt wie ohne.
    auto scene = CalmScene::create();
    if (!scene) {
        SKIP("No usable Vulkan device");
    }
    if (!scene->rays()) {
        SKIP("The device does not have the raytracing feature");
    }
    render::Renderer& r = *scene->renderer;
    r.lighting = {.sky_color = {0.01f, 0.01f, 0.01f}, .ground_color = {0.01f, 0.01f, 0.01f}};
    r.ambient_occlusion = false;
    r.temporal_aa = true;
    r.show_indirect = true;
    // Wenige Strahlen je Probe: deutliches Korn ohne Denoiser.
    r.gi_rays = 16;
    const render::Material grey{.base_color = {0.8f, 0.8f, 0.8f, 1.0f}, .roughness = 1.0f};
    const asset::AssetRef floor = scene->mesh(asset::make_box({3.0f, 0.1f, 3.0f}), grey);
    const asset::AssetRef wall = scene->mesh(asset::make_box({3.0f, 1.5f, 0.1f}), grey);
    const auto types = make_types();
    world::World world{types};
    const DVec3 origin{-3.0e6, 10.0, 2.0e6};
    world.create("Ground")
        .set(world::Transform{.position = origin + DVec3{0.0, -0.1, 0.0}})
        .set(scene::MeshRenderer{.mesh = floor});
    // Die Wand steht im Schatten ihrer selbst und sieht nur den hellen Boden.
    world.create("Wall")
        .set(world::Transform{.position = origin + DVec3{0.0, 1.5, -1.0}})
        .set(scene::MeshRenderer{.mesh = wall});
    world.create("Sun")
        .set(world::Transform{
            .rotation = math::look_rotation(math::normalize(Vec3{0.0f, -1.0f, -0.6f}), {0, 0, -1})})
        .set(scene::DirectionalLight{.intensity = 6.0f});
    look_at(world, origin + DVec3{0.0, 1.5, 2.8}, origin + DVec3{0.0, 1.3, -1.0});

    const auto measure = [&](bool denoise) {
        r.denoise = denoise;
        // Erst lernen die Probes und füllt sich der Verlauf, dann zählt die Änderung von Bild zu
        // Bild im Mittel über acht Paare (ein einzelnes Paar hängt zu sehr am Zufall der Strahlen).
        std::vector<u8> last;
        for (int i = 0; i < 24; ++i) {
            last = scene->render(world);
        }
        f64 change = 0.0;
        for (int i = 0; i < 8; ++i) {
            std::vector<u8> next = scene->render(world);
            change += mean_change(next, last) / 8.0;
            last = std::move(next);
        }
        // Mitte der Wand im Bild.
        const auto [x0, y0] = pixel_of(world, origin + DVec3{-1.2, 2.4, -0.88});
        const auto [x1, y1] = pixel_of(world, origin + DVec3{1.2, 0.6, -0.88});
        return std::pair{roughness(last, x0, y0, x1, y1), change};
    };
    const auto [raw_rough, raw_change] = measure(false);
    CHECK_FALSE(r.stats().denoised);
    const auto [calm_rough, calm_change] = measure(true);
    CHECK(r.stats().denoised);
    INFO("without denoiser: grain " << raw_rough << ", change " << raw_change);
    INFO("with denoiser: grain " << calm_rough << ", change " << calm_change);
    // Ohne Denoiser flackert das Licht der Probes von Bild zu Bild, mit kaum noch; glatt bleibt
    // die Wand dabei mindestens so wie ohne.
    CHECK(raw_change > 0.5);
    CHECK(calm_change < raw_change / 3.0);
    CHECK(calm_rough <= raw_rough + 0.05);
    CHECK(scene->device->validation_errors() == 0);
}

TEST_CASE("Upscaled frames fill the target and picking still hits", "[render][gpu]") {
    auto scene = CalmScene::create();
    if (!scene) {
        SKIP("No usable Vulkan device");
    }
    render::Renderer& r = *scene->renderer;
    r.temporal_aa = true;
    r.lighting = {.sky_color = {0.4f, 0.4f, 0.4f}, .ground_color = {0.4f, 0.4f, 0.4f}};
    const render::Material grey{.base_color = {0.8f, 0.8f, 0.8f, 1.0f}, .roughness = 1.0f};
    const render::Material red{.base_color = {0.9f, 0.1f, 0.1f, 1.0f}, .roughness = 1.0f};
    const asset::AssetRef ground = scene->mesh(asset::make_box({10.0f, 0.1f, 10.0f}), grey);
    const asset::AssetRef cube = scene->mesh(asset::make_box({0.5f, 0.5f, 0.5f}), red);
    const auto types = make_types();
    world::World world{types};
    const DVec3 origin{0.0, 0.0, 0.0};
    world.create("Ground")
        .set(world::Transform{.position = origin + DVec3{0.0, -0.1, 0.0}})
        .set(scene::MeshRenderer{.mesh = ground});
    const world::Entity box = world.create("Crate")
                                  .set(world::Transform{.position = origin + DVec3{0.0, 0.5, 0.0}})
                                  .set(scene::MeshRenderer{.mesh = cube});
    sun_from_above(world);
    look_at(world, origin + DVec3{0.0, 2.5, 4.0}, origin + DVec3{0.0, 0.3, 0.0});

    std::vector<u8> full;
    for (int i = 0; i < 8; ++i) {
        full = scene->render(world);
    }
    CHECK(r.stats().scene_width == CalmScene::size);
    CHECK(r.stats().resolution_scale == 1.0f);

    r.resolution_scale = 0.5f;
    std::vector<u8> half;
    for (int i = 0; i < 40; ++i) {
        half = scene->render(world);
    }
    CHECK(r.stats().scene_width == CalmScene::size / 2);
    CHECK(r.stats().scene_height == CalmScene::size / 2);
    CHECK(r.stats().resolution_scale == 0.5f);
    // Das ganze Ziel ist gefüllt, nah am Bild in voller Größe.
    usize empty = 0;
    for (usize i = 0; i < half.size(); i += 4) {
        empty += half[i] == 0 && half[i + 1] == 0 && half[i + 2] == 0 ? 1 : 0;
    }
    const f64 difference = mean_change(half, full);
    INFO("empty " << empty << ", difference " << difference);
    CHECK(empty == 0);
    CHECK(difference < 12.0);
    // Die Kiste bleibt rot, der Boden grau.
    const auto [bx, by] = pixel_of(world, origin + DVec3{0.0, 1.0, 0.0});
    const usize box_pixel = (by * CalmScene::size + bx) * 4;
    CHECK(half[box_pixel] > half[box_pixel + 1] + 40);

    // Auswahl in Pixeln des Ziels trifft trotz kleinerer Szene die Kiste.
    std::optional<render::PickResult> picked;
    r.request_pick(static_cast<u32>(bx), static_cast<u32>(by));
    for (u32 frame = 0; frame < scene->device->frames_in_flight() + 1 && !picked; ++frame) {
        (void)scene->render(world);
        picked = r.take_pick(world);
    }
    REQUIRE(picked);
    CHECK(picked->x == bx);
    CHECK(picked->entity == box.id());
    CHECK(scene->device->validation_errors() == 0);
}

TEST_CASE("Dynamic resolution follows the GPU time", "[render][gpu]") {
    auto scene = CalmScene::create(true);
    if (!scene) {
        SKIP("No usable Vulkan device");
    }
    render::Renderer& r = *scene->renderer;
    r.temporal_aa = true;
    const render::Material grey{.base_color = {0.8f, 0.8f, 0.8f, 1.0f}, .roughness = 1.0f};
    const asset::AssetRef ground = scene->mesh(asset::make_box({10.0f, 0.1f, 10.0f}), grey);
    const auto types = make_types();
    world::World world{types};
    world.create("Ground")
        .set(world::Transform{.position = {0.0, -0.1, 0.0}})
        .set(scene::MeshRenderer{.mesh = ground});
    sun_from_above(world);
    look_at(world, {0.0, 2.5, 4.0}, {0.0, 0.0, 0.0});

    r.dynamic_resolution = true;
    r.gpu_target_ms = 16.6f;
    r.min_resolution_scale = 0.5f;
    // Ohne Messung bleibt die volle Größe.
    (void)scene->render(world);
    CHECK(r.stats().resolution_scale == 1.0f);
    // Viel zu langsam: kleiner, bis zur Untergrenze.
    for (int i = 0; i < 2 + 2 * static_cast<int>(render::DynamicResolution::cooldown); ++i) {
        r.gpu_time = 60.0f * r.stats().resolution_scale * r.stats().resolution_scale;
        (void)scene->render(world);
    }
    CHECK(r.stats().resolution_scale < 1.0f);
    CHECK(r.stats().resolution_scale >= 0.5f);
    CHECK(r.stats().scene_width < CalmScene::size);
    // Ohne TAA rechnet die Szene immer in voller Größe.
    r.temporal_aa = false;
    (void)scene->render(world);
    CHECK(r.stats().resolution_scale == 1.0f);
    CHECK(r.stats().scene_width == CalmScene::size);
    CHECK(scene->device->validation_errors() == 0);
}

TEST_CASE("Far trees and bushes are drawn as impostors", "[render][gpu]") {
    // Die Atlanten entstehen in Jobs der Ressourcen (vor der Szene angelegt, damit sie den
    // Renderer überleben).
    jobs::JobSystem jobs{{.worker_count = 2}};
    asset::ResourceManager resources{nullptr, &jobs};
    auto scene = CalmScene::create();
    if (!scene) {
        SKIP("No usable Vulkan device");
    }
    render::Renderer& r = *scene->renderer;
    r.set_resources(&resources);
    r.temporal_aa = false;
    const auto types = make_types();
    world::World world{types};
    // Ebenes Gras mit lichtem Wald aus der eingebauten Tabelle, ohne Gras: Zwischen den Pflanzen
    // ist Boden zu sehen.
    terrain::VegetationTable table = terrain::standard_vegetation();
    for (terrain::VegetationKind& kind : table.kinds) {
        kind.density = 0.3f;
        kind.cluster = 0.0f;
        kind.materials |= 1u << voxel::sand;
    }
    table.grass.materials = 0;
    world.create("Terrain")
        .set(terrain::Terrain{.size_x = 4,
                              .size_y = 1,
                              .size_z = 4,
                              .shape = terrain::TerrainShape::Flat,
                              .ground = 4.0f})
        .set(terrain::Vegetation{});
    (void)terrain::update_terrains(world, jobs, {.vegetation = &table});
    (void)scene::create_sky(world, scene::TimeOfDay{.hours = 13.0},
                            scene::Atmosphere{.fog = false});
    world.create("Camera")
        .set(world::Transform{
            .position = {0.0, 30.0, 40.0},
            .rotation = math::look_rotation(math::normalize(Vec3{0.0f, -0.6f, -1.0f}), {0, 1, 0})})
        .set(scene::Camera{.fov_y = math::radians(60.0f)});

    // Ohne Pflanzen: nur Boden und Himmel.
    r.vegetation = false;
    const auto bare = scene->render(world);
    r.vegetation = true;
    // Bedeckt: Pixel, die sich vom Bild ohne Pflanzen deutlich unterscheiden.
    const auto covered = [&](const std::vector<u8>& image) {
        usize count = 0;
        for (usize i = 0; i < image.size(); i += 4) {
            int d = 0;
            for (usize c = 0; c < 3; ++c) {
                d = std::max(
                    d, std::abs(static_cast<int>(image[i + c]) - static_cast<int>(bare[i + c])));
            }
            count += d > 24 ? 1 : 0;
        }
        return count;
    };

    // Ohne Impostors backt der Renderer auch keine Atlanten (das kostet je Art bis 100 ms).
    r.impostors = false;
    std::vector<u8> meshes;
    for (int i = 0; i < 2; ++i) {
        meshes = scene->render(world);
    }
    const u32 all = r.stats().plants;
    REQUIRE(all > 10);
    CHECK(r.stats().impostor_plants == 0);
    CHECK(r.stats().impostor_atlases == 0);
    CHECK(r.stats().impostor_baking == 0);

    // Ab 30 m Impostors. Die Atlanten entstehen im Hintergrund: Bis sie fertig und hochgeladen
    // sind, bleiben die Pflanzen Netze, danach weniger Netze, die übrigen als Impostors, etwa
    // dieselbe Fläche.
    r.impostors = true;
    r.impostor_distance = 30.0f;
    std::vector<u8> mixed = scene->render(world);
    CHECK(r.stats().impostor_baking > 0);
    CHECK(r.stats().impostor_plants == 0);
    CHECK(r.stats().plants == all);
    for (int i = 0; i < 600 && (r.stats().impostor_baking > 0 || r.stats().impostor_atlases == 0);
         ++i) {
        mixed = scene->render(world);
    }
    REQUIRE(r.stats().impostor_baking == 0);
    // Drei Arten mit eingebauter Form, deren Weite über 30 m reicht.
    CHECK(r.stats().impostor_atlases == 3);
    mixed = scene->render(world);
    const render::RenderStats& stats = r.stats();
    INFO("Meshes " << stats.plants << " of " << all << ", Impostors " << stats.impostor_plants
                   << " on " << stats.impostor_chunks << " Chunks");
    CHECK(stats.impostor_plants > 0);
    CHECK(stats.impostor_chunks > 0);
    CHECK(stats.plants < all);
    const usize with_meshes = covered(meshes);
    const usize with_impostors = covered(mixed);
    INFO("Area with meshes " << with_meshes << ", with impostors " << with_impostors);
    CHECK(with_meshes > 100);
    CHECK(with_impostors * 10 > with_meshes * 6);
    CHECK(with_impostors * 10 < with_meshes * 14);
    CHECK(scene->device->validation_errors() == 0);
}
