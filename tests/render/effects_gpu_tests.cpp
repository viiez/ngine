#include <catch2/catch_test_macros.hpp>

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
import ngine.world;
import ngine.render;

// Feuer, Spuren und Kamera (R6.8, ADR 0063) über lavapipe: GPU-Partikel vor und hinter Geometrie,
// dasselbe Feuer auf zwei Renderern, Decals auf Netzen, Lichtmasken eines Spots und die
// Kameraeffekte. Ohne Fehler der Validation Layers.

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

constexpr u32 image_size = 96;

using Image = std::vector<u8>;

std::unique_ptr<render::Renderer> make_renderer(rhi::Device& device) {
    auto renderer = render::Renderer::create(device, rhi::Format::RGBA8Unorm);
    REQUIRE(renderer);
    render::Renderer& r = **renderer;
    // Klein und schnell für lavapipe; festes Bild ohne Verlauf, Bloom und Belichtung.
    r.shadows.resolution = 512;
    r.bloom = false;
    r.auto_exposure = false;
    r.fog = false;
    r.temporal_aa = false;
    r.ambient_occlusion = false;
    r.global_illumination = false;
    r.frame_time = 1.0f / 30.0f;
    return *std::move(renderer);
}

struct EffectScene {
    std::unique_ptr<rhi::Device> device;
    std::unique_ptr<rhi::Texture> target;
    std::unique_ptr<render::Renderer> renderer;
    // Nach dem Renderer, damit die Modelle vor ihm freigegeben werden.
    std::unique_ptr<asset::ResourceManager> resources;
    u32 models = 0;

    static std::optional<EffectScene> create() {
        auto created = rhi::vulkan::create_device(
            {.application_name = "NGine Tests", .enable_validation = true});
        if (!created) {
            if (gpu_required()) {
                FAIL("Kein nutzbares Vulkan-Gerät: " + created.error());
            }
            return std::nullopt;
        }
        EffectScene scene;
        scene.device = *std::move(created);
        auto target = scene.device->create_texture(
            {.extent = {image_size, image_size},
             .format = rhi::Format::RGBA8Unorm,
             .usage = rhi::TextureUsage::RenderTarget | rhi::TextureUsage::TransferSrc});
        REQUIRE(target);
        scene.target = *std::move(target);
        scene.renderer = make_renderer(*scene.device);
        scene.resources = std::make_unique<asset::ResourceManager>();
        scene.renderer->set_resources(scene.resources.get());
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
        const asset::AssetId id = asset::generated_id("test.effects." + std::to_string(++models));
        resources->add(id, render::GpuModel{*renderer, std::move(instance), {}});
        return {.asset = id, .index = 0};
    }

    Image render_with(render::Renderer& with, world::World& world) {
        render::apply_time_of_day(world);
        world::update_transforms(world);
        render::TexturePool pool{*device};
        render::RenderGraph graph;
        const auto output = graph.import_texture("Ziel", *target, rhi::ResourceState::Undefined,
                                                 rhi::ResourceState::TransferSrc);
        with.add_passes(graph, world, output);
        device->execute([&](rhi::CommandList& commands) { graph.execute(commands, pool); });
        return device->read_texture(*target, rhi::ResourceState::TransferSrc);
    }

    Image render(world::World& world) {
        return render_with(*renderer, world);
    }
};

// Pixel, auf das ein Weltpunkt fällt.
std::pair<usize, usize> pixel_of(world::World& world, DVec3 point) {
    const auto camera = render::find_camera(world);
    REQUIRE(camera);
    const Vec4 clip = render::view_projection(*camera, 1.0f) *
                      math::extend(math::to_f32(point - camera->position), 1.0f);
    const f32 size = static_cast<f32>(image_size);
    const auto x = static_cast<usize>((clip.x / clip.w * 0.5f + 0.5f) * size);
    const auto y = static_cast<usize>((0.5f - clip.y / clip.w * 0.5f) * size);
    REQUIRE(x < image_size);
    REQUIRE(y < image_size);
    return {x, y};
}

