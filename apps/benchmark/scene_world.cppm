module;

#include <cmath>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>

// Welt einer Benchmark-Szene (R7.2): aus der Beschreibung geladen (scene::load_scene()), mit
// eigener Kamera, Terrain, Eingriffen und Renderer. Terrain, Himmel und Wind stehen in den Daten
// der Szene, nicht im Code.
export module benchmark.scene_world;

import ngine.asset;
import ngine.core;
import ngine.jobs;
import ngine.math;
import ngine.reflect;
import ngine.render;
import ngine.rhi;
import ngine.serialize;
import ngine.voxel;
import ngine.world;
import ngine.terrain;
import ngine.scene;
import app.game_world;
import app.playground;
import app.model_scene;
import benchmark.path;
import benchmark.scene;

namespace benchmark {

using namespace ngine;
using math::DVec3;
using math::Vec3;

export class SceneWorld {
    // Nur create() legt Szenen an (Passkey statt privatem Konstruktor, damit make_unique geht).
    class Key {
        friend class SceneWorld;
        Key() = default;
    };

public:
    explicit SceneWorld(Key /*key*/) {}
    SceneWorld(const SceneWorld&) = delete;
    SceneWorld& operator=(const SceneWorld&) = delete;
    SceneWorld(SceneWorld&&) = delete;
    SceneWorld& operator=(SceneWorld&&) = delete;
    ~SceneWorld() {
        release_gpu();
    }

    // Lädt die Welt der Szene und legt die Kamera an. Die Szene darf keine eigene Kamera haben
    // (der Renderer nähme sonst die erste).
    [[nodiscard]] static std::expected<std::unique_ptr<SceneWorld>, std::string>
    create(const SceneDesc& desc) {
        auto scene = std::make_unique<SceneWorld>(Key{});
        if (auto loaded = scene::load_scene(scene->world_, json::write(desc.world)); !loaded) {
            return std::unexpected("World of the scene: " + loaded.error());
        }
        bool camera = false;
        scene->world_.each<scene::Camera>([&](scene::Camera&) { camera = true; });
        if (camera) {
            return std::unexpected(
                "World of the scene: contains a camera; the benchmark sets its own");
        }
        scene->world_.each<terrain::Terrain>([&](world::Entity entity, terrain::Terrain& terrain) {
            if (!scene->terrain_) {
                scene->terrain_ = entity;
                scene->generator_.emplace(terrain::generator_desc(terrain));
                if (const auto* transform = entity.get<world::Transform>()) {
                    scene->terrain_origin_ = transform->position;
                }
            }
        });
        scene->camera_ = scene->world_.create("Benchmark camera");
        scene->camera_.set(world::Transform{})
            .set(scene::Camera{.near_plane = 0.2f})
            .set(scene::PostProcess{})
            .set(terrain::TerrainObserver{});
        return scene;
    }

    // Höhe des Bodens in Metern an der Stelle (x, z) der Welt nach den 2D-Regeln des Generators
    // (ohne Höhlen und Überhänge); 0 ohne Terrain.
    [[nodiscard]] f64 ground(f64 x, f64 z) const {
        if (!generator_) {
            return 0.0;
        }
        const auto vx = static_cast<i64>(std::round((x - terrain_origin_.x) / voxel::voxel_size));
        const auto vz = static_cast<i64>(std::round((z - terrain_origin_.z) / voxel::voxel_size));
        return terrain_origin_.y + generator_->height(vx, vz) * voxel::voxel_size;
    }

    void set_camera(const CameraPose& pose) {
        const Vec3 forward = math::to_f32(pose.target - pose.eye);
        camera_.set(world::Transform{.position = pose.eye,
                                     .rotation = math::look_rotation(forward, Vec3{0, 1, 0})});
    }

    // Terrain für die Kamera nachladen und meshen; mit wait, bis es zu ihr passt (feste
    // Zeitbasis). Liefert die Zahl der neuen Netze.
    usize update_terrain(bool wait) {
        static_cast<void>(world::update_transforms(world_));
        return terrain::update_terrains(world_, jobs_, {.wait = wait, .vegetation = &vegetation_});
    }

    // Ob das Terrain seit dem letzten update_terrain() zur Kamera passt und nichts mehr lädt.
    [[nodiscard]] bool terrain_ready() const {
        const auto* state = terrain_ ? terrain_.get<terrain::TerrainState>() : nullptr;
        return state == nullptr || !state->data || !state->data->streamer ||
               state->data->streamer->idle();
    }

