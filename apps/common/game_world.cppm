module;

#include <ngine/profile.hpp>

#include <algorithm>
#include <cmath>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Simulation der Spielwelt ohne Fenster und GPU (R5.1, TD-64): Welt, Spielschleife, Physik mit
// Terrain-Kollision, Skripte, Automaten der Animation, Prefabs und die Materialtabelle des
// Terrains. Sandbox und Editor legen in ModelScene Renderer, Audio und Kamera darüber,
// `--headless --playground` und der dedizierte Server nutzen sie direkt. So rechnen alle dieselbe
// Welt auf demselben Weg, und die Stufen des Netzwerks hängen sich an einer Stelle ein.
//
// Bis R4.6 bauten ModelScene und sandbox/playground.cppm das je für sich zusammen. Seit R7.3 (E2)
// kennt sie keinen Inhalt mehr: Was zu einem bestimmten Spiel gehört, kommt als GameContent herein,
// für Sandbox, Editor und Benchmark aus app.playground.
export module app.game_world;

import ngine.core;
import ngine.animation;
import ngine.asset;
import ngine.audio;
import ngine.filesystem;
import ngine.input;
import ngine.jobs;
import ngine.math;
import ngine.physics;
import ngine.profile;
import ngine.reflect;
import ngine.script;
import ngine.world;
import ngine.terrain;
import ngine.scene;
import app.prefabs;
import app.model_shapes;
import app.player;
import app.dust;
import app.terrain_materials;
import app.vegetation;