// Mittelwert eines Kanals (0 rot, 1 grün, 2 blau) in den 3 × 3 Pixeln um den Punkt.
int channel_at(const Image& pixels, world::World& world, DVec3 point, usize channel) {
    const auto [x, y] = pixel_of(world, point);
    int sum = 0;
    int count = 0;
    for (usize py = std::max<usize>(y, 1) - 1; py <= std::min<usize>(y + 1, image_size - 1); ++py) {
        for (usize px = std::max<usize>(x, 1) - 1; px <= std::min<usize>(x + 1, image_size - 1);
             ++px) {
            sum += pixels[(py * image_size + px) * 4 + channel];
            ++count;
        }
    }
    return sum / count;
}

// Mittlere Helligkeit (Rot, Grün, Blau gemittelt) in einem Rechteck.
f64 mean_in(const Image& pixels, usize x0, usize y0, usize x1, usize y1) {
    f64 sum = 0.0;
    usize count = 0;
    for (usize y = y0; y < y1; ++y) {
        for (usize x = x0; x < x1; ++x) {
            const usize i = (y * image_size + x) * 4;
            sum += (pixels[i] + pixels[i + 1] + pixels[i + 2]) / 3.0;
            ++count;
        }
    }
    return count > 0 ? sum / static_cast<f64>(count) : 0.0;
}

// Mittlerer Unterschied des Grünkanals zu den Nachbarn rechts und unten: Maß für Kanten und Korn.
f64 roughness(const Image& pixels, usize x0, usize y0, usize x1, usize y1) {
    f64 sum = 0.0;
    usize count = 0;
    const auto green = [&](usize x, usize y) {
        return static_cast<int>(pixels[(y * image_size + x) * 4 + 1]);
    };
    for (usize y = y0; y < y1; ++y) {
        for (usize x = x0; x < x1; ++x) {
            sum +=
                std::abs(green(x, y) - green(x + 1, y)) + std::abs(green(x, y) - green(x, y + 1));
            count += 2;
        }
    }
    return count > 0 ? sum / static_cast<f64>(count) : 0.0;
}

// Mittleres Quadrat der Unterschiede des Grünkanals zu den Nachbarn rechts und unten: Unschärfe
// verteilt eine Kante auf mehrere Pixel und senkt es (die Summe der Beträge bliebe gleich).
f64 sharpness(const Image& pixels, usize x0, usize y0, usize x1, usize y1) {
    f64 sum = 0.0;
    usize count = 0;
    const auto green = [&](usize x, usize y) {
        return static_cast<f64>(pixels[(y * image_size + x) * 4 + 1]);
    };
    for (usize y = y0; y < y1; ++y) {
        for (usize x = x0; x < x1; ++x) {
            const f64 dx = green(x, y) - green(x + 1, y);
            const f64 dy = green(x, y) - green(x, y + 1);
            sum += dx * dx + dy * dy;
            count += 2;
        }
    }
    return count > 0 ? sum / static_cast<f64>(count) : 0.0;
}

// Mittlere und größte Änderung je Kanal zwischen zwei Bildern.
std::pair<f64, int> difference(const Image& a, const Image& b) {
    f64 sum = 0.0;
    int largest = 0;
    for (usize i = 0; i < a.size() && i < b.size(); ++i) {
        if (i % 4 == 3) {
            continue;
        }
        const int change = std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i]));
        sum += change;
        largest = std::max(largest, change);
    }
    return {sum / static_cast<f64>(a.size() / 4 * 3), largest};
}

world::Entity look_at(world::World& world, DVec3 eye, DVec3 target) {
    const Vec3 forward = math::to_f32(target - eye);
    return world.create("Kamera")
        .set(world::Transform{.position = eye,
                              .rotation = math::look_rotation(forward, {0.0f, 1.0f, 0.0f})})
        .set(render::Camera{.fov_y = math::radians(60.0f)});
}

world::Entity sun_from_above(world::World& world, f32 intensity) {
    return world.create("Sonne")
        .set(world::Transform{
            .rotation = math::look_rotation(math::normalize(Vec3{0.2f, -1.0f, -0.3f}), {0, 0, -1})})
        .set(render::DirectionalLight{.intensity = intensity});
}

