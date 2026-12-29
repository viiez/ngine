module;

#include <ngine/profile.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <expected>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// GameServer verwaltet die Spieler: Der erste Client übernimmt die Figur aus der Szene, jeder
// weitere bekommt eine neue aus prefabs/player.prefab neben dem Startpunkt; geht er, endet
// seine Figur (die aus der Szene bleibt stehen). Jeder Client schickt pro festem Schritt einen
// nummerierten Befehl mit Aktionen und Blick (R5.3); der Server prüft ihn und arbeitet pro Bild
// genau einen aus der Warteschlange ab. Mit jedem Schnappschuss bekommt jeder Client den Stand
// seiner Figur nach seinem letzten Befehl (R5.3) und die geänderten Deltas des Terrains (R5.4).
export module app.game_server:players;

import ngine.core;
import ngine.animation;
import ngine.asset;
import ngine.audio;
import ngine.filesystem;
import ngine.input;
import ngine.jobs;
import ngine.math;
import ngine.net;
import ngine.physics;
import ngine.profile;
import ngine.reflect;
import ngine.render;
import ngine.replication;
import ngine.script;
import ngine.world;
import ngine.terrain;
import app.game_world;
import app.net_client;
import app.physics;
import app.player;
import app.prediction;

namespace app {

using namespace ngine;

struct ConnectedPlayer {
    u64 figure = 0;
    // Figur neu angelegt (endet mit ihm) oder aus der Szene übernommen (bleibt).
    bool spawned = false;
    std::unique_ptr<input::ActionState> actions;
    // Befehle pro festem Schritt, einer pro Bild.
    replication::CommandQueue commands;
    // Werte des Befehls dieses Bildes.
    std::vector<input::ActionValue> latest;
    // Ob in diesem Bild ein Befehl galt (dann geht der Stand der Figur an den Client).
    bool processed = false;
    // Seit der letzten Nachricht des Terrains galt ein Befehl mit dig: Der Client wartet auf die
    // Bestätigung seiner vorhergesagten Pinsel (R5.4).
    bool dug = false;
    // Schritte, seit die Figur zuletzt einen beweglichen Körper berührte, rückwärts gezählt
    // (Einordnen von Korrekturen beim Client: Berührung in den letzten 15 Schritten).
    u32 touch_steps = 0;
    u64 messages = 0;
    // Nachrichten, die nicht zu lesen waren, und Befehle mit Werten außerhalb der Grenzen.
    u64 rejected = 0;
    u64 limited = 0;
};

export class GameServer {
public:
    // actions: die Aktionen, die Clients schicken; ihre Belegung muss dieselben enthalten.
    GameServer(GameWorld& game, replication::Server& server, world::Entity scene_figure,
               math::DVec3 spawn, input::ActionMap actions)
        : game_{&game}, server_{&server}, scene_figure_{scene_figure}, spawn_{spawn},
          map_{std::move(actions)}, map_hash_{map_.hash()}, look_{map_.find("look")},
          dig_{map_.find("dig")}, throw_{map_.find("throw")} {}

    // Die Figur der Szene gehört der Spur (--track) und keinem Client.
    void reserve_scene_figure() {
        scene_figure_reserved_ = true;
    }

    // Neue Clients bekommen eine Figur, getrennte geben sie ab.
    void sync_players(std::span<const net::ConnectionId> clients) {
        for (const net::ConnectionId client : clients) {
            if (!players_.contains(client)) {
                join(client);
            }
        }
        for (auto it = players_.begin(); it != players_.end();) {
            if (std::ranges::find(clients, it->first) == clients.end()) {
                leave(it->first, it->second);
                it = players_.erase(it);
            } else {
                ++it;
            }
        }
    }

    void handle(const replication::Received& message) {
        const auto found = players_.find(message.connection);
        if (found == players_.end()) {
            return;
        }
        ConnectedPlayer& player = found->second;
        if (replication::game_message(message.data) != replication::GameMessage::Commands) {
            return;
        }
        auto commands = replication::decode_commands(message.data, map_hash_);
        if (!commands) {
            if (player.rejected++ == 0) {
                log::warn("Client {}: {}", message.connection, commands.error());
            }
            return;
        }
        ++player.messages;
        for (replication::Command& command : *commands) {
            // Prüfen (R5.3): Länge von move, Tasten, Blick. Die Bewegung selbst rechnet der Server.
            if (replication::limit_command(command, map_, max_pitch) > 0 && player.limited++ == 0) {
                log::warn("Client {}: command {} out of bounds, clamped", message.connection,
                          command.number);
            }
            player.commands.push(std::move(command));
        }
    }