namespace app {

using namespace ngine;
using math::DVec3;
using math::Vec3;

export class GameWorld;

// Was ein Spiel zur Spielwelt beiträgt; alles darf fehlen.
export struct GameContent {
    // Eigene Komponenten. Server und Clients brauchen dieselben, sonst passt das Schema der
    // Replikation nicht.
    std::function<void(reflect::TypeRegistry&)> register_types;
    // Einmal, sobald die Spielwelt steht: eigene Systeme und erzeugte Modelle.
    std::function<void(GameWorld&)> setup;
    // Neue Spielfigur mit den Füßen an einer Stelle, auf dem Server für jeden weiteren Spieler.
    // Ohne Angabe create_figure().
    std::function<world::Entity(GameWorld&, DVec3)> spawn_figure;
    // Nur auf dem Server, je Befehl eines Spielers und vor dem festen Schritt: Aktionen, die das
    // Spiel selbst auswertet. Blick und Aktionen der Figur stehen dann schon.
    std::function<void(GameWorld&, world::Entity, const input::ActionState&)> on_command;
};

// Alle Typen, die Szenen eines Spiels enthalten können (Skripte kommen danach). Server und Clients
// melden sie in derselben Reihenfolge an; die Reihenfolge bestimmt auch, wie Szenen gespeichert
// werden.
export reflect::TypeRegistry make_game_types(const GameContent& content) {
    reflect::TypeRegistry types;
    scene::register_types(types);
    physics::register_types(types);
    if (content.register_types) {
        content.register_types(types);
    }
    register_player_types(types);
    audio::register_types(types);
    animation::register_types(types);
    return types;
}

// Wie die Welt ihre Skripte bekommt (R4.4).
export struct ScriptOptions {
    // Mit dem .NET-SDK bauen; sonst nur die Assembly aus dem Cache.
    bool build = true;
    // Bei geänderten .cs-Dateien neu bauen und laden (Hot Reload).
    bool watch = true;
    // Auf den ersten Bau warten (ohne Fenster, damit die Skripte ab dem ersten Bild laufen).
    bool wait = false;
    // Skripte laufen sofort (Spiel, Server); sonst erst nach scripts()->set_active() (Editor).
    bool active = true;
    // Welche Klassen laufen (R5.5): ohne Netz alle, auf dem Server die ohne [Client], auf dem
    // Client die mit [Client] oder [Everywhere].
    script::ScriptRole role = script::ScriptRole::Local;
};

export struct GameWorldDesc {
    // Was das Spiel beiträgt.
    GameContent content;
    // Asset-Ordner; darf fehlen und muss sonst die Welt überleben.
    const asset::AssetDatabase* database = nullptr;
    // Cache gekochter Modelle (Formen der Physik, Rigs); darf fehlen und muss sonst die Welt
    // überleben.
    const asset::AssetCache* cache = nullptr;
    // Worker des Job-Systems; ohne Angabe so viele, wie der Rechner Kerne hat.
    std::optional<u32> worker_count;
    // Fremdes Job-System, das die Welt überleben muss (R5.5: Server- und Client-Welt eines
    // Listen-Servers teilen sich die Worker); worker_count gilt dann nicht.
    jobs::JobSystem* jobs = nullptr;
    // Die Physik wartet auf die Formen der Chunks und das Terrain auf seine Netze, damit das
    // Ergebnis nicht von der Zahl der Threads abhängt (ohne Fenster und auf dem Server). Nach
    // Pinseln wartet keiner von beiden: Bis die neuen Formen und groben Stufen fertig sind, gelten
    // die alten (R5.4, sonst hält jeder Pinsel den Server an).
    bool deterministic = false;
};

class GameWorld {
public:
    explicit GameWorld(GameWorldDesc desc = {})
        : content_{std::move(desc.content)}, types_{make_game_types(content_)}, world_{types_},
          own_jobs_{desc.jobs == nullptr ? std::make_unique<jobs::JobSystem>(jobs::JobSystemDesc{
                                               .worker_count = desc.worker_count})
                                         : nullptr},
          jobs_{desc.jobs != nullptr ? desc.jobs : own_jobs_.get()},
          resources_{std::make_unique<asset::ResourceManager>(desc.database, jobs_)},
          prefabs_{*resources_}, simulation_{world_, *jobs_}, shapes_{desc.database, desc.cache},
          physics_{world_, *jobs_}, database_{desc.database}, terrain_materials_{desc.database},
          vegetation_{desc.database}, deterministic_{desc.deterministic} {
        animation::register_loaders(*resources_, desc.cache);
        animation::register_graph_loader(*resources_);
        animation_ = std::make_unique<animation::AnimationSystem>(*resources_, jobs_);
        animation_->set_events(&events_);
        physics_.set_terrain_materials(terrain_materials_.table());
        physics_.set_wait_for_terrain(deterministic_);
        physics_.set_wait_for_rebuilds(false);
        physics_.set_shape_source(shapes_.source());
        // Tageszeit (R6.4, NAT-03): Die Uhr zählt im festen Schritt, damit Server und Spiel ohne
        // Netz gleich weit kommen. Clients zählen nicht selbst; sie bekommen die Uhr vom Server
        // (set_clock(false), app::TimeOfDayFollower).
        simulation_.add<scene::TimeOfDay>("Time of day",
                                          [this](scene::TimeOfDay& time) {
                                              if (clock_) {
                                                  scene::advance_time_of_day(time,
                                                                             world_.time().delta);
                                              }
                                          },
                                          {.phase = world::Phase::Fixed});
        // Skripte (R4.4): FixedUpdate vor der Physik, Update nach den Systemen eines Bildes.
        // Kontakte und Auslöser erreichen sie über events_.
        simulation_.add_fixed_stage([this] {
            if (scripts_) {
                scripts_->run(script::ScriptPhase::Fixed, world_.time().fixed_delta);
            }
            if (before_physics_) {
                before_physics_();
            }
        });
        simulation_.add_frame_stage([this] {
            if (scripts_) {
                scripts_->run(script::ScriptPhase::Frame, world_.time().delta);
            }
            dig_players(world_.time().delta);
            // Staubwolken vom Graben (R6.8) anlegen und alte entfernen.
            dust_.update(world_, world_.time().delta);
            // Sonne und Mond folgen der Uhr (R6.4), auf jedem Rechner; vor dem Rechnen der Lagen.
            scene::apply_time_of_day(world_);
        });
        physics_.set_events(&events_);
        physics::add_to(simulation_, physics_);
        // Flanken der Eingaben gelten bis nach dem festen Schritt, der sie gesehen hat.
        simulation_.set_after_fixed_step([this] {
            if (actions_ != nullptr) {
                actions_->end_fixed_step();
            }
            for (const PlayerSlot& slot : players_) {
                slot.actions->end_fixed_step();
            }
            if (after_step_) {
                after_step_();
            }
        });
        if (content_.setup) {
            content_.setup(*this);
        }
    }