// Glühende Partikel ohne Wind und Schwerkraft: bleiben als Kugel um den Emitter.
render::ParticleEmitter glow(f32 rate = 120.0f) {
    return {.shape = render::ParticleShape::Glow,
            .rate = rate,
            .lifetime = 0.5f,
            .lifetime_spread = 0.0f,
            .speed = 0.1f,
            .speed_spread = 0.0f,
            .radius = 0.05f,
            .size_start = 0.5f,
            .size_end = 0.5f,
            .color_start = {1.0f, 0.5f, 0.1f},
            .color_end = {1.0f, 0.5f, 0.1f},
            .fade_in = 0.0f,
            .fade_out = 0.0f,
            .emissive = 4.0f,
            .additive = true,
            .drag = 0.0f,
            .wind = 0.0f,
            .turbulence = 0.0f};
}

} // namespace

TEST_CASE("Particles glow in front of geometry and hide behind it", "[render][gpu][effects]") {
    // Ein Emitter vor dunklem Boden leuchtet; ein zweiter hinter einer Kiste bleibt verdeckt
    // (eigener Tiefentest im Fragment-Shader).
    auto scene = EffectScene::create();
    if (!scene) {
        SKIP("Kein nutzbares Vulkan-Gerät");
    }
    render::Renderer& r = *scene->renderer;
    r.lighting = {.sky_color = {0.05f, 0.05f, 0.05f}, .ground_color = {0.05f, 0.05f, 0.05f}};
    const render::Material dark{.base_color = {0.1f, 0.1f, 0.1f, 1.0f}, .roughness = 1.0f};
    const render::Material grey{.base_color = {0.6f, 0.6f, 0.6f, 1.0f}, .roughness = 1.0f};
    const asset::AssetRef ground = scene->mesh(asset::make_box({6.0f, 0.1f, 6.0f}), dark);
    const asset::AssetRef cube = scene->mesh(asset::make_box({0.3f, 0.3f, 0.3f}), grey);
    const auto types = make_types();
    world::World world{types};
    const DVec3 origin{2.0e6, 0.0, 3.0e6};
    world.create("Boden")
        .set(world::Transform{.position = origin + DVec3{0.0, -0.1, 0.0}})
        .set(render::MeshRenderer{.mesh = ground});
    sun_from_above(world, 1.0f);
    const DVec3 eye = origin + DVec3{0.0, 2.0, 5.0};
    look_at(world, eye, origin + DVec3{0.0, 1.0, 0.0});
    const DVec3 open = origin + DVec3{-1.0, 1.0, 0.0};
    const DVec3 hidden = origin + DVec3{1.5, 1.0, -1.0};
    // Die Kiste steht auf 60 % des Wegs von der Kamera zum zweiten Emitter.
    world.create("Kiste")
        .set(world::Transform{.position = eye + (hidden - eye) * 0.6})
        .set(render::MeshRenderer{.mesh = cube});
    world::Entity first = world.create("Glut").set(world::Transform{.position = open});
    world::Entity second = world.create("Verdeckt").set(world::Transform{.position = hidden});

    const auto frames = [&](int count) {
        Image image;
        for (int i = 0; i < count; ++i) {
            image = scene->render(world);
        }
        return image;
    };
    const Image before = frames(2);
    first.set(glow());
    second.set(glow());
    const Image lit = frames(12);
    CHECK(r.stats().emitters == 2);
    CHECK(r.stats().particle_slots > 0);
    CHECK(r.stats().emitters_skipped == 0);
    const int red_before = channel_at(before, world, open, 0);
    const int red_lit = channel_at(lit, world, open, 0);
    const int box_before = channel_at(before, world, hidden, 1);
    const int box_lit = channel_at(lit, world, hidden, 1);
    INFO("offen: Rot " << red_before << " -> " << red_lit << "; Kiste: Grün " << box_before
                       << " -> " << box_lit);
    CHECK(red_lit > red_before + 60);
    CHECK(std::abs(box_lit - box_before) <= 3);

    // Abgeschaltet: wieder das Bild ohne Partikel, die Emitter geben ihre Plätze frei.
    r.particles = false;
    const Image off = frames(1);
    CHECK(r.stats().emitters == 0);
    CHECK(std::abs(channel_at(off, world, open, 0) - red_before) <= 2);
    // Ein Emitter aus: Seine Partikel leben aus, neue entstehen nicht.
    r.particles = true;
    first.get_mut<render::ParticleEmitter>()->active = false;
    const Image out = frames(30);
    CHECK(std::abs(channel_at(out, world, open, 0) - red_before) <= 2);
    CHECK(scene->device->validation_errors() == 0);
}