    // Wie weit das gezeigte Terrain hinter der Kamera zurückliegt, in Metern (seit dem letzten
    // update_terrain(), voxel::StreamStats::lag).
    [[nodiscard]] f64 terrain_lag() const {
        const auto* state = terrain_ ? terrain_.get<terrain::TerrainState>() : nullptr;
        return state != nullptr && state->data && state->data->streamer
                   ? state->data->streamer->stats().lag * voxel::voxel_size
                   : 0.0;
    }
    // Pflanzenarten statt terrain::standard_vegetation(), ab dem nächsten update_terrain().
    void set_vegetation(terrain::VegetationTable table) {
        vegetation_ = std::move(table);
    }

    // Ein erzeugtes Modell hochladen und unter id anmelden. Erst nach create_gpu().
    Result<void> add_model(asset::AssetId id, const asset::Model& model) {
        auto uploaded = render::upload_model(*renderer_, model);
        if (!uploaded) {
            return std::unexpected(uploaded.error());
        }
        static_cast<void>(resources_->add(id, *std::move(uploaded)));
        return {};
    }

    // Eingriffe ins Terrain (Mitte und Radius in Metern). Erst nach dem ersten update_terrain().
    void apply_edits(std::span<const SphereEdit> edits) {
        if (!terrain_) {
            return;
        }
        for (const SphereEdit& edit : edits) {
            const auto radius = static_cast<f32>(edit.radius / voxel::voxel_size);
            static_cast<void>(terrain::edit_terrain(
                terrain_, {.mode = edit.mode == EditMode::Remove ? voxel::BrushMode::Remove
                                                                 : voxel::BrushMode::Add,
                           .center = math::to_f32(terrain::terrain_voxels(terrain_, edit.center)),
                           .radius = radius,
                           .material = edit.material,
                           .strength = 1.0f}));
        }
    }

    // Renderer mit den Einstellungen und Ressourcen aus dem Asset-Ordner (database darf fehlen:
    // Terrain dann nur in Farben), gekocht aus cache, wenn dort Aktuelles liegt.
    Result<void> create_gpu(rhi::Device& device, rhi::Format color_format,
                            const asset::AssetDatabase* database, const asset::AssetCache* cache,
                            const render::RenderSettings& settings) {
        auto renderer = render::Renderer::create(device, color_format);
        if (!renderer) {
            return std::unexpected(renderer.error());
        }
        renderer_ = *std::move(renderer);
        renderer_->apply_settings(settings);
        resources_ = std::make_unique<asset::ResourceManager>(database, &jobs_);
        render::register_loaders(*resources_, *renderer_,
                                 {.cache = cache, .cook = {}, .cook_image = {}});
        renderer_->set_resources(resources_.get());
        renderer_->set_terrain_materials(app::terrain_materials(database));
        return {};
    }

    void release_gpu() {
        // Texturen geben ihren Platz im Renderer frei, also vor ihm.
        if (renderer_) {
            renderer_->set_resources(nullptr);
        }
        resources_.reset();
        renderer_.reset();
    }

    // Wartet, bis alle angefragten Texturen gelesen sind.
    void wait_for_assets() {
        if (resources_) {
            resources_->wait();
        }
    }

    // Pässe des Renderers in target; time ist die Zeit der Szene (Wind, Flackern), damit jeder
    // Lauf dasselbe zeigt.
    void add_passes(render::RenderGraph& graph, render::TextureHandle target, f64 time) {
        scene::apply_time_of_day(world_);
        static_cast<void>(world::update_transforms(world_));
        resources_->update();
        renderer_->world_time = time;
        renderer_->add_passes(graph, world_, target);
    }

    [[nodiscard]] render::Renderer& renderer() noexcept {
        return *renderer_;
    }
    [[nodiscard]] world::World& world() noexcept {
        return world_;
    }
    [[nodiscard]] jobs::JobSystem& jobs() noexcept {
        return jobs_;
    }
    // Erst nach create_gpu().
    [[nodiscard]] asset::ResourceManager& resources() noexcept {
        return *resources_;
    }
    // Leer in einer Szene ohne Terrain.
    [[nodiscard]] world::Entity terrain() const noexcept {
        return terrain_;
    }

private:
    reflect::TypeRegistry types_{app::make_game_types(app::sandbox_content())};
    world::World world_{types_};
    jobs::JobSystem jobs_;
    world::Entity terrain_;
    world::Entity camera_;
    terrain::VegetationTable vegetation_ = terrain::standard_vegetation();
    std::optional<voxel::Generator> generator_;
    DVec3 terrain_origin_;
    std::unique_ptr<render::Renderer> renderer_;
    std::unique_ptr<asset::ResourceManager> resources_;
};

} // namespace benchmark