    ~GameWorld() {
        if (scripts_) {
            scripts_->bind_audio(nullptr, nullptr);
            scripts_->bind_animation(nullptr);
            scripts_->bind(nullptr);
        }
    }

    GameWorld(const GameWorld&) = delete;
    GameWorld& operator=(const GameWorld&) = delete;

    // Skripte aus assets/scripts (R4.4): bauen, laden, bei Änderungen neu laden. runtime muss die
    // Welt überleben. Sie sehen die Welt, actions (alle Skripte, für die keine eigenen Aktionen
    // gebunden sind, siehe bind_player()), die Physik und die Animation. Ohne Asset-Ordner oder
    // Projekt bleibt es bei einer Warnung.
    void enable_scripts(script::ScriptRuntime& runtime, input::ActionState* actions,
                        ScriptOptions options = {}) {
        if (database_ == nullptr) {
            log::warn("Scripts: no asset folder");
            return;
        }
        const std::string project = filesystem::join(database_->root(), "scripts/Scripts.csproj");
        if (!filesystem::exists(project)) {
            log::warn("Scripts: {} is missing", project);
            return;
        }
        scripts_ = std::make_unique<script::ScriptSystem>(
            runtime, types_,
            script::ScriptSystemDesc{.project = project,
                                     .cache_dir =
                                         filesystem::join(database_->root(), ".cache/scripts"),
                                     .build = options.build,
                                     .watch = options.watch,
                                     .role = options.role});
        actions_ = actions;
        scripts_->bind(&world_, actions, &physics_, &events_);
        scripts_->bind_animation(animation_.get());
        for (const PlayerSlot& slot : players_) {
            scripts_->bind_input(slot.figure, slot.actions);
        }
        scripts_->set_active(options.active);
        scripts_->start(options.wait);
    }
    [[nodiscard]] script::ScriptSystem* scripts() noexcept {
        return scripts_.get();
    }
    // Ob Skripte geladen sind und laufen.
    [[nodiscard]] bool scripts_running() const noexcept {
        return scripts_ && scripts_->active() && scripts_->runtime().scripts_loaded();
    }
    // Allgemeine Aktionen der Skripte umbinden (z. B. im Flugmodus keine); die Flanken der
    // Aktionen aus enable_scripts() gibt die Welt weiter frei.
    void bind_script_actions(const input::ActionState* actions) {
        if (scripts_) {
            scripts_->runtime().bind_input(actions);
        }
    }
    // Audio und Materialtabelle für die Skripte (R4.5); nullptr löst es.
    void bind_audio(audio::AudioSystem* audio, audio::AudioEngine* engine) {
        if (scripts_) {
            scripts_->bind_audio(audio, engine,
                                 audio != nullptr ? &terrain_materials_.table() : nullptr);
        }
    }

    // Ob diese Welt die Uhr der Tageszeit zählt (R6.4): Server und Spiel ohne Netz ja, Clients
    // nein (sie folgen dem Server).
    void set_clock(bool clock) noexcept {
        clock_ = clock;
    }

    // Staubwolke an einer Stelle, an der gegraben wurde (R6.8); entsteht im nächsten Bild.
    void puff_dust(math::DVec3 point) {
        dust_.add(point);
    }

    // Ob ein laufendes Skript PlayerController die Figur steuert.
    [[nodiscard]] bool scripted_player(world::Entity player) {
        // Auf Clients läuft PlayerController nicht (R5.5); die Vorhersage steuert in C++.
        if (!scripts_running() || scripts_->role() == script::ScriptRole::Client) {
            return false;
        }
        const reflect::TypeInfo* type = types_.find("PlayerController");
        return type != nullptr && !type->retired &&
               world_.has(player.id(), world_.component(*type));
    }