TEST_CASE("Two renderers draw the same fire", "[render][gpu][effects]") {
    // REND-21, Replikation: Der Emitter ist eine replizierte Komponente; die GPU erzeugt die
    // Partikel nach der Zeit der Welt. Ein zweiter Renderer, der später dazukommt, zeigt nach
    // einer Lebensdauer dasselbe Feuer.
    auto scene = EffectScene::create();
    if (!scene) {
        SKIP("Kein nutzbares Vulkan-Gerät");
    }
    std::unique_ptr<render::Renderer> late = make_renderer(*scene->device);
    late->set_resources(scene->resources.get());
    for (render::Renderer* r : {scene->renderer.get(), late.get()}) {
        r->lighting = {.sky_color = {0.05f, 0.05f, 0.05f}, .ground_color = {0.05f, 0.05f, 0.05f}};
    }
    const auto types = make_types();
    world::World world{types};
    const DVec3 origin{-1.0e6, 20.0, 5.0e5};
    look_at(world, origin + DVec3{0.0, 1.0, 3.0}, origin + DVec3{0.0, 0.5, 0.0});
    render::ParticleEmitter fire = glow(200.0f);
    fire.lifetime = 0.4f;
    fire.speed = 1.0f;
    fire.spread_angle = 0.6f;
    fire.turbulence = 0.5f;
    fire.size_start = 0.15f;
    fire.size_end = 0.05f;
    world.create("Feuer").set(world::Transform{.position = origin}).set(fire);

    Image first;
    Image second;
    for (int frame = 0; frame < 40; ++frame) {
        const f64 time = 10.0 + frame / 30.0;
        scene->renderer->world_time = time;
        first = scene->render(world);
        if (frame >= 15) {
            late->world_time = time;
            second = scene->render_with(*late, world);
        }
    }
    const auto [mean, largest] = difference(first, second);
    INFO("mittlere Änderung " << mean << ", größte " << largest);
    CHECK(scene->renderer->stats().particle_slots > 0);
    // Gleiche Partikel; nur die Reihenfolge innerhalb eines Tiefenfachs kann sich unterscheiden.
    CHECK(mean < 0.5);
    CHECK(largest <= 8);
    // Das Bild zeigt überhaupt Feuer.
    const Image empty = [&] {
        world.each<render::ParticleEmitter>(
            [](render::ParticleEmitter& emitter) { emitter.active = false; });
        Image image;
        for (int frame = 40; frame < 60; ++frame) {
            scene->renderer->world_time = 10.0 + frame / 30.0;
            image = scene->render(world);
        }
        return image;
    }();
    CHECK(difference(first, empty).first > 1.0);
    late.reset();
    CHECK(scene->device->validation_errors() == 0);
}

