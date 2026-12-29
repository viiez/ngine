module;

#include <algorithm>
#include <array>
#include <cmath>
#include <expected>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// Lasten der Stresstests (R7.2) in der Welt einer Szene, zu den Beschreibungen in
// benchmark.stress. Eine neue Art braucht eine Klasse hier und einen Fall in make_workload();
// Läufe und Bericht kennen nur die Schnittstelle Workload.
export module benchmark.workload;

import ngine.animation;
import ngine.asset;
import ngine.core;
import ngine.math;
import ngine.physics;
import ngine.render;
import ngine.scene;
import ngine.voxel;
import ngine.world;
import ngine.terrain;
import app.playground;
import benchmark.path;
import benchmark.scene;
import benchmark.scene_world;
import benchmark.stress;

namespace benchmark {

using namespace ngine;
using math::DVec3;
using math::Vec3;

// Die Last eines Stresstests. Hält Verweise in die Szene und muss vor ihr verschwinden.
export class Workload {
public:
    Workload() = default;
    Workload(const Workload&) = delete;
    Workload& operator=(const Workload&) = delete;
    Workload(Workload&&) = delete;
    Workload& operator=(Workload&&) = delete;
    virtual ~Workload() = default;

    // Stellt load auf und setzt alles auf den Anfang eines Laufs; nicht gemessen. Danach muss das
    // Terrain neu zur Kamera passen (SceneWorld::update_terrain(true)).
    virtual void begin_run(f64 load) = 0;
    // Ein Frame, der die Szene um dt Sekunden weiterbringt (0 beim Einschwingen), nach
    // SceneWorld::update_terrain() wie in der Spielwelt.
    virtual void update(f64 /*dt*/) {}
    // Stelle auf dem Flug zur Zeit time des Laufs.
    [[nodiscard]] virtual f64 path_time(f64 time) const {
        return time;
    }
    // Was von der Last im letzten Frame ankam (reached_unit()).
    [[nodiscard]] virtual f64 reached(const render::RenderStats& stats) const = 0;
};

namespace {

// Entities auf einem Raster am Boden um eine Mitte.
class Grid {
public:
    Grid(SceneWorld& scene, DVec3 center, f64 spacing)
        : scene_{&scene}, center_{center}, spacing_{spacing} {}

    [[nodiscard]] SceneWorld& scene() const noexcept {
        return *scene_;
    }
    [[nodiscard]] usize size() const noexcept {
        return entities_.size();
    }

    // Ersetzt alle Entities durch count neue: make(Welt, Index, Fußpunkt) legt je eine an.
    // per_layer Plätze liegen am Boden, die nächsten im Abstand des Rasters darüber.
    template <typename F>
    void place(u32 count, u32 per_layer, const F& make) {
        for (world::Entity& entity : entities_) {
            entity.destroy();
        }
        entities_.clear();
        entities_.reserve(count);
        for (u32 i = 0; i < count; ++i) {
            const u32 layer = i / per_layer;
            DVec3 position = center_ + grid_offset(i % per_layer, per_layer, spacing_);
            position.y =
                scene_->ground(position.x, position.z) + static_cast<f64>(layer) * spacing_;
            entities_.push_back(make(scene_->world(), i, position));
        }
    }

private:
    SceneWorld* scene_;
    DVec3 center_;
    f64 spacing_;
    std::vector<world::Entity> entities_;
};

u32 count_of(f64 load) {
    return static_cast<u32>(std::lround(load));
}

// Verschiedene Werte von 0 bis unter 1 je Index, damit Figuren und Lichter nicht gleich sind.
f32 variation(u32 index) {
    return static_cast<f32>(index % 17) / 17.0f;
}

// Stehende Kisten und Kugeln im Wechsel mit Schatten, jede eine eigene Entity.
class Objects final : public Workload {
public:
    explicit Objects(Grid grid) : grid_{std::move(grid)} {}

