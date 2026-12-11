#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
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

// Bildaufbau auf der GPU (R6.2) über lavapipe: Bewegungsvektoren bewegter Meshes und der Kamera
// auf beiden Zeichenpfaden, TAA an Kanten, Bloom, automatische Belichtung und Farbkorrektur.

using namespace ngine;

namespace {

constexpr u32 size = 64;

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

reflect::TypeRegistry make_types() {
    reflect::TypeRegistry types;
    world::register_types(types);
    render::register_types(types);
    return types;
}

struct Rgb {
    int r = 0;
    int g = 0;
    int b = 0;
};

// Gerät, Ziel, Renderer und eine Welt mit Kamera; Netze kommen als erzeugte Modelle dazu.
class Scene {
public:
    static std::unique_ptr<Scene> create(bool baseline) {
        auto device = rhi::vulkan::create_device({.application_name = "NGine Tests",
                                                  .enable_validation = true,
                                                  .disabled_features = {.mesh_shader = baseline}});
        if (!device) {
            if (gpu_required()) {
                FAIL("Kein nutzbares Vulkan-Gerät: " + device.error());
            }
            return nullptr;
        }
        auto scene = std::make_unique<Scene>(*std::move(device));
        auto target = scene->device->create_texture(
            {.extent = {size, size},
             .format = rhi::Format::RGBA8Unorm,
             .usage = rhi::TextureUsage::RenderTarget | rhi::TextureUsage::TransferSrc});
        REQUIRE(target);
        scene->target = *std::move(target);
        auto renderer = render::Renderer::create(*scene->device, rhi::Format::RGBA8Unorm);
        REQUIRE(renderer);
        scene->renderer = *std::move(renderer);
        scene->renderer->set_resources(&scene->resources);
        scene->renderer->shadows.resolution = 256;
        // Feste Zeit je Bild: Die Belichtung passt sich in jedem Lauf gleich an.
        scene->renderer->frame_time = 1.0f / 60.0f;
        return scene;
    }

    explicit Scene(std::unique_ptr<rhi::Device> created)
        : device{std::move(created)}, types{make_types()}, world{types} {}

    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    // Netz als erzeugtes Modell, auf das ein MeshRenderer verweisen kann.
    asset::AssetRef add_mesh(const asset::Primitive& primitive, const render::Material& material,
                             std::string_view name) {
        const u32 index = renderer->materials().add(material);
        const std::vector<render::SubmeshData> submeshes{
            {.vertices = primitive.vertices, .indices = primitive.indices, .material = index}};
        const auto mesh = renderer->meshes().add(submeshes);
        REQUIRE(mesh);
        const asset::AssetId id = asset::generated_id(name);
        render::ModelInstance instance;
        instance.meshes.push_back(*mesh);
        resources.add(id, render::GpuModel{*renderer, std::move(instance), {}});
        return {.asset = id, .index = 0};
    }

    // Kamera bei z = distance, blickt entlang -z auf den Ursprung.
    world::Entity add_camera(f64 distance, std::optional<render::PostProcess> post) {
        world::Entity camera = world.create("Kamera");
        camera.set(world::Transform{.position = {0.0, 0.0, distance}})
            .set(render::Camera{.fov_y = math::radians(45.0f)});
        if (post) {
            camera.set(*post);
        }
        return camera;
    }

    world::Entity add_sun(f32 intensity) {
        // Von vorn rechts oben, damit die Vorderseiten hell sind.
        world::Entity sun = world.create("Sonne");
        sun.set(world::Transform{.rotation = math::look_rotation(
                                     math::normalize(math::Vec3{-0.3f, -0.4f, -1.0f}), {0, 1, 0})})
            .set(render::DirectionalLight{.intensity = intensity, .cast_shadows = false});
        return sun;
    }

    // Ein Frame; liefert die Pixel des Ziels.
    std::vector<u8> draw() {
        world::update_transforms(world);
        render::RenderGraph graph;
        const auto output = graph.import_texture("Ziel", *target, rhi::ResourceState::Undefined,
                                                 rhi::ResourceState::TransferSrc);
        renderer->add_passes(graph, world, output);
        device->execute([&](rhi::CommandList& commands) { graph.execute(commands, pool); });
        pool.end_frame();
        return device->read_texture(*target, rhi::ResourceState::TransferSrc);
    }