TEST_CASE("Decals color boxes and stay inside their box", "[render][gpu][effects]") {
    // REND-22: Blut auf dem Boden und auf einer Kiste; daneben bleibt der Boden unverändert.
    auto scene = EffectScene::create();
    if (!scene) {
        SKIP("Kein nutzbares Vulkan-Gerät");
    }
    render::Renderer& r = *scene->renderer;
    r.lighting = {.sky_color = {0.4f, 0.4f, 0.4f}, .ground_color = {0.4f, 0.4f, 0.4f}};
    const render::Material grey{.base_color = {0.7f, 0.7f, 0.7f, 1.0f}, .roughness = 1.0f};
    const asset::AssetRef ground = scene->mesh(asset::make_box({6.0f, 0.1f, 6.0f}), grey);
    const asset::AssetRef crate = scene->mesh(asset::make_box({0.5f, 0.5f, 0.5f}), grey);
    const auto types = make_types();
    world::World world{types};
    const DVec3 origin{3.0e6, -4.0, -2.0e6};
    world.create("Boden")
        .set(world::Transform{.position = origin + DVec3{0.0, -0.1, 0.0}})
        .set(render::MeshRenderer{.mesh = ground});
    world::Entity box = world.create("Kiste")
                            .set(world::Transform{.position = origin + DVec3{1.2, 0.5, 0.0}})
                            .set(render::MeshRenderer{.mesh = crate});
    sun_from_above(world, 3.0f);
    look_at(world, origin + DVec3{0.0, 4.0, 3.0}, origin);
    const DVec3 pool = origin + DVec3{-1.0, 0.0, 0.0};
    const DVec3 top = origin + DVec3{1.2, 1.0, 0.0};
    const DVec3 beside = origin + DVec3{-1.0, 0.0, 1.6};

    const Image clean = scene->render(world);
    world.create("Blut")
        .set(world::Transform{.position = pool})
        .set(render::Decal{.shape = render::DecalShape::Blood,
                           .size = {1.2f, 0.5f, 1.2f},
                           .color = {0.35f, 0.02f, 0.02f}});
    // Kind der Kiste: wandert mit ihr.
    world.create("Fleck")
        .set(world::Transform{.position = {0.0, 0.5, 0.0}})
        .set_parent(box)
        .set(render::Decal{.shape = render::DecalShape::Blood,
                           .size = {0.8f, 0.4f, 0.8f},
                           .color = {0.35f, 0.02f, 0.02f}});
    const Image stained = scene->render(world);
    CHECK(r.stats().decals == 2);
    INFO("Boden: Grün " << channel_at(clean, world, pool, 1) << " -> "
                        << channel_at(stained, world, pool, 1) << "; Kiste: Grün "
                        << channel_at(clean, world, top, 1) << " -> "
                        << channel_at(stained, world, top, 1));
    CHECK(channel_at(stained, world, pool, 1) < channel_at(clean, world, pool, 1) / 2);
    CHECK(channel_at(stained, world, top, 1) < channel_at(clean, world, top, 1) / 2);
    // Rot bleibt deutlich über Grün: Blut, kein Schatten.
    CHECK(channel_at(stained, world, pool, 0) > channel_at(stained, world, pool, 1) + 10);
    CHECK(std::abs(channel_at(stained, world, beside, 1) - channel_at(clean, world, beside, 1)) <=
          2);

    r.decals = false;
    const Image off = scene->render(world);
    CHECK(r.stats().decals == 0);
    CHECK(difference(off, clean).second <= 2);
    CHECK(scene->device->validation_errors() == 0);
}