    void begin_run(f64 load) override {
        const u32 count = count_of(load);
        if (count == grid_.size()) {
            return;
        }
        grid_.place(count, count, [](world::World& world, u32 index, DVec3 foot) {
            const bool box = index % 2 == 0;
            const f32 scale = box ? 0.6f : 1.0f;
            const auto mesh = box ? app::playground_box : app::playground_ball;
            return world.create()
                .set(world::Transform{.position = foot + DVec3{0.0, 0.3, 0.0},
                                      .scale = {scale, scale, scale}})
                .set(scene::MeshRenderer{.mesh = app::playground_ref(mesh)});
        });
    }
    [[nodiscard]] f64 reached(const render::RenderStats& stats) const override {
        return stats.draws - stats.terrain_chunks;
    }

private:
    Grid grid_;
};

// Farbige Punktlichter ohne Schatten, 1,5 m über dem Boden. Die Reichweite ist das Doppelte des
// Abstands: Jeder Fleck am Boden liegt in rund zwölf Lichtern, bei jeder Stufe gleich vielen.
class Lights final : public Workload {
public:
    Lights(Grid grid, f64 spacing)
        : grid_{std::move(grid)}, range_{static_cast<f32>(spacing * 2.0)} {}

    void begin_run(f64 load) override {
        const u32 count = count_of(load);
        if (count == grid_.size()) {
            return;
        }
        grid_.place(count, count, [this](world::World& world, u32 index, DVec3 foot) {
            const f32 mix = variation(index);
            return world.create()
                .set(world::Transform{.position = foot + DVec3{0.0, 1.5, 0.0}})
                .set(scene::PointLight{.color = {1.0f, 0.4f + 0.6f * mix, 1.0f - 0.8f * mix},
                                       .intensity = 6.0f,
                                       .range = range_});
        });
    }
    [[nodiscard]] f64 reached(const render::RenderStats& stats) const override {
        return stats.lights;
    }

private:
    Grid grid_;
    f32 range_;
};

// Kisten und Kugeln, die in zehn Lagen auf den Boden fallen, mit Physik wie in der Spielwelt. In
// der Mitte steht ein Beobachter wie sonst ein Spieler: Nur feine Chunks haben Formen.
class Bodies final : public Workload {
public:
    Bodies(Grid grid, DVec3 center)
        : grid_{std::move(grid)}, simulation_{grid_.scene().world(), grid_.scene().jobs()},
          physics_{grid_.scene().world(), grid_.scene().jobs()} {
        // Jeder Lauf rechnet dieselben Schritte, egal wie schnell die Formen des Bodens kommen.
        physics_.set_wait_for_terrain(true);
        physics::add_to(simulation_, physics_);
        grid_.scene()
            .world()
            .create()
            .set(world::Transform{.position = center})
            .set(terrain::TerrainObserver{});
    }

    void begin_run(f64 load) override {
        const u32 count = count_of(load);
        constexpr u32 layers = 10;
        constexpr f64 drop_height = 4.0;
        grid_.place(count, count / layers + 1, [](world::World& world, u32 index, DVec3 foot) {
            const DVec3 position = foot + DVec3{0.0, drop_height, 0.0};
            return index % 2 == 0 ? app::add_box(world, position)
                                  : app::add_ball(world, position, {});
        });
        simulation_.reset_clock();
        // Körper und Formen des Bodens entstehen hier, nicht im ersten gemessenen Schritt.
        static_cast<void>(grid_.scene().update_terrain(true));
        physics_.sync();
    }
    void update(f64 dt) override {
        static_cast<void>(simulation_.advance(dt));
    }
    [[nodiscard]] f64 reached(const render::RenderStats& /*stats*/) const override {
        return physics_.stats().active_bodies;
    }

private:
    Grid grid_;
    world::Simulation simulation_;
    physics::PhysicsWorld physics_;
};

// Die Puppe der Spielfigur mit Zustandsautomat, zwischen Stehen, Gehen und Laufen gemischt.
class Figures final : public Workload {
public:
    Figures(Grid grid, asset::AssetId model, asset::AssetId graph)
        : grid_{std::move(grid)}, model_{model}, graph_{graph},
          animation_{grid_.scene().resources(), &grid_.scene().jobs()} {
        grid_.scene().renderer().set_animation(&animation_);
    }
    Figures(const Figures&) = delete;
    Figures& operator=(const Figures&) = delete;
    Figures(Figures&&) = delete;
    Figures& operator=(Figures&&) = delete;
    ~Figures() override {
        grid_.scene().renderer().set_animation(nullptr);
    }

