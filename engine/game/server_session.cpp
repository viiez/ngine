module;

#include <ngine/profile.hpp>

#include <algorithm>
#include <chrono>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

module ngine.game;

import ngine.core;
import ngine.audio;
import ngine.input;
import ngine.math;
import ngine.net;
import ngine.physics;
import ngine.replication;
import ngine.script;
import ngine.scene;
import ngine.terrain;
import ngine.reflect;
import ngine.profile;

namespace ngine::game {

namespace {

// Komponenten, deren Entities jeder Client sieht, egal wie weit weg: Terrain, Sonne und Mond,
// seit R6.4 Tageszeit und Atmosphäre, seit R6.5 der Wind.
std::vector<const reflect::TypeInfo*> global_components(const reflect::TypeRegistry& types) {
    return {&types.get<terrain::Terrain>(), &types.get<scene::DirectionalLight>(),
            &types.get<scene::TimeOfDay>(), &types.get<scene::Atmosphere>(),
            &types.get<scene::Wind>()};
}

} // namespace

std::expected<std::unique_ptr<ServerSession>, std::string>
ServerSession::create(GameWorld& game, math::DVec3 spawn, input::ActionMap actions) {
    auto transport = net::Transport::create();
    if (!transport) {
        return std::unexpected(transport.error());
    }
    return std::unique_ptr<ServerSession>{
        new ServerSession{game, std::move(*transport), spawn, std::move(actions)}};
}

ServerSession::~ServerSession() {
    if (script::ScriptSystem* scripts = game_->scripts()) {
        scripts->bind_net(nullptr);
    }
}

std::expected<u16, std::string> ServerSession::listen(u16 port, net::ListenOn on) {
    auto bound = transport_->listen(port, on);
    if (bound) {
        port_ = *bound;
    }
    return bound;
}

void ServerSession::frame(const std::function<void(u64)>& before_step) {
    NGINE_PROFILE_ZONE("ServerSession::frame");
    const auto start = std::chrono::steady_clock::now();
    received_.clear();
    server_.poll(received_);
    players_.sync_players(server_.clients());
    for (const replication::Received& message : received_) {
        players_.handle(message);
    }
    players_.apply_inputs();
    if (before_step) {
        before_step(frame_);
    }
    game_->steer_players();
    (void)game_->update(1.0 / 60.0);
    players_.track_contacts();
    if (frame_ % 2 == 0) {
        players_.update_focus();
        // Felder replizierter Skripte in ihre Komponenten, damit der Schnappschuss sie sieht.
        if (script::ScriptSystem* scripts = game_->scripts()) {
            scripts->store_fields();
        }
        server_.send_snapshot();
        players_.send_owner_states();
        players_.send_terrain();
        stats_.snapshot_bytes = std::max(stats_.snapshot_bytes, server_.last_snapshot_size());
    }
    const f64 ms =
        std::chrono::duration<f64, std::milli>(std::chrono::steady_clock::now() - start).count();
    stats_.total_ms += ms;
    stats_.max_ms = std::max(stats_.max_ms, ms);
    ++stats_.count;
    if (report_interval_ > 0 && frame_ % report_interval_ == report_interval_ - 1) {
        report();
    }
    ++frame_;
}

void ServerSession::report() {
    const physics::StepStats& stats = game_->physics().stats();
    log::info("Server: fixed step {}, {} client(s), {} entities, {} bodies ({} awake), {} "
              "characters, {} replicated; frame {:.2f} ms on average, at most {:.2f} ms; "
              "snapshot up to {} bytes",
              game_->simulation().time().tick, players_.player_count(),
              game_->world().entity_count(), game_->physics().body_count(), stats.active_bodies,
              stats.characters, server_.entity_count(),
              stats_.count > 0 ? stats_.total_ms / static_cast<f64>(stats_.count) : 0.0,
              stats_.max_ms, stats_.snapshot_bytes);
    if (net_stats_.events > 0 || net_stats_.sounds > 0 || net_stats_.unowned > 0) {
        const f64 seconds = static_cast<f64>(std::max<u64>(stats_.count, 1)) / 60.0;
        log::info("  Scripts: {} events ({:.2f} KB/s), {} sounds ({:.2f} KB/s) to clients, {} to "
                  "characters without a player",
                  net_stats_.events, static_cast<f64>(net_stats_.event_bytes) / 1024.0 / seconds,
                  net_stats_.sounds, static_cast<f64>(net_stats_.sound_bytes) / 1024.0 / seconds,
                  net_stats_.unowned);
    }
    players_.report();
    stats_ = {};
    net_stats_ = {};
}

void ServerSession::send_event(u64 entity, u64 player, std::string_view name, f32 value) {
    const auto message = replication::encode_event(
        {.tick = server_.tick() + 1, .entity = entity, .value = value, .name = std::string{name}});
    const auto deliver = [&](net::ConnectionId client) {
        if (server_.send(client, message, net::Delivery::Reliable)) {
            ++net_stats_.events;
            net_stats_.event_bytes += message.size();
        }
    };
    if (player != 0) {
        const auto client = players_.client_of(player);
        if (!client) {
            ++net_stats_.unowned;
            return;
        }
        deliver(*client);
        return;
    }
    for (const net::ConnectionId client : server_.clients()) {
        if (server_.relevant(client, entity)) {
            deliver(client);
        }
    }
}

void ServerSession::send_sound(u64 sound, std::optional<math::DVec3> position, audio::AudioBus bus,
                               f32 volume, f32 pitch) {
    const auto message = replication::encode_sound({.tick = server_.tick() + 1,
                                                    .sound = sound,
                                                    .position = position,
                                                    .bus = static_cast<u8>(bus),
                                                    .volume = volume,
                                                    .pitch = pitch});
    for (const net::ConnectionId client : server_.clients()) {
        if (position && !server_.near(client, *position, sound_range)) {
            continue;
        }
        if (server_.send(client, message, net::Delivery::Unreliable)) {
            ++net_stats_.sounds;
            net_stats_.sound_bytes += message.size();
        }
    }
}

ServerSession::ServerSession(GameWorld& game, std::unique_ptr<net::Transport> transport,
                             math::DVec3 spawn, input::ActionMap actions)
    : game_{&game}, transport_{std::move(transport)},
      schema_{(replication::register_types(game.types()),
               std::make_unique<replication::Schema>(game.types()))},
      server_{*transport_, game.world(), *schema_}, scene_figure_{find_player(game.world())},
      players_{game, server_, scene_figure_, spawn, std::move(actions)} {
    server_.set_global(global_components(game.types()));
    net_.event = [this](u64 entity, u64 player, std::string_view name, f32 value) {
        send_event(entity, player, name, value);
    };
    net_.sound = [this](u64 sound, std::optional<math::DVec3> position, audio::AudioBus bus,
                        f32 volume, f32 pitch) { send_sound(sound, position, bus, volume, pitch); };
    if (script::ScriptSystem* scripts = game.scripts()) {
        scripts->bind_net(&net_);
    }
}

} // namespace ngine::game