    // Vor dem Schritt: der nächste Befehl jedes Spielers. Vor dem ersten Befehl gilt keine
    // Eingabe; fehlt einer, wiederholt die Warteschlange den letzten ohne Flanken.
    void apply_inputs() {
        NGINE_PROFILE_SYSTEM("GameServer::apply_inputs");
        for (auto& [client, player] : players_) {
            player.processed = false;
            auto command = player.commands.next();
            if (!command) {
                for (input::ActionValue& value : player.latest) {
                    value.pressed = false;
                    value.released = false;
                }
                player.actions->apply(player.latest);
                continue;
            }
            player.processed = true;
            player.latest = std::move(command->actions);
            // Der Blick steht im Befehl; Mausbewegung gibt es nicht.
            if (look_ && *look_ < player.latest.size()) {
                player.latest[*look_].x = 0.0f;
                player.latest[*look_].y = 0.0f;
            }
            if (auto* view = game_->world().entity(player.figure).get_mut<PlayerInput>()) {
                view->yaw = command->yaw;
                view->pitch = std::clamp(command->pitch, -max_pitch, max_pitch);
            }
            // Graben (R5.4): Ziel, Reichweite und Takt bestimmt der Server aus seiner Figur.
            if (dig_ && *dig_ < player.latest.size() && player.latest[*dig_].down) {
                player.dug = true;
            }
            if (throw_ && *throw_ < player.latest.size() && player.latest[*throw_].pressed) {
                throw_ball(player.figure);
            }
            player.actions->apply(player.latest);
        }
    }

    // Nach jedem Schritt: ob die Figuren gerade bewegliche Körper berühren.
    void track_contacts() {
        for (auto& [client, player] : players_) {
            const auto snapshot = game_->physics().character_snapshot(player.figure);
            if (snapshot && snapshot->touching) {
                player.touch_steps = 15;
            } else if (player.touch_steps > 0) {
                --player.touch_steps;
            }
        }
    }

    // Nach dem Schritt: jedem Spieler der Stand seiner Figur nach seinem letzten Befehl (R5.3).
    void send_owner_states() {
        NGINE_PROFILE_SYSTEM("GameServer::send_owner_states");
        for (auto& [client, player] : players_) {
            if (player.commands.last() == 0) {
                continue;
            }
            const auto snapshot = game_->physics().character_snapshot(player.figure);
            if (!snapshot) {
                continue;
            }
            const replication::OwnerState state{
                .command = player.commands.last(),
                .queued = static_cast<u8>(std::min<usize>(player.commands.size(), 255)),
                .position = snapshot->position,
                .velocity = snapshot->velocity,
                .ground = static_cast<u8>(snapshot->ground),
                .crouched = snapshot->crouched,
                .touching = player.touch_steps > 0};
            (void)server_->send(client, replication::encode_owner(state),
                                net::Delivery::Unreliable);
        }
    }

    // Mit jedem Schnappschuss (R5.4): Stand aller Terrains an den Sender, dann jedem Client die
    // geänderten Deltas mit der Bestätigung seines letzten Befehls.
    void send_terrain() {
        NGINE_PROFILE_SYSTEM("GameServer::send_terrain");
        world::World& world = game_->world();
        std::vector<u64> terrains;
        world.each<const terrain::Terrain>([&](world::Entity entity, const terrain::Terrain&) {
            auto deltas = terrain::terrain_deltas(entity);
            if (!deltas) {
                // Noch ohne Laufzeitdaten; kommt mit dem nächsten update_terrains().
                return;
            }
            terrains.push_back(entity.id());
            terrain_.update_terrain(entity.id(), std::move(deltas),
                                    terrain::terrain_world(entity, math::DVec3{0.0, 0.0, 0.0}));
        });
        terrain_.retain_terrains(terrains);
        for (auto& [client, player] : players_) {
            const world::Entity figure = world.entity(player.figure);
            const auto* transform = figure ? figure.get<world::WorldTransform>() : nullptr;
            terrain_.set_focus(client, transform != nullptr ? std::optional{transform->position()}
                                                            : std::nullopt);
            terrain_.send(client, player.commands.last(), player.dug,
                          [&](std::span<const std::byte> message) {
                              return server_->send(client, message, net::Delivery::Reliable);
                          });
            player.dug = false;
        }
    }

    [[nodiscard]] const replication::TerrainSender& terrain() const noexcept {
        return terrain_;
    }

    // Kugel aus dem Auge der Figur in Blickrichtung, wie ModelScene::throw_ball() lokal.
    void throw_ball(u64 figure_id) {
        world::World& world = game_->world();
        const world::Entity figure = world.entity(figure_id);
        const auto* transform = figure ? figure.get<world::WorldTransform>() : nullptr;
        const auto* input = figure ? figure.get<PlayerInput>() : nullptr;
        if (transform == nullptr || input == nullptr) {
            return;
        }
        f32 eye = input->eye_height;
        if (const auto* motion = figure.get<physics::CharacterMotion>();
            motion != nullptr && motion->crouched) {
            eye *= 0.6f;
        }
        const math::Vec3 forward = view_rotation(*input) * math::Vec3{0.0f, 0.0f, -1.0f};
        const math::DVec3 origin =
            transform->position() + math::DVec3{0.0, static_cast<f64>(eye), 0.0};
        world::Entity ball =
            add_ball(world, origin + math::to_f64(forward * 0.8f), forward * 18.0f);
        ball.set(world::Name{"Throw"});
    }