    void begin_run(f64 load) override {
        const u32 count = count_of(load);
        if (count == grid_.size()) {
            return;
        }
        grid_.place(count, count, [this](world::World& world, u32 index, DVec3 foot) {
            const f32 phase = variation(index);
            world::Entity figure = world.create();
            figure.set(world::Transform{.position = foot})
                .set(scene::MeshRenderer{.mesh = {.asset = model_, .index = 0}})
                .set(animation::Animator{.graph = graph_, .speed = 0.8f + 0.4f * phase});
            animation_.set_float(figure.id(), "Speed", 7.0f * phase);
            animation_.set_bool(figure.id(), "OnGround", true);
            return figure;
        });
        // Automat und danach das Skelett laden im Hintergrund.
        for (u32 attempt = 0; attempt < 8 && animation_.stats().running < count; ++attempt) {
            grid_.scene().resources().wait();
            animation_.update(grid_.scene().world(), 0.0);
        }
    }
    void update(f64 dt) override {
        animation_.update(grid_.scene().world(), dt);
    }
    [[nodiscard]] f64 reached(const render::RenderStats& stats) const override {
        return stats.skinned;
    }

private:
    Grid grid_;
    asset::AssetId model_;
    asset::AssetId graph_;
    animation::AnimationSystem animation_;
};

// Dichte der Bäume und Büsche; Gras bleibt. Jede Art wächst in einem Raster mit höchstens einer
// Pflanze je Zelle, terrain::Vegetation::density hört deshalb rund beim Doppelten auf zu wirken.
// Hier wird das Raster enger: Die Zahl der Pflanzen steigt mit dem Faktor.
class Plants final : public Workload {
public:
    explicit Plants(SceneWorld& scene) : scene_{&scene} {}

    void begin_run(f64 load) override {
        terrain::VegetationTable table = terrain::standard_vegetation();
        for (terrain::VegetationKind& kind : table.kinds) {
            if (load > 0.0) {
                kind.spacing /= static_cast<f32>(std::sqrt(load));
            } else {
                kind.density = 0.0f;
            }
        }
        scene_->set_vegetation(std::move(table));
    }
    // Netze in der Nähe und Ansichten in der Ferne (Impostors, je Chunk gezählt).
    [[nodiscard]] f64 reached(const render::RenderStats& stats) const override {
        return static_cast<f64>(stats.plants) + static_cast<f64>(stats.impostor_plants);
    }

private:
    SceneWorld* scene_;
};

class View final : public Workload {
public:
    explicit View(world::Entity terrain) : terrain_{terrain} {}

    void begin_run(f64 load) override {
        terrain_.get_mut<terrain::Terrain>()->view_distance = static_cast<f32>(load);
        terrain_.modified<terrain::Terrain>();
    }
    [[nodiscard]] f64 reached(const render::RenderStats& stats) const override {
        return stats.terrain_chunks;
    }

private:
    world::Entity terrain_;
};

// Kugeln von 2 m Radius, um eine Mitte verteilt aus dem Boden genommen, load je Sekunde. Alle
// Stellen liegen nah genug an der Kamera für die feinste Stufe des Terrains, wie beim Graben im
// Spiel.
class Digging final : public Workload {
public:
    Digging(SceneWorld& scene, DVec3 center)
        : scene_{&scene}, center_{center}, untouched_{terrain::terrain_deltas(scene.terrain())} {}

    void begin_run(f64 load) override {
        per_second_ = load;
        elapsed_ = 0.0;
        // Nach dem Aufwärmen und nach jedem Lauf wieder die Welt der Szene.
        if (edits_ > 0) {
            terrain::set_terrain_deltas(scene_->terrain(), untouched_);
            edits_ = 0;
        }
    }
    void update(f64 dt) override {
        elapsed_ += dt;
        const auto due = static_cast<u32>(elapsed_ * per_second_);
        std::vector<SphereEdit> spheres;
        spheres.reserve(due - std::min(edits_, due));
        for (; edits_ < due; ++edits_) {
            // Jede Runde setzt einen halben Radius tiefer an und trifft wieder festen Boden.
            const u32 round = edits_ / cycle;
            DVec3 position = center_ + dig_offset(edits_, area, cycle);
            position.y =
                scene_->ground(position.x, position.z) - static_cast<f64>(round) * radius * 0.5;
            spheres.push_back({.mode = EditMode::Remove, .center = position, .radius = radius});
        }
        scene_->apply_edits(spheres);
    }
    [[nodiscard]] f64 reached(const render::RenderStats& /*stats*/) const override {
        return edits_;
    }

private:
    static constexpr f64 radius = 2.0;
    static constexpr f64 area = 25.0;
    static constexpr u32 cycle = 256;