    // In dieser Reihenfolge zerstört rückwärts: Modelle geben ihre Netze im Renderer frei.
    std::unique_ptr<rhi::Device> device;
    std::unique_ptr<rhi::Texture> target;
    std::unique_ptr<render::Renderer> renderer;
    reflect::TypeRegistry types;
    world::World world;
    asset::ResourceManager resources;
    render::TexturePool pool{*device};
};

Rgb pixel(const std::vector<u8>& pixels, u32 x, u32 y) {
    const usize i = (usize{y} * size + x) * 4;
    return {pixels[i], pixels[i + 1], pixels[i + 2]};
}

// Mittlere Helligkeit (Rot + Grün + Blau) / 3 in einem Quadrat um (x, y).
f32 brightness(const std::vector<u8>& pixels, u32 x, u32 y, u32 radius = 1) {
    f32 sum = 0.0f;
    u32 count = 0;
    for (u32 py = y - radius; py <= y + radius; ++py) {
        for (u32 px = x - radius; px <= x + radius; ++px) {
            const Rgb c = pixel(pixels, px, py);
            sum += static_cast<f32>(c.r + c.g + c.b) / 3.0f;
            ++count;
        }
    }
    return sum / static_cast<f32>(count);
}

// Pixel je Meter in der Ebene z = 0 bei Kamera auf z = distance mit 45° Öffnung.
f32 pixels_per_meter(f32 distance) {
    return static_cast<f32>(size) / (2.0f * distance * std::tan(math::radians(22.5f)));
}

} // namespace

TEST_CASE("Motion vectors follow moving meshes and the camera", "[render][gpu]") {
    const bool baseline = GENERATE(false, true);
    INFO("Rückfallpfad " << baseline);
    auto scene = Scene::create(baseline);
    if (!scene) {
        SKIP("Kein nutzbares Vulkan-Gerät");
    }
    render::Renderer& r = *scene->renderer;
    const asset::AssetRef box =
        scene->add_mesh(asset::make_box({0.6f, 0.6f, 0.6f}), {.roughness = 0.8f}, "test.kiste");
    world::Entity entity = scene->world.create("Kiste");
    entity.set(world::Transform{}).set(render::MeshRenderer{.mesh = box});
    world::Entity camera = scene->add_camera(4.0, std::nullopt);
    scene->add_sun(3.0f);
    // TAA bleibt an: Ihr Versatz unter einem Pixel darf nicht in die Bewegung eingehen.
    r.show_motion = true;
    const f32 step = 0.2f;
    // Bewegung in Pixeln, wie sie das Bild zeigt: 0,5 still, ±16 Pixel bis 0 bzw. 1.
    const auto expected = [](f32 pixels_moved) {
        return static_cast<int>(std::lround((0.5f + pixels_moved / 32.0f) * 255.0f));
    };
    // Vorderseite der Kiste 3,4 m vor der Kamera.
    const int moved = expected(step * pixels_per_meter(3.4f));

    // Erster Frame: kein letzter Frame, also keine Bewegung.
    auto first = scene->draw();
    CHECK(std::abs(pixel(first, 32, 32).r - 128) <= 1);
    CHECK(std::abs(pixel(first, 32, 32).g - 128) <= 1);

    // Die Kiste rückt nach rechts.
    entity.set(world::Transform{.position = {step, 0.0, 0.0}});
    const auto moving = scene->draw();
    const Rgb center = pixel(moving, 34, 32);
    INFO("Kiste bewegt: " << center.r << ", " << center.g << " erwartet " << moved);
    CHECK(std::abs(center.r - moved) <= 3);
    CHECK(std::abs(center.g - 128) <= 2);
    // Der Himmel steht still (seine Bewegung folgt in der TAA aus den Matrizen).
    CHECK(std::abs(pixel(moving, 2, 2).r - 128) <= 1);

    // Die Kiste bleibt stehen, die Kamera rückt nach links: Die Kiste wandert im Bild nach rechts.
    scene->draw();
    camera.set(world::Transform{.position = {-step, 0.0, 4.0}});
    const auto panning = scene->draw();
    const Rgb panned = pixel(panning, 36, 32);
    INFO("Kamera bewegt: " << panned.r << ", " << panned.g << " erwartet " << moved);
    CHECK(std::abs(panned.r - moved) <= 3);
    CHECK(std::abs(panned.g - 128) <= 2);

    // Steht alles still, ist die Bewegung wieder 0.
    const auto still = scene->draw();
    CHECK(std::abs(pixel(still, 36, 32).r - 128) <= 1);
    CHECK(scene->device->validation_errors() == 0);
}