TEST_CASE("A spot cookie casts a pattern", "[render][gpu][effects]") {
    // REND-23: Die Taschenlampe mit Muster; ohne Masken (Schalter) wieder ein runder Kegel.
    auto scene = EffectScene::create();
    if (!scene) {
        SKIP("Kein nutzbares Vulkan-Gerät");
    }
    render::Renderer& r = *scene->renderer;
    r.lighting = {.sky_color = {0.01f, 0.01f, 0.01f}, .ground_color = {0.01f, 0.01f, 0.01f}};
    const render::Material grey{.base_color = {0.8f, 0.8f, 0.8f, 1.0f}, .roughness = 1.0f};
    const asset::AssetRef ground = scene->mesh(asset::make_box({6.0f, 0.1f, 6.0f}), grey);
    const auto types = make_types();
    world::World world{types};
    const DVec3 origin{-2.0e6, 3.0, -3.0e6};
    world.create("Boden")
        .set(world::Transform{.position = origin + DVec3{0.0, -0.1, 0.0}})
        .set(render::MeshRenderer{.mesh = ground});
    look_at(world, origin + DVec3{0.0, 5.0, 0.01}, origin);
    world::Entity lamp =
        world.create("Lampe")
            .set(world::Transform{.position = origin + DVec3{0.0, 3.0, 0.0},
                                  .rotation = math::look_rotation({0, -1, 0}, {0, 0, -1})})
            .set(render::SpotLight{.intensity = 30.0f, .range = 8.0f, .outer_angle = 0.6f});

    const Image plain = scene->render(world);
    CHECK(r.stats().masked_lights == 0);
    lamp.get_mut<render::SpotLight>()->cookie = render::LightCookie::Window;
    const Image window = scene->render(world);
    CHECK(r.stats().masked_lights == 1);
    // Das Fensterkreuz wirft Schatten in den Kegel: Kanten im hellen Fleck und weniger Licht.
    const usize low = image_size / 4;
    const usize high = image_size * 3 / 4;
    INFO("Kanten " << roughness(plain, low, low, high, high) << " -> "
                   << roughness(window, low, low, high, high) << "; Helligkeit "
                   << mean_in(plain, low, low, high, high) << " -> "
                   << mean_in(window, low, low, high, high));
    CHECK(roughness(window, low, low, high, high) > roughness(plain, low, low, high, high) + 1.0);
    CHECK(mean_in(window, low, low, high, high) < mean_in(plain, low, low, high, high));

    r.light_masks = false;
    const Image off = scene->render(world);
    CHECK(r.stats().masked_lights == 0);
    CHECK(difference(off, plain).second <= 2);
    CHECK(scene->device->validation_errors() == 0);
}