    // Eigene Aktionen für eine Figur (R5.1, Spieler auf dem Server): Ihre Skripte lesen actions,
    // ohne Skripte steuert steer_players() sie damit. actions muss gebunden bleiben, bis
    // unbind_player() sie löst; Flanken gibt die Welt nach jedem festen Schritt frei.
    void bind_player(world::Entity figure, input::ActionState& actions) {
        unbind_player(figure);
        players_.push_back({.figure = figure.id(), .actions = &actions});
        if (scripts_) {
            scripts_->bind_input(figure.id(), &actions);
        }
    }
    void unbind_player(world::Entity figure) {
        std::erase_if(players_, [&](const PlayerSlot& slot) { return slot.figure == figure.id(); });
        if (scripts_) {
            scripts_->bind_input(figure.id(), nullptr);
        }
    }
    // Figuren mit eigenen Aktionen, die kein Skript steuert: Steuerung in C++ wie bis R4.3.
    void steer_players() {
        for (const PlayerSlot& slot : players_) {
            world::Entity figure = world_.entity(slot.figure);
            if (figure && !scripted_player(figure)) {
                apply_controls(figure, player_controls(*slot.actions));
            }
        }
    }

    // Vorhersage auf dem Client (R5.3): before läuft in jedem festen Schritt nach den Skripten
    // und vor der Physik, after nach dem ganzen Schritt. Leere Funktionen lösen die Haken.
    void set_fixed_hooks(std::function<void()> before, std::function<void()> after) {
        before_physics_ = std::move(before);
        after_step_ = std::move(after);
    }

    // Neue Spielfigur an position (GameContent::spawn_figure).
    world::Entity spawn_figure(DVec3 position, std::string_view name = {}) {
        world::Entity figure = content_.spawn_figure ? content_.spawn_figure(*this, position)
                                                     : create_figure(world_, position);
        if (!name.empty()) {
            figure.set(world::Name{std::string{name}});
        }
        return figure;
    }

    // Prefab aus dem Asset-Ordner (z. B. prefabs/lantern.prefab) an position; leer, wenn es das
    // Prefab nicht gibt oder es sich nicht anlegen lässt.
    world::Entity spawn_prefab(std::string_view path, DVec3 position) {
        const asset::AssetId id = asset_id(path);
        const scene::Prefab* prefab = id != 0 ? prefabs_.get(id) : nullptr;
        if (prefab == nullptr) {
            return {};
        }
        auto placed = scene::instantiate(world_, *prefab, id);
        if (!placed) {
            log::warn("Prefab {}: {}", path, placed.error());
            return {};
        }
        world::Transform transform = *placed->get<world::Transform>();
        transform.position = position;
        placed->set(transform);
        return *placed;
    }

    // Szene aus einer Datei: path relativ zum Asset-Ordner (z. B. scenes/playground.json) oder als
    // Pfad im Dateisystem. Liefert die Zahl der Einträge.
    [[nodiscard]] std::expected<usize, std::string> load_scene(std::string_view path) {
        std::string file{path};
        if (const asset::AssetInfo* info =
                database_ != nullptr ? database_->find_path(path) : nullptr) {
            file = info->file;
        }
        auto loaded = scene::load_scene_file(world_, file, prefabs_.lookup());
        if (loaded) {
            (void)world::update_transforms(world_);
        }
        return loaded;
    }

    // Ein Bild ohne Fenster (--headless, Server): Transforms, Terrain (mit deterministic wartend
    // auf alle Netze), feste Schritte der Spielschleife, fertig geladene Ressourcen und die
    // Automaten der Animation. Liefert die Zahl der festen Schritte.
    u32 update(f64 dt) {
        NGINE_PROFILE_ZONE("GameWorld::update");
        resources_->update();
        if (scripts_) {
            scripts_->update();
        }
        (void)world::update_transforms(world_);
        (void)terrain::update_terrains(
            world_, *jobs_,
            {.wait = deterministic_, .wait_for_edits = false, .vegetation = &vegetation_.table()});
        const u32 steps = simulation_.advance(dt);
        update_animation(dt);
        return steps;
    }

    // Nach der Simulation des Bildes: Automaten, Posen und Paletten (R4.6). Pause und Zeitlupe
    // der Spielschleife gelten auch hier.
    void update_animation(f64 dt) {
        const f64 scaled = simulation_.paused() ? 0.0 : dt * simulation_.time_scale();
        animation_->update(world_, scaled);
    }

    // Kennung eines Assets im Asset-Ordner, 0 ohne Datenbank oder wenn es fehlt.
    [[nodiscard]] asset::AssetId asset_id(std::string_view path) const {
        const asset::AssetInfo* info = database_ != nullptr ? database_->find_path(path) : nullptr;
        return info != nullptr ? info->id : 0;
    }