TEST_CASE("TAA smooths a diagonal edge without flicker", "[render][gpu]") {
    auto scene = Scene::create(false);
    if (!scene) {
        SKIP("Kein nutzbares Vulkan-Gerät");
    }
    render::Renderer& r = *scene->renderer;
    // Dunkler Himmel, heller Quader, um 30° gedreht: schräge Kanten.
    r.lighting = {.sky_color = {0.0f, 0.0f, 0.0f}, .ground_color = {0.0f, 0.0f, 0.0f}};
    const asset::AssetRef box = scene->add_mesh(
        asset::make_box({0.8f, 0.8f, 0.1f}),
        {.base_color = {0.0f, 0.0f, 0.0f, 1.0f}, .emissive = {0.8f, 0.8f, 0.8f}}, "test.platte");
    scene->world.create("Platte")
        .set(world::Transform{.rotation = math::angle_axis(math::radians(30.0f), {0, 0, 1})})
        .set(render::MeshRenderer{.mesh = box});
    scene->add_camera(4.0, std::nullopt);

    // Anteil der Pixel zwischen Himmel und Fläche: aliasierte Kanten haben kaum welche.
    const auto partial = [](const std::vector<u8>& pixels) {
        usize count = 0;
        for (u32 y = 0; y < size; ++y) {
            for (u32 x = 0; x < size; ++x) {
                const int v = pixel(pixels, x, y).r;
                count += v > 30 && v < 200 ? 1 : 0;
            }
        }
        return count;
    };

    r.temporal_aa = false;
    const auto aliased = scene->draw();
    const auto aliased_again = scene->draw();
    // Ohne TAA kein Versatz: jeder Frame gleich.
    CHECK(aliased == aliased_again);

    r.temporal_aa = true;
    std::vector<u8> previous;
    std::vector<u8> smooth;
    for (int frame = 0; frame < 24; ++frame) {
        previous = std::move(smooth);
        smooth = scene->draw();
    }
    INFO("Zwischenwerte ohne TAA " << partial(aliased) << ", mit TAA " << partial(smooth));
    CHECK(partial(smooth) > partial(aliased) * 2);
    // Kein Flackern: Von Frame zu Frame ändert sich ein Kantenpixel nur wenig.
    int largest = 0;
    for (usize i = 0; i < smooth.size(); ++i) {
        largest = std::max(largest,
                           std::abs(static_cast<int>(smooth[i]) - static_cast<int>(previous[i])));
    }
    INFO("Größte Änderung zwischen zwei Frames " << largest);
    CHECK(largest <= 48);
    // Die Fläche bleibt so hell wie ohne TAA.
    CHECK(std::abs(brightness(smooth, 32, 32, 2) - brightness(aliased, 32, 32, 2)) < 4.0f);
    CHECK(scene->device->validation_errors() == 0);
}

TEST_CASE("Bloom spreads light around an emissive sphere", "[render][gpu]") {
    auto scene = Scene::create(false);
    if (!scene) {
        SKIP("Kein nutzbares Vulkan-Gerät");
    }
    render::Renderer& r = *scene->renderer;
    r.lighting = {.sky_color = {0.0f, 0.0f, 0.0f}, .ground_color = {0.0f, 0.0f, 0.0f}};
    const asset::AssetRef sphere = scene->add_mesh(
        asset::make_sphere(0.15f, 16, 8),
        {.base_color = {0.0f, 0.0f, 0.0f, 1.0f}, .emissive = {40.0f, 30.0f, 10.0f}}, "test.licht");
    scene->world.create("Leuchtkugel")
        .set(world::Transform{})
        .set(render::MeshRenderer{.mesh = sphere});
    scene->add_camera(4.0, render::PostProcess{.auto_exposure = false, .bloom_intensity = 0.1f});

    r.bloom = false;
    const auto plain = scene->draw();
    r.bloom = true;
    const auto glowing = scene->draw();
    // Mitte hell in beiden; daneben (8 Pixel weiter) nur mit Bloom ein Schein.
    CHECK(brightness(plain, 32, 32) > 200.0f);
    const f32 dark = brightness(plain, 40, 32);
    const f32 glow = brightness(glowing, 40, 32);
    INFO("Neben der Kugel ohne Bloom " << dark << ", mit Bloom " << glow);
    CHECK(dark < 5.0f);
    CHECK(glow > dark + 10.0f);
    // Der Schein nimmt nach außen ab.
    CHECK(brightness(glowing, 48, 32) < glow);
    CHECK(scene->device->validation_errors() == 0);
}