TEST_CASE("Camera effects blur, darken the corners and add grain", "[render][gpu][effects]") {
    // REND-24: Tiefenschärfe glättet Kanten außerhalb des Fokus, Vignette dunkelt die Ecken,
    // Filmkorn rauscht auf glatter Fläche, Bewegungsunschärfe verwischt bei schneller Drehung.
    auto scene = EffectScene::create();
    if (!scene) {
        SKIP("Kein nutzbares Vulkan-Gerät");
    }
    render::Renderer& r = *scene->renderer;
    r.lighting = {.sky_color = {0.5f, 0.5f, 0.5f}, .ground_color = {0.5f, 0.5f, 0.5f}};
    const render::Material light{.base_color = {0.8f, 0.8f, 0.8f, 1.0f}, .roughness = 1.0f};
    const render::Material dark{.base_color = {0.05f, 0.05f, 0.05f, 1.0f}, .roughness = 1.0f};
    const asset::AssetRef wall = scene->mesh(asset::make_box({4.0f, 4.0f, 0.1f}), light);
    const asset::AssetRef bar = scene->mesh(asset::make_box({0.1f, 4.0f, 0.12f}), dark);
    const auto types = make_types();
    world::World world{types};
    const DVec3 origin{1.0e6, 2.0, 1.0e6};
    world.create("Wand")
        .set(world::Transform{.position = origin})
        .set(render::MeshRenderer{.mesh = wall});
    // Senkrechte Streifen: viele Kanten.
    for (int i = -6; i <= 6; ++i) {
        world.create("Streifen")
            .set(world::Transform{.position = origin + DVec3{0.5 * i, 0.0, 0.0}})
            .set(render::MeshRenderer{.mesh = bar});
    }
    sun_from_above(world, 2.0f);
    world::Entity camera = look_at(world, origin + DVec3{0.0, 0.0, 3.0}, origin);
    camera.set(render::PostProcess{.auto_exposure = false, .bloom_intensity = 0.0f});
    const auto post = [&] { return camera.get_mut<render::PostProcess>(); };

    const usize low = image_size / 4;
    const usize high = image_size * 3 / 4;
    const Image sharp = scene->render(world);
    CHECK_FALSE(r.stats().depth_of_field);

    // Fokus weit hinter der Wand: alles unscharf.
    post()->focus_distance = 50.0f;
    post()->focus_range = 1.0f;
    post()->dof_blur = 0.04f;
    const Image blurred = scene->render(world);
    CHECK(r.stats().depth_of_field);
    // Fokus auf der Wand: scharf wie ohne.
    post()->focus_distance = 3.0f;
    const Image focused = scene->render(world);
    INFO("Kanten: scharf " << sharpness(sharp, low, low, high, high) << ", unscharf "
                           << sharpness(blurred, low, low, high, high) << ", im Fokus "
                           << sharpness(focused, low, low, high, high));
    CHECK(sharpness(blurred, low, low, high, high) < sharpness(sharp, low, low, high, high) * 0.5);
    CHECK(sharpness(focused, low, low, high, high) > sharpness(sharp, low, low, high, high) * 0.9);
    post()->dof_blur = 0.0f;

    // Vignette: Ecken dunkler, Mitte fast gleich.
    post()->vignette = 1.0f;
    const Image vignette = scene->render(world);
    const usize corner = image_size / 8;
    INFO("Ecke " << mean_in(sharp, 0, 0, corner, corner) << " -> "
                 << mean_in(vignette, 0, 0, corner, corner) << ", Mitte "
                 << mean_in(sharp, low, low, high, high) << " -> "
                 << mean_in(vignette, low, low, high, high));
    CHECK(mean_in(vignette, 0, 0, corner, corner) < mean_in(sharp, 0, 0, corner, corner) * 0.8);
    CHECK(mean_in(vignette, 40, 40, 56, 56) > mean_in(sharp, 40, 40, 56, 56) * 0.9);
    post()->vignette = 0.0f;

    // Filmkorn: andere Pixel in jedem Bild.
    post()->film_grain = 1.0f;
    const Image grain_a = scene->render(world);
    const Image grain_b = scene->render(world);
    CHECK(difference(grain_a, grain_b).first > 1.0);
    CHECK(difference(grain_a, sharp).first > 1.0);
    post()->film_grain = 0.0f;
    // Chromatische Aberration: Rot und Blau am Rand gegeneinander verschoben.
    post()->chromatic_aberration = 1.0f;
    const Image fringe = scene->render(world);
    CHECK(difference(fringe, sharp).first > 0.5);
    post()->chromatic_aberration = 0.0f;

    // Bewegungsunschärfe: Die Kamera dreht schnell um die Hochachse.
    post()->motion_blur = 1.0f;
    const auto turn = [&](f32 angle) {
        const Vec3 forward{std::sin(angle), 0.0f, -std::cos(angle)};
        camera.set(world::Transform{.position = origin + DVec3{0.0, 0.0, 3.0},
                                    .rotation = math::look_rotation(forward, {0.0f, 1.0f, 0.0f})});
    };
    turn(0.0f);
    (void)scene->render(world);
    turn(0.08f);
    const Image moving = scene->render(world);
    CHECK(r.stats().motion_blur);
    post()->motion_blur = 0.0f;
    turn(0.0f);
    (void)scene->render(world);
    turn(0.08f);
    const Image still = scene->render(world);
    INFO("Kanten bei Drehung: ohne " << sharpness(still, low, low, high, high) << ", mit "
                                     << sharpness(moving, low, low, high, high));
    CHECK(sharpness(moving, low, low, high, high) < sharpness(still, low, low, high, high) * 0.6);

    // Schalter aus: kein Effekt, auch wenn die Kamera ihn will.
    post()->dof_blur = 0.04f;
    post()->focus_distance = 50.0f;
    r.camera_effects = false;
    (void)scene->render(world);
    CHECK_FALSE(r.stats().depth_of_field);
    CHECK(scene->device->validation_errors() == 0);
}

