module;

#include <ngine/profile.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

module ngine.game;

import ngine.core;
import ngine.input;
import ngine.math;
import ngine.net;
import ngine.physics;
import ngine.replication;
import ngine.world;
import ngine.terrain;
import ngine.profile;

namespace ngine::game {

void GameServer::sync_players(std::span<const net::ConnectionId> clients) {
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

void GameServer::handle(const replication::Received& message) {
    const auto found = players_.find(message.connection);
    if (found == players_.end()) {
        return;
    }
    Player& player = found->second;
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

void GameServer::apply_inputs() {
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
        player.actions->apply(player.latest);
        if (const auto& on_command = game_->content().on_command) {
            on_command(*game_, game_->world().entity(player.figure), *player.actions);
        }
    }
}

void GameServer::track_contacts() {
    for (auto& [client, player] : players_) {
        const auto snapshot = game_->physics().character_snapshot(player.figure);
        if (snapshot && snapshot->touching) {
            player.touch_steps = 15;
        } else if (player.touch_steps > 0) {
            --player.touch_steps;
        }
    }
}

void GameServer::send_owner_states() {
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
        (void)server_->send(client, replication::encode_owner(state), net::Delivery::Unreliable);
    }
}

void GameServer::send_terrain() {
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

void GameServer::update_focus() {
    for (const auto& [client, player] : players_) {
        const world::Entity figure = game_->world().entity(player.figure);
        const auto* transform = figure ? figure.get<world::WorldTransform>() : nullptr;
        server_->set_focus(client, transform != nullptr ? std::optional{transform->position()}
                                                        : std::nullopt);
    }
}

u64 GameServer::figure_of(net::ConnectionId client) const {
    const auto found = players_.find(client);
    return found != players_.end() ? found->second.figure : 0;
}

std::optional<net::ConnectionId> GameServer::client_of(u64 figure) const {
    for (const auto& [client, player] : players_) {
        if (player.figure == figure) {
            return client;
        }
    }
    return std::nullopt;
}

void GameServer::report() const {
    for (const auto& [client, player] : players_) {
        const world::Entity figure = game_->world().entity(player.figure);
        const auto* transform = figure ? figure.get<world::Transform>() : nullptr;
        const math::DVec3 at = transform != nullptr ? transform->position - spawn_ : math::DVec3{};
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
            player.messages, player.rejected, player.limited, commands.processed, commands.repeated,
            commands.idle, commands.dropped, commands.overflow, player.commands.size(),
            static_cast<f64>(stats.bytes_per_second) / 1024.0, stats.last_bytes, stats.entities,
            stats.waiting, stats.full, terrain.chunks, static_cast<f64>(terrain.bytes) / 1024.0,
            static_cast<f64>(terrain.join_bytes) / 1024.0,
            terrain.complete ? "" : " (surroundings incomplete)", terrain.pending,
            terrain.rejected);
    }
}

void GameServer::join(net::ConnectionId client) {
    Player player;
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

void GameServer::leave(net::ConnectionId client, Player& player) {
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
    log::info("Client {} left the game ({} commands)", client, player.commands.stats().processed);
}

} // namespace ngine::game