    SceneWorld* scene_;
    DVec3 center_;
    std::shared_ptr<const voxel::DeltaMap> untouched_;
    f64 per_second_ = 0.0;
    f64 elapsed_ = 0.0;
    u32 edits_ = 0;
};

// Der Flug der Szene mit load Metern je Sekunde im Mittel.
class Flight final : public Workload {
public:
    explicit Flight(const CameraPath& path) : path_speed_{path_length(path) / path.duration()} {}

    void begin_run(f64 load) override {
        speed_ = load;
    }
    [[nodiscard]] f64 path_time(f64 time) const override {
        return time * speed_ / path_speed_;
    }
    [[nodiscard]] f64 reached(const render::RenderStats& stats) const override {
        return stats.terrain_chunks;
    }

private:
    f64 path_speed_;
    f64 speed_ = 0.0;
};

} // namespace

// Legt die Last zu desc an, um den ersten Zielpunkt des Flugs. Erst nach SceneWorld::create_gpu()
// und dem ersten update_terrain(). Fehlt etwas in der Szene oder im Asset-Ordner, kommt eine
// Meldung zurück.
export [[nodiscard]] std::expected<std::unique_ptr<Workload>, std::string>
make_workload(SceneWorld& scene, const StressDesc& desc, const CameraPath& path,
              const asset::AssetDatabase* database, const asset::AssetCache* cache) {
    const DVec3 center = path.keys().front().target;
    const auto grid = [&] { return Grid{scene, center, desc.spacing}; };
    const auto add_shapes = [&] {
        return scene.add_model(app::playground_id, app::playground_model());
    };
    const world::Entity terrain = scene.terrain();
    const auto needs_terrain = [] {
        return std::unexpected(std::string{"The stress test needs a terrain in the scene"});
    };
    switch (desc.kind) {
    case StressKind::Objects:
        if (auto shapes = add_shapes(); !shapes) {
            return std::unexpected(shapes.error());
        }
        return std::make_unique<Objects>(grid());
    case StressKind::Lights: return std::make_unique<Lights>(grid(), desc.spacing);
    case StressKind::Bodies:
        if (auto shapes = add_shapes(); !shapes) {
            return std::unexpected(shapes.error());
        }
        return std::make_unique<Bodies>(grid(), center);
    case StressKind::Figures: {
        const asset::AssetInfo* model =
            database != nullptr ? database->find_path("characters/mannequin.gltf") : nullptr;
        const asset::AssetInfo* graph =
            database != nullptr ? database->find_path("characters/player.animgraph") : nullptr;
        if (model == nullptr || graph == nullptr) {
            return std::unexpected("Mannequin or animation graph is missing in the asset folder");
        }
        animation::register_loaders(scene.resources(), cache);
        animation::register_graph_loader(scene.resources());
        return std::make_unique<Figures>(grid(), model->id, graph->id);
    }
    case StressKind::Plants:
        if (!terrain || !terrain.has<terrain::Vegetation>()) {
            return std::unexpected("The stress test needs a terrain with vegetation");
        }
        return std::make_unique<Plants>(scene);
    case StressKind::View:
        if (!terrain) {
            return needs_terrain();
        }
        return std::make_unique<View>(terrain);
    case StressKind::Digging:
        if (!terrain) {
            return needs_terrain();
        }
        return std::make_unique<Digging>(scene, center);
    case StressKind::Flight: return std::make_unique<Flight>(path);
    case StressKind::Players:
    case StressKind::Hosting: return std::unexpected("A scene does not measure players");
    }
    return std::unexpected("unknown stress test");
}

} // namespace benchmark