    [[nodiscard]] const GameContent& content() const noexcept {
        return content_;
    }
    [[nodiscard]] reflect::TypeRegistry& types() noexcept {
        return types_;
    }
    [[nodiscard]] world::World& world() noexcept {
        return world_;
    }
    [[nodiscard]] jobs::JobSystem& jobs() noexcept {
        return *jobs_;
    }
    [[nodiscard]] asset::ResourceManager& resources() noexcept {
        return *resources_;
    }
    [[nodiscard]] const asset::AssetDatabase* database() const noexcept {
        return database_;
    }
    [[nodiscard]] PrefabLibrary& prefabs() noexcept {
        return prefabs_;
    }
    [[nodiscard]] world::Simulation& simulation() noexcept {
        return simulation_;
    }
    [[nodiscard]] physics::PhysicsWorld& physics() noexcept {
        return physics_;
    }
    [[nodiscard]] ModelShapes& shapes() noexcept {
        return shapes_;
    }
    [[nodiscard]] events::EventBus& events() noexcept {
        return events_;
    }
    [[nodiscard]] animation::AnimationSystem& animation() noexcept {
        return *animation_;
    }
    [[nodiscard]] TerrainMaterialLibrary& terrain_materials() noexcept {
        return terrain_materials_;
    }
    // Pflanzenarten der Terrains (R6.5); update_terrains() nimmt sie mit.
    [[nodiscard]] VegetationLibrary& vegetation() noexcept {
        return vegetation_;
    }
    [[nodiscard]] const VegetationLibrary& vegetation() const noexcept {
        return vegetation_;
    }
    // Gibt die Tabelle an die Physik (nach TerrainMaterialLibrary::set() oder poll()).
    void apply_terrain_materials() {
        physics_.set_terrain_materials(terrain_materials_.table());
    }

private:
    struct PlayerSlot {
        u64 figure = 0;
        input::ActionState* actions = nullptr;
        // Graben ohne Skript (R5.4), wie DigPause im Skript.
        DigTimer dig;
    };

    // Graben der Figuren mit eigenen Aktionen, die kein Skript steuert (R5.4): wie das Skript
    // PlayerController nach den festen Schritten eines Bildes, mit fast auftragen.
    void dig_players(f32 dt) {
        for (PlayerSlot& slot : players_) {
            world::Entity figure = world_.entity(slot.figure);
            if (!figure || !figure.alive() || scripted_player(figure)) {
                continue;
            }
            if (!slot.dig.ready(dt, slot.actions->down("dig"))) {
                continue;
            }
            const auto* input = figure.get<PlayerInput>();
            const auto target = figure_dig_target(world_, figure, physics_);
            if (input != nullptr && target) {
                dig(*target, *input, slot.actions->down("fast"));
                dust_.add(target->point);
                slot.dig.used();
            }
        }
    }

    GameContent content_;
    reflect::TypeRegistry types_;
    world::World world_;
    std::unique_ptr<jobs::JobSystem> own_jobs_;
    jobs::JobSystem* jobs_;
    // Nach den Jobs angelegt, deshalb vor ihnen zerstört: Laufende Ladevorgänge müssen fertig sein.
    std::unique_ptr<asset::ResourceManager> resources_;
    PrefabLibrary prefabs_;
    world::Simulation simulation_;
    ModelShapes shapes_;
    physics::PhysicsWorld physics_;
    const asset::AssetDatabase* database_ = nullptr;
    TerrainMaterialLibrary terrain_materials_;
    VegetationLibrary vegetation_;
    bool deterministic_ = false;
    // Zählt die Uhr der Tageszeit (R6.4); Clients nicht.
    bool clock_ = true;
    input::ActionState* actions_ = nullptr;
    std::vector<PlayerSlot> players_;
    // Staub beim Graben ohne Skript (R6.8).
    DustPuffs dust_;
    std::function<void()> before_physics_;
    std::function<void()> after_step_;
    // Ereignisse der Physik für die Skripte; nach Welt und Physik angelegt, damit die Skripte vor
    // ihnen gehen.
    events::EventBus events_;
    // Hält Rigs und Automaten aus resources_; die Skripte verweisen darauf.
    std::unique_ptr<animation::AnimationSystem> animation_;
    std::unique_ptr<script::ScriptSystem> scripts_;
};

} // namespace app