TEST_CASE("Auto exposure lights a pit but keeps the night dark", "[render][gpu]") {
    auto scene = Scene::create(false);
    if (!scene) {
        SKIP("Kein nutzbares Vulkan-Gerät");
    }
    render::Renderer& r = *scene->renderer;
    r.temporal_aa = false;
    r.lighting = {.sky_color = {0.01f, 0.01f, 0.01f}, .ground_color = {0.01f, 0.01f, 0.01f}};
    const asset::AssetRef wall =
        scene->add_mesh(asset::make_box({3.0f, 3.0f, 0.1f}), {.roughness = 1.0f}, "test.wand");
    scene->world.create("Wand").set(world::Transform{}).set(render::MeshRenderer{.mesh = wall});
    world::Entity camera = scene->add_camera(4.0, render::PostProcess{.auto_exposure = false});
    world::Entity sun = scene->add_sun(0.05f);

    // Ohne automatische Belichtung bleibt die schwach beleuchtete Wand dunkel.
    const f32 fixed = brightness(scene->draw(), 32, 32, 3);
    // Mit ihr wird es heller, höchstens um +2 EV (Faktor 4 vor dem Tone Mapping).
    camera.get_mut<render::PostProcess>()->auto_exposure = true;
    const f32 adapted = brightness(scene->draw(), 32, 32, 3);
    INFO("Wand fest " << fixed << ", angepasst " << adapted);
    CHECK(adapted > fixed * 1.5f);
    // Mit einer Grenze von 0 EV (Nacht) bleibt sie so dunkel wie ohne.
    camera.get_mut<render::PostProcess>()->exposure_max = 0.0f;
    // Große Schritte (höchstens 0,25 s je Frame zählen), damit sie sich schnell anpasst.
    r.frame_time = 0.25f;
    for (int frame = 0; frame < 20; ++frame) {
        scene->draw();
    }
    const f32 night = brightness(scene->draw(), 32, 32, 3);
    INFO("Nacht " << night);
    CHECK(night <= fixed + 2.0f);

    // Helle Sonne: Die Belichtung sinkt, Schritt für Schritt (Zeitkonstante).
    camera.get_mut<render::PostProcess>()->exposure_max = 2.0f;
    r.frame_time = 0.1f;
    for (int frame = 0; frame < 30; ++frame) {
        scene->draw();
    }
    const f32 dark_adapted = brightness(scene->draw(), 32, 32, 3);
    sun.get_mut<render::DirectionalLight>()->intensity = 3.0f;
    const f32 dazzled = brightness(scene->draw(), 32, 32, 3);
    for (int frame = 0; frame < 40; ++frame) {
        scene->draw();
    }
    const f32 settled = brightness(scene->draw(), 32, 32, 3);
    INFO("Dunkel angepasst " << dark_adapted << ", geblendet " << dazzled << ", eingewöhnt "
                             << settled);
    CHECK(dazzled > dark_adapted);
    CHECK(settled < dazzled - 5.0f);
    CHECK(scene->device->validation_errors() == 0);
}

TEST_CASE("Color grading of the camera desaturates the image", "[render][gpu]") {
    auto scene = Scene::create(false);
    if (!scene) {
        SKIP("Kein nutzbares Vulkan-Gerät");
    }
    render::Renderer& r = *scene->renderer;
    r.temporal_aa = false;
    const asset::AssetRef sphere = scene->add_mesh(
        asset::make_sphere(1.0f, 32, 16), {.base_color = {0.8f, 0.1f, 0.1f, 1.0f}}, "test.kugel");
    scene->world.create("Kugel").set(world::Transform{}).set(render::MeshRenderer{.mesh = sphere});
    world::Entity camera = scene->add_camera(
        4.0, render::PostProcess{.auto_exposure = false, .bloom_intensity = 0.0f});
    scene->add_sun(3.0f);

    const Rgb red = pixel(scene->draw(), 32, 32);
    INFO("Ohne Korrektur " << red.r << ", " << red.g << ", " << red.b);
    CHECK(red.r > red.g + 60);
    camera.get_mut<render::PostProcess>()->saturation = 0.0f;
    const Rgb gray = pixel(scene->draw(), 32, 32);
    INFO("Grau " << gray.r << ", " << gray.g << ", " << gray.b);
    CHECK(std::abs(gray.r - gray.g) <= 3);
    CHECK(std::abs(gray.g - gray.b) <= 3);
    CHECK(gray.r > 20);
    CHECK(scene->device->validation_errors() == 0);
}