TEST_CASE("Lens flare mirrors a bright light through the center", "[render][gpu][effects]") {
    // REND-24, Linsenreflexe: Ein helles Licht oben links wirft Geisterbilder auf die Gerade durch
    // die Bildmitte; unten rechts wird der dunkle Hintergrund heller. Nur mit Bloom.
    auto scene = EffectScene::create();
    if (!scene) {
        SKIP("Kein nutzbares Vulkan-Gerät");
    }
    render::Renderer& r = *scene->renderer;
    r.bloom = true;
    r.lighting = {.sky_color = {0.01f, 0.01f, 0.01f}, .ground_color = {0.01f, 0.01f, 0.01f}};
    const render::Material wall_material{.base_color = {0.1f, 0.1f, 0.1f, 1.0f}, .roughness = 1.0f};
    const render::Material lamp_material{.base_color = {1.0f, 1.0f, 1.0f, 1.0f},
                                         .emissive = {60.0f, 55.0f, 45.0f}};
    const asset::AssetRef wall = scene->mesh(asset::make_box({8.0f, 8.0f, 0.1f}), wall_material);
    const asset::AssetRef lamp = scene->mesh(asset::make_box({0.25f, 0.25f, 0.05f}), lamp_material);
    const auto types = make_types();
    world::World world{types};
    const DVec3 origin{-2.0e5, 1.0, 3.0e5};
    world.create("Wand")
        .set(world::Transform{.position = origin})
        .set(render::MeshRenderer{.mesh = wall});
    const DVec3 lamp_at = origin + DVec3{-0.9, 0.7, 0.1};
    world.create("Lampe")
        .set(world::Transform{.position = lamp_at})
        .set(render::MeshRenderer{.mesh = lamp});
    world::Entity camera = look_at(world, origin + DVec3{0.0, 0.0, 3.0}, origin);
    camera.set(render::PostProcess{.auto_exposure = false, .bloom_intensity = 0.04f});
    const auto post = [&] { return camera.get_mut<render::PostProcess>(); };

    const Image plain = scene->render(world);
    CHECK_FALSE(r.stats().lens_flare);
    const auto [lamp_x, lamp_y] = pixel_of(world, lamp_at);
    REQUIRE(lamp_x < image_size / 2);
    REQUIRE(lamp_y < image_size / 2);
    // Um die gespiegelte Stelle unten rechts, wo das erste Geisterbild liegt.
    const usize mirror_x = image_size - 1 - lamp_x;
    const usize mirror_y = image_size - 1 - lamp_y;
    const auto around = [&](const Image& image) {
        return mean_in(image, mirror_x - 4, mirror_y - 4, mirror_x + 5, mirror_y + 5);
    };

    post()->lens_flare = 1.0f;
    const Image flared = scene->render(world);
    CHECK(r.stats().lens_flare);
    CHECK(around(flared) > around(plain) + 4.0);
    // Die Lampe selbst bleibt hell.
    CHECK(mean_in(flared, lamp_x - 1, lamp_y - 1, lamp_x + 2, lamp_y + 2) > 200.0);

    // Ein Feuer direkt vor der Kamera (heller Fleck über ein Drittel des Bilds): Die Reflexe
    // bleiben ein Schleier und überdecken das Bild nicht (Obergrenze über der Schwelle; 60 von 255
    // im sRGB-Bild sind etwa 4 % Helligkeit).
    const asset::AssetRef blaze = scene->mesh(asset::make_box({1.2f, 1.6f, 0.05f}), lamp_material);
    world::Entity big = world.create("Feuer vor der Kamera")
                            .set(world::Transform{.position = origin + DVec3{-0.9, 0.0, 0.2}})
                            .set(render::MeshRenderer{.mesh = blaze});
    post()->lens_flare = 0.0f;
    const Image near_plain = scene->render(world);
    post()->lens_flare = 1.0f;
    const Image near_flared = scene->render(world);
    const f64 veil = mean_in(near_flared, image_size / 2, 0, image_size, image_size) -
                     mean_in(near_plain, image_size / 2, 0, image_size, image_size);
    CHECK(veil > 0.0);
    CHECK(veil < 60.0);
    big.destroy();

    // Ohne Bloom keine Reflexe.
    post()->bloom_intensity = 0.0f;
    const Image no_bloom = scene->render(world);
    CHECK_FALSE(r.stats().lens_flare);
    post()->bloom_intensity = 0.04f;

    // Schalter aus: wie ohne.
    r.camera_effects = false;
    const Image off = scene->render(world);
    CHECK_FALSE(r.stats().lens_flare);
    CHECK(difference(off, plain).second <= 2);
    CHECK(around(no_bloom) <= around(plain) + 1.0);
    CHECK(scene->device->validation_errors() == 0);
}
