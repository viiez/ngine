#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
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

// Himmel, Tag-Nacht und Nebel (R6.4) über lavapipe: Der Himmel ist mittags blau und nachts dunkel
// mit Sternen, Nebel verschluckt Fernes und macht den Kegel einer Taschenlampe sichtbar, ein
// geschwenkter Kegel zieht keine Schlieren, die Stufe Niedrig rechnet mit gröberem Gitter. Jeweils
// mit und ohne Mesh Shader und ohne Fehler der Validation Layers.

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

struct SkyScene {
    std::unique_ptr<rhi::Device> device;
    std::unique_ptr<rhi::Texture> target;
    std::unique_ptr<render::Renderer> renderer;
    std::unique_ptr<asset::ResourceManager> resources;
    u32 models = 0;
    static constexpr u32 size = 64;

    static std::optional<SkyScene> create(bool baseline) {
        auto created = rhi::vulkan::create_device({.application_name = "NGine Tests",
                                                   .enable_validation = true,
                                                   .disabled_features = {.mesh_shader = baseline}});
        if (!created) {
            if (gpu_required()) {
                FAIL("Kein nutzbares Vulkan-Gerät: " + created.error());
            }
            return std::nullopt;
        }
        SkyScene scene;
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
        // Ruhiges Bild ohne Verlauf; kleines Gitter, damit lavapipe schnell bleibt.
        scene.renderer->shadows.resolution = 512;
        scene.renderer->temporal_aa = false;
        scene.renderer->bloom = false;
        scene.renderer->auto_exposure = false;
        scene.renderer->fog_cells = {32, 32, 32};
        scene.renderer->fog_temporal = false;
        return scene;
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
        const asset::AssetId id = asset::generated_id("sky.mesh." + std::to_string(++models));
        resources->add(id, render::GpuModel{*renderer, std::move(instance), {}});
        return {.asset = id, .index = 0};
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

struct Rgb {
    f32 r = 0.0f;
    f32 g = 0.0f;
    f32 b = 0.0f;
    [[nodiscard]] f32 sum() const noexcept {
        return r + g + b;
    }
};

// Mittlere Farbe eines Rechtecks [x0, x1) × [y0, y1) im Bild.
Rgb average(const std::vector<u8>& pixels, u32 x0, u32 y0, u32 x1, u32 y1) {
    Rgb sum;
    for (u32 y = y0; y < y1; ++y) {
        for (u32 x = x0; x < x1; ++x) {
            const usize i = (static_cast<usize>(y) * SkyScene::size + x) * 4;
            sum.r += pixels[i];
            sum.g += pixels[i + 1];
            sum.b += pixels[i + 2];
        }
    }
    const auto n = static_cast<f32>((x1 - x0) * (y1 - y0));
    return {sum.r / n, sum.g / n, sum.b / n};
}

// Pixel, die deutlich heller sind als jeder ihrer acht Nachbarn (Sterne, keine Kanten).
u32 count_points(const std::vector<u8>& pixels) {
    const auto at = [&](u32 x, u32 y) {
        const usize i = (static_cast<usize>(y) * SkyScene::size + x) * 4;
        return static_cast<f32>(pixels[i]) + static_cast<f32>(pixels[i + 1]) +
               static_cast<f32>(pixels[i + 2]);
    };
    u32 count = 0;
    for (u32 y = 1; y + 1 < SkyScene::size; ++y) {
        for (u32 x = 1; x + 1 < SkyScene::size; ++x) {
            f32 around = 0.0f;
            for (u32 dy = 0; dy < 3; ++dy) {
                for (u32 dx = 0; dx < 3; ++dx) {
                    if (dx != 1 || dy != 1) {
                        around = std::max(around, at(x + dx - 1, y + dy - 1));
                    }
                }
            }
            if (at(x, y) > around + 15.0f) {
                ++count;
            }
        }
    }
    return count;
}

world::Entity camera_at(world::World& world, DVec3 eye, Vec3 forward) {
    return world.create("Kamera")
        .set(world::Transform{.position = eye,
                              .rotation = math::look_rotation(forward, {0.0f, 1.0f, 0.0f})})
        .set(render::Camera{.fov_y = math::radians(60.0f)});
}

} // namespace

TEST_CASE("Sky is blue by day and dark at night", "[render][gpu][sky]") {
    const bool baseline = GENERATE(false, true);
    auto scene = SkyScene::create(baseline);
    if (!scene) {
        SKIP("Kein nutzbares Vulkan-Gerät");
    }
    const auto types = make_types();
    world::World world{types};
    // Ohne Nebel: nur Luft. Blick nach Norden, leicht nach oben (die Sonne steht im Süden).
    render::create_sky(world, render::TimeOfDay{.hours = 12.0}, render::Atmosphere{.fog = false});
    camera_at(world, {0.0, 2.0, 0.0}, math::normalize(Vec3{0.0f, 0.3f, -1.0f}));

    const auto day = scene->render(world);
    const Rgb up = average(day, 0, 0, SkyScene::size, SkyScene::size / 4);
    INFO("Mittags oben: " << up.r << " " << up.g << " " << up.b);
    CHECK(up.b > up.r * 1.3f);
    CHECK(up.b > 60.0f);
    CHECK(count_points(day) == 0);
    CHECK(scene->renderer->stats().sky);
    CHECK(scene->renderer->stats().sky_tables);
    CHECK(scene->renderer->stats().fog_cells == 0);
    // Die Tabellen rechnet er nur neu, wenn sich die Luft ändert.
    (void)scene->render(world);
    CHECK_FALSE(scene->renderer->stats().sky_tables);

    // Abends ist der Himmel am Horizont im Westen rötlicher als mittags.
    REQUIRE(render::set_time_of_day(world, 20.6));
    world.each<world::Transform, const render::Camera>(
        [](world::Transform& transform, const render::Camera&) {
            transform.rotation =
                math::look_rotation(math::normalize(Vec3{-1.0f, 0.05f, 0.0f}), {0, 1, 0});
        });
    const auto dusk = scene->render(world);
    const Rgb west = average(dusk, 0, SkyScene::size / 2 - 8, SkyScene::size, SkyScene::size / 2);
    INFO("Abends im Westen: " << west.r << " " << west.g << " " << west.b);
    CHECK(west.r / std::max(west.b, 1.0f) > up.r / std::max(up.b, 1.0f));

    // Nachts bleibt alles dunkel (Mond, Sterne, Mindestlicht), aber Sterne stehen am Himmel,
    // auch wenn der Mond scheint.
    REQUIRE(render::set_time_of_day(world, 0.5));
    const auto night = scene->render(world);
    const Rgb dark = average(night, 0, 0, SkyScene::size, SkyScene::size);
    const u32 stars = count_points(night);
    INFO("Nachts: " << dark.r << " " << dark.g << " " << dark.b << ", Sterne " << stars);
    CHECK(dark.sum() < 60.0f);
    CHECK(dark.sum() < up.sum() * 0.25f);
    CHECK(stars > 5);

    // Abgeschaltet: Himmel als Farbe wie vor R6.4.
    scene->renderer->sky = false;
    (void)scene->render(world);
    CHECK_FALSE(scene->renderer->stats().sky);
    CHECK(scene->device->validation_errors() == 0);
}

TEST_CASE("Fog swallows distant ground and shows a flashlight cone", "[render][gpu][sky]") {
    const bool baseline = GENERATE(false, true);
    auto scene = SkyScene::create(baseline);
    if (!scene) {
        SKIP("Kein nutzbares Vulkan-Gerät");
    }
    const asset::AssetRef ground =
        scene->mesh(asset::make_box({400.0f, 0.1f, 400.0f}),
                    {.base_color = {0.1f, 0.3f, 0.1f, 1.0f}, .roughness = 0.9f});
    const auto types = make_types();
    world::World world{types};
    const DVec3 origin{2.0e6, 0.0, -3.0e6};
    world.create("Boden")
        .set(world::Transform{.position = origin + DVec3{0.0, -0.1, 0.0}})
        .set(render::MeshRenderer{.mesh = ground});
    // Dichter Nebel bis 10 m über dem Boden, ohne Schwaden.
    world::Entity sky = render::create_sky(world, render::TimeOfDay{.hours = 12.0},
                                           render::Atmosphere{.fog_density = 0.03f,
                                                              .fog_height = 10.0f,
                                                              .morning_fog = 0.0f,
                                                              .fog_noise = 0.0f,
                                                              .fog_distance = 150.0f});
    // Blick flach über den Boden: unten nah, zur Mitte hin fern.
    camera_at(world, origin + DVec3{0.0, 2.0, 0.0}, math::normalize(Vec3{0.0f, -0.12f, -1.0f}));

    const auto foggy = scene->render(world);
    CHECK(scene->renderer->stats().fog_cells == 32u * 32u * 32u);
    scene->renderer->fog = false;
    const auto clear = scene->render(world);
    CHECK(scene->renderer->stats().fog_cells == 0);
    scene->renderer->fog = true;
    // Fern (knapp unter der Bildmitte): Mit Nebel heller und grauer, das Grün geht unter.
    const u32 s = SkyScene::size;
    const Rgb far_fog = average(foggy, 0, s / 2 + 2, s, s / 2 + 6);
    const Rgb far_clear = average(clear, 0, s / 2 + 2, s, s / 2 + 6);
    INFO("Fern mit Nebel " << far_fog.r << " " << far_fog.g << " " << far_fog.b << ", ohne "
                           << far_clear.r << " " << far_clear.g << " " << far_clear.b);
    CHECK(far_fog.r > far_clear.r + 10.0f);
    CHECK(far_fog.g - far_fog.r < far_clear.g - far_clear.r);

    // Nachts mit Taschenlampe: Ohne Boden im Bild leuchtet der Kegel nur im Nebel.
    world.each<world::Transform, const render::Camera>(
        [&](world::Transform& transform, const render::Camera&) {
            transform.rotation = math::look_rotation({0.0f, 0.0f, -1.0f}, {0, 1, 0});
            transform.position = origin + DVec3{0.0, 3.0, 0.0};
        });
    REQUIRE(render::set_time_of_day(world, 0.5));
    world.create("Taschenlampe")
        .set(world::Transform{
            .position = origin + DVec3{0.0, 3.0, 0.0},
            .rotation = math::look_rotation(math::normalize(Vec3{0.0f, 0.15f, -1.0f}), {0, 1, 0})})
        .set(render::SpotLight{
            .intensity = 200.0f, .range = 40.0f, .inner_angle = 0.15f, .outer_angle = 0.25f});
    // Boden weit unter den Blick legen: Nur Luft im Bild.
    render::Atmosphere atmosphere = *sky.get<render::Atmosphere>();
    atmosphere.fog_height = 20.0f;
    sky.set(atmosphere);
    const auto cone = scene->render(world);
    scene->renderer->fog_local_lights = false;
    const auto no_cone = scene->render(world);
    scene->renderer->fog_local_lights = true;
    // Im Kegel (etwas über der Bildmitte) gegen außerhalb (Ecke oben links).
    const Rgb inside = average(cone, s / 2 - 4, s / 2 - 10, s / 2 + 4, s / 2 - 2);
    const Rgb outside = average(cone, 0, 0, 8, 8);
    const Rgb inside_without = average(no_cone, s / 2 - 4, s / 2 - 10, s / 2 + 4, s / 2 - 2);
    INFO("Kegel " << inside.sum() << ", daneben " << outside.sum() << ", ohne Lichter im Nebel "
                  << inside_without.sum());
    CHECK(inside.sum() > outside.sum() + 30.0f);
    CHECK(inside.sum() > inside_without.sum() + 30.0f);
    CHECK(scene->device->validation_errors() == 0);
}

TEST_CASE("Fog history drops the light of a moved flashlight at once", "[render][gpu][sky]") {
    auto scene = SkyScene::create(false);
    if (!scene) {
        SKIP("Kein nutzbares Vulkan-Gerät");
    }
    const auto types = make_types();
    world::World world{types};
    // Nachts in dichtem Nebel ohne Schwaden, kein Boden im Bild.
    render::create_sky(world, render::TimeOfDay{.hours = 0.5},
                       render::Atmosphere{.fog_density = 0.03f,
                                          .fog_height = 20.0f,
                                          .morning_fog = 0.0f,
                                          .fog_noise = 0.0f,
                                          .fog_distance = 150.0f});
    camera_at(world, {0.0, 3.0, 0.0}, {0.0f, 0.0f, -1.0f});
    const auto aim = [](f32 x) {
        return math::look_rotation(math::normalize(Vec3{x, 0.1f, -1.0f}), {0.0f, 1.0f, 0.0f});
    };
    world::Entity flashlight =
        world.create("Taschenlampe")
            .set(world::Transform{.position = {0.0, 3.0, 0.0}, .rotation = aim(-0.3f)})
            .set(render::SpotLight{
                .intensity = 200.0f, .range = 40.0f, .inner_angle = 0.15f, .outer_angle = 0.25f});

    // Einige Bilder lang nach links leuchten, damit der Verlauf den Kegel kennt.
    scene->renderer->fog_temporal = true;
    std::vector<u8> before;
    for (u32 frame = 0; frame < 6; ++frame) {
        before = scene->render(world);
    }
    // Nach rechts schwenken: Links darf im nächsten Bild nichts nachleuchten, rechts ist der
    // Kegel sofort da.
    flashlight.set(world::Transform{.position = {0.0, 3.0, 0.0}, .rotation = aim(0.3f)});
    const auto after = scene->render(world);
    scene->renderer->fog_temporal = false;
    const auto reference = scene->render(world);
    const u32 s = SkyScene::size;
    const Rgb left_before = average(before, 4, 20, 26, 32);
    const Rgb left_after = average(after, 4, 20, 26, 32);
    const Rgb left_reference = average(reference, 4, 20, 26, 32);
    const Rgb right_after = average(after, s - 26, 20, s - 4, 32);
    const Rgb right_reference = average(reference, s - 26, 20, s - 4, 32);
    INFO("Links vorher " << left_before.sum() << ", danach " << left_after.sum()
                         << ", ohne Verlauf " << left_reference.sum() << "; rechts danach "
                         << right_after.sum() << ", ohne Verlauf " << right_reference.sum());
    CHECK(left_before.sum() > left_reference.sum() + 30.0f);
    CHECK(left_after.sum() < left_reference.sum() + 6.0f);
    CHECK(right_after.sum() > right_reference.sum() * 0.95f);
    CHECK(scene->device->validation_errors() == 0);
}

TEST_CASE("Fog runs with a coarser grid on low quality and keeps its history",
          "[render][gpu][sky]") {
    auto scene = SkyScene::create(false);
    if (!scene) {
        SKIP("Kein nutzbares Vulkan-Gerät");
    }
    const auto types = make_types();
    world::World world{types};
    render::create_sky(world, render::TimeOfDay{.hours = 6.5});
    camera_at(world, {0.0, 2.0, 0.0}, {0.0f, 0.0f, -1.0f});

    scene->renderer->apply_settings(render::quality_settings(render::Quality::Low));
    const render::RenderSettings low = render::quality_settings(render::Quality::Low);
    // Mit Verlauf über mehrere Bilder (die Kamera bewegt sich etwas).
    scene->renderer->fog_temporal = true;
    for (u32 frame = 0; frame < 3; ++frame) {
        world.each<world::Transform, const render::Camera>(
            [&](world::Transform& transform, const render::Camera&) {
                transform.position.x += 0.3;
            });
        (void)scene->render(world);
    }
    CHECK(scene->renderer->stats().fog_cells == low.fog_x * low.fog_y * low.fog_z);
    scene->renderer->apply_settings(render::quality_settings(render::Quality::High));
    (void)scene->render(world);
    CHECK(scene->renderer->stats().fog_cells == 160u * 90u * 64u);
    CHECK(scene->device->validation_errors() == 0);
}