    // Mittelpunkt der Relevanz jedes Clients: seine Figur.
    void update_focus() {
        for (const auto& [client, player] : players_) {
            const world::Entity figure = game_->world().entity(player.figure);
            const auto* transform = figure ? figure.get<world::WorldTransform>() : nullptr;
            server_->set_focus(client, transform != nullptr ? std::optional{transform->position()}
                                                            : std::nullopt);
        }
    }

    [[nodiscard]] usize player_count() const noexcept {
        return players_.size();
    }
    [[nodiscard]] u64 figure_of(net::ConnectionId client) const {
        const auto found = players_.find(client);
        return found != players_.end() ? found->second.figure : 0;
    }
    // Client, dem die Figur gehört; nullopt, wenn sie keinem gehört.
    [[nodiscard]] std::optional<net::ConnectionId> client_of(u64 figure) const {
        for (const auto& [client, player] : players_) {
            if (player.figure == figure) {
                return client;
            }
        }
        return std::nullopt;
    }

    // Eine Zeile pro Spieler für den Statusbericht.
    void report() const {
        for (const auto& [client, player] : players_) {
            const world::Entity figure = game_->world().entity(player.figure);
            const auto* transform = figure ? figure.get<world::Transform>() : nullptr;
            const math::DVec3 at =
                transform != nullptr ? transform->position - spawn_ : math::DVec3{};
            const replication::EncoderClientStats stats = server_->stats(client);
            const replication::CommandQueueStats& commands = player.commands.stats();
            const replication::TerrainClientStats terrain = terrain_.stats(client);
            log::info(
                "  Client {}: character {} ({:.1f} m from the start), {} messages, {} rejected, {} "
                "clamped; commands {} processed, {} repeated ({} without input), {} discarded, {} "
                "overflowed, {} waiting; {:.1f} KB/s, snapshot {} B, {} entities, {} waiting, {} "
                "without baseline; terrain {} chunks, {:.1f} KB, join {:.1f} KB{}, {} queued, {} "
                "refused",
                client, figure ? figure.name() : std::string_view{"missing"}, math::length(at),
                player.messages, player.rejected, player.limited, commands.processed,
                commands.repeated, commands.idle, commands.dropped, commands.overflow,
                player.commands.size(), static_cast<f64>(stats.bytes_per_second) / 1024.0,
                stats.last_bytes, stats.entities, stats.waiting, stats.full, terrain.chunks,
                static_cast<f64>(terrain.bytes) / 1024.0,
                static_cast<f64>(terrain.join_bytes) / 1024.0,
                terrain.complete ? "" : " (surroundings incomplete)", terrain.pending,
                terrain.rejected);
        }
    }

private:
    void join(net::ConnectionId client) {
        ConnectedPlayer player;
        world::World& world = game_->world();
        if (!scene_figure_reserved_ && scene_figure_ && !scene_figure_taken_ &&
            world.alive(scene_figure_.id())) {
            player.figure = scene_figure_.id();
            scene_figure_taken_ = true;
        } else {
            // Neben dem Startpunkt auf einem Kreis, damit sich die Figuren nicht stapeln.
            const f64 angle = static_cast<f64>(++spawned_) * 2.399963;
            const math::DVec3 position =
                spawn_ + math::DVec3{std::cos(angle) * 2.5, 0.5, std::sin(angle) * 2.5};
            const world::Entity figure =
                game_->spawn_figure(position, std::format("Player {}", client));
            player.figure = figure.id();
            player.spawned = true;
        }
        player.actions = std::make_unique<input::ActionState>(map_);
        game_->bind_player(world.entity(player.figure), *player.actions);
        (void)server_->send(client, replication::encode_possess(player.figure),
                            net::Delivery::Reliable);
        log::info("Client {} controls {} ({})", client, world.entity(player.figure).name(),
                  player.spawned ? "new" : "from the scene");
        players_.emplace(client, std::move(player));
        terrain_.add_client(client);
    }

    void leave(net::ConnectionId client, ConnectedPlayer& player) {
        world::World& world = game_->world();
        const world::Entity figure = world.entity(player.figure);
        game_->unbind_player(figure);
        if (player.spawned) {
            if (world.alive(player.figure)) {
                world.destroy(player.figure);
            }
        } else {
            scene_figure_taken_ = false;
            // Die Figur bleibt stehen, wo sie war.
            if (auto* motion = world.entity(player.figure).get_mut<physics::CharacterMotion>()) {
                motion->move = {};
                motion->run = false;
                motion->crouch = false;
                motion->jump = false;
            }
        }
        terrain_.remove_client(client);
        log::info("Client {} left the game ({} commands)", client,
                  player.commands.stats().processed);
    }

    GameWorld* game_;
    replication::Server* server_;
    world::Entity scene_figure_;
    bool scene_figure_reserved_ = false;
    bool scene_figure_taken_ = false;
    math::DVec3 spawn_;
    input::ActionMap map_;
    u32 map_hash_;
    std::optional<usize> look_;
    std::optional<usize> dig_;
    std::optional<usize> throw_;
    u32 spawned_ = 0;
    std::map<net::ConnectionId, ConnectedPlayer> players_;
    replication::TerrainSender terrain_;
};

} // namespace app
