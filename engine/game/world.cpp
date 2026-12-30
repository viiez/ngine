module;

#include <ngine/profile.hpp>

#include <expected>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

module ngine.game;

import ngine.core;
import ngine.animation;
import ngine.asset;
import ngine.audio;
import ngine.filesystem;
import ngine.input;
import ngine.jobs;
import ngine.math;
import ngine.physics;
import ngine.reflect;
import ngine.scene;
import ngine.script;
import ngine.world;
import ngine.terrain;
import ngine.profile;

namespace ngine::game {

using math::DVec3;

reflect::TypeRegistry make_game_types(const GameContent& content) {
    reflect::TypeRegistry types;
    scene::register_types(types);
    physics::register_types(types);
    if (content.register_types) {
        content.register_types(types);
    }
    register_types(types);
    audio::register_types(types);
    animation::register_types(types);
    return types;
}

GameWorld::GameWorld(GameWorldDesc desc)
    : content_{std::move(desc.content)}, types_{make_game_types(content_)}, world_{types_},
      own_jobs_{desc.jobs == nullptr ? std::make_unique<jobs::JobSystem>(
                                           jobs::JobSystemDesc{.worker_count = desc.worker_count})
                                     : nullptr},
      jobs_{desc.jobs != nullptr ? desc.jobs : own_jobs_.get()},
      resources_{std::make_unique<asset::ResourceManager>(desc.database, jobs_)},
      prefabs_{*resources_}, simulation_{world_, *jobs_}, shapes_{desc.database, desc.cache},
      physics_{world_, *jobs_}, database_{desc.database}, terrain_materials_{desc.database},
      vegetation_{desc.database}, wait_for_terrain_{desc.deterministic} {
    animation::register_loaders(*resources_, desc.cache);
    animation::register_graph_loader(*resources_);
    animation_ = std::make_unique<animation::AnimationSystem>(*resources_, jobs_);
    animation_->set_events(&events_);
    physics_.set_terrain_materials(terrain_materials_.table());
    physics_.set_wait_for_terrain(desc.deterministic);
    physics_.set_wait_for_rebuilds(false);
    physics_.set_shape_source(shapes_.source());
    // Tageszeit (R6.4, NAT-03): Die Uhr zählt im festen Schritt, damit Server und Spiel ohne
    // Netz gleich weit kommen. Clients zählen nicht selbst; sie bekommen die Uhr vom Server
    // (set_clock(false), TimeOfDayFollower).
    simulation_.add<scene::TimeOfDay>("Time of day",
                                      [this](scene::TimeOfDay& time) {
                                          if (clock_) {
                                              scene::advance_time_of_day(time, world_.time().delta);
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

GameWorld::~GameWorld() {
    if (scripts_) {
        scripts_->bind_audio(nullptr, nullptr);
        scripts_->bind_animation(nullptr);
        scripts_->bind(nullptr);
    }
}

void GameWorld::enable_scripts(script::ScriptRuntime& runtime, input::ActionState* actions,
                               ScriptOptions options) {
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
                                 .cache_dir = filesystem::join(database_->root(), ".cache/scripts"),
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

void GameWorld::bind_script_actions(const input::ActionState* actions) {
    if (scripts_) {
        scripts_->runtime().bind_input(actions);
    }
}

void GameWorld::bind_audio(audio::AudioSystem* audio, audio::AudioEngine* engine) {
    if (scripts_) {
        scripts_->bind_audio(audio, engine,
                             audio != nullptr ? &terrain_materials_.table() : nullptr);
    }
}

bool GameWorld::scripted_player(world::Entity player) {
    // Auf Clients läuft PlayerController nicht (R5.5); die Vorhersage steuert in C++.
    if (!scripts_running() || scripts_->role() == script::ScriptRole::Client) {
        return false;
    }
    const reflect::TypeInfo* type = types_.find("PlayerController");
    return type != nullptr && !type->retired && world_.has(player.id(), world_.component(*type));
}

void GameWorld::bind_player(world::Entity figure, input::ActionState& actions) {
    unbind_player(figure);
    players_.push_back({.figure = figure.id(), .actions = &actions});
    if (scripts_) {
        scripts_->bind_input(figure.id(), &actions);
    }
}

void GameWorld::unbind_player(world::Entity figure) {
    std::erase_if(players_, [&](const PlayerSlot& slot) { return slot.figure == figure.id(); });
    if (scripts_) {
        scripts_->bind_input(figure.id(), nullptr);
    }
}

void GameWorld::steer_players() {
    for (const PlayerSlot& slot : players_) {
        world::Entity figure = world_.entity(slot.figure);
        if (figure && !scripted_player(figure)) {
            apply_controls(figure, player_controls(*slot.actions));
        }
    }
}

void GameWorld::set_fixed_hooks(std::function<void()> before, std::function<void()> after) {
    before_physics_ = std::move(before);
    after_step_ = std::move(after);
}

world::Entity GameWorld::spawn_figure(DVec3 position, std::string_view name) {
    world::Entity figure = content_.spawn_figure ? content_.spawn_figure(*this, position)
                                                 : create_figure(world_, position);
    if (!name.empty()) {
        figure.set(world::Name{std::string{name}});
    }
    return figure;
}

world::Entity GameWorld::spawn_prefab(std::string_view path, DVec3 position) {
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

std::expected<usize, std::string> GameWorld::load_scene(std::string_view path) {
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

u32 GameWorld::update(f64 dt) {
    NGINE_PROFILE_ZONE("GameWorld::update");
    resources_->update();
    if (scripts_) {
        scripts_->update();
    }
    (void)world::update_transforms(world_);
    (void)terrain::update_terrains(
        world_, *jobs_,
        {.wait = wait_for_terrain_, .wait_for_edits = false, .vegetation = &vegetation_.table()});
    const u32 steps = simulation_.advance(dt);
    update_animation(dt);
    return steps;
}

void GameWorld::update_animation(f64 dt) {
    const f64 scaled = simulation_.paused() ? 0.0 : dt * simulation_.time_scale();
    animation_->update(world_, scaled);
}

asset::AssetId GameWorld::asset_id(std::string_view path) const {
    const asset::AssetInfo* info = database_ != nullptr ? database_->find_path(path) : nullptr;
    return info != nullptr ? info->id : 0;
}

void GameWorld::dig_players(f32 dt) {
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

} // namespace ngine::game
