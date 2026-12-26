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

// ServerSession setzt Transport, Replikation (ADR 0052) und GameServer über einer app::GameWorld
// zusammen; ein Bild des Servers ist genau ein fester Schritt zu 1/60 s. Sie bindet Net.Broadcast,
// Net.Send und Audio.Play der Skripte an die Clients (R5.5).
export module app.game_server:session;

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
import app.game_world;
import app.net_client;
import app.physics;
import app.player;
import app.prediction;
import :shared;
import :players;

namespace app {

using namespace ngine;

// Was ein Bild des Servers gekostet hat, für den Statusbericht.
export struct ServerFrameStats {
    f64 total_ms = 0.0;
    f64 max_ms = 0.0;
    u64 count = 0;
    usize snapshot_bytes = 0;
};

// Ereignisse und Einmal-Klänge der Skripte (R5.5), seit dem letzten Statusbericht.
export struct ServerNetStats {
    u64 events = 0;
    usize event_bytes = 0;
    u64 sounds = 0;
    usize sound_bytes = 0;
    // Net.Send an eine Figur, die keinem Spieler gehört.
    u64 unowned = 0;
};

// Hörweite eines Einmal-Klangs vom Server in Metern (Reichweite der Effekte).
export inline constexpr f64 sound_range = 50.0;

// Transport, Replikation und Spieler über einer Spielwelt (R5.5). Gehört dem Thread der Welt.
export class ServerSession {
public:
    // game muss die Sitzung überleben und ihre Szene schon geladen haben; Skripte sind dann schon
    // angemeldet, die Typen der Replikation kommen hier dazu (Schema wie beim Client). spawn ist
    // der Startpunkt neuer Figuren. actions sind die Aktionen der Clients (InputBindings::load()):
    // Befehle einer Belegung mit anderen Aktionen lehnt der Server ab.
    [[nodiscard]] static std::expected<std::unique_ptr<ServerSession>, std::string>
    create(GameWorld& game, math::DVec3 spawn,
           input::ActionMap actions = input::ActionMap::standard()) {
        auto transport = net::Transport::create();
        if (!transport) {
            return std::unexpected(transport.error());
        }
        return std::unique_ptr<ServerSession>{
            new ServerSession{game, std::move(*transport), spawn, std::move(actions)}};
    }

    ServerSession(const ServerSession&) = delete;
    ServerSession& operator=(const ServerSession&) = delete;
    ~ServerSession() {
        if (script::ScriptSystem* scripts = game_->scripts()) {
            scripts->bind_net(nullptr);
        }
    }

    // Nimmt Clients über UDP an (0 wählt einen freien Port). Verbindungen im Speicher
    // (Transport::connect_local) gehen auch ohne.
    [[nodiscard]] std::expected<u16, std::string>
    listen(u16 port, net::ListenOn on = net::ListenOn::AllAddresses) {
        auto bound = transport_->listen(port, on);
        if (bound) {
            port_ = *bound;
        }
        return bound;
    }
    [[nodiscard]] std::optional<u16> port() const noexcept {
        return port_;
    }

    // Ein Bild des Servers, genau ein fester Schritt: Nachrichten und Spieler, Befehle,
    // before_step (z. B. die feste Spur der Figur der Szene), Steuerung, Schritt, mit 30 Hz
    // Schnappschüsse, Stand der Figuren und Terrain. Danach, wenn fällig, ein Statusbericht.
    void frame(const std::function<void(u64)>& before_step = {}) {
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
            std::chrono::duration<f64, std::milli>(std::chrono::steady_clock::now() - start)
                .count();
        stats_.total_ms += ms;
        stats_.max_ms = std::max(stats_.max_ms, ms);
        ++stats_.count;
        if (report_interval_ > 0 && frame_ % report_interval_ == report_interval_ - 1) {
            report();
        }
        ++frame_;
    }

    // Bilder zwischen zwei Statusberichten (Vorgabe 300, also 5 s), 0: keine.
    void set_report_interval(u64 frames) noexcept {
        report_interval_ = frames;
    }

    // Statusbericht ins Log; setzt die Zeiten zurück.
    void report() {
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
            log::info(
                "  Scripts: {} events ({:.2f} KB/s), {} sounds ({:.2f} KB/s) to clients, {} to "
                "characters without a player",
                net_stats_.events, static_cast<f64>(net_stats_.event_bytes) / 1024.0 / seconds,
                net_stats_.sounds, static_cast<f64>(net_stats_.sound_bytes) / 1024.0 / seconds,
                net_stats_.unowned);
        }
        players_.report();
        stats_ = {};
        net_stats_ = {};
    }

    // Was die Skripte seit dem letzten Statusbericht an Clients geschickt haben.
    [[nodiscard]] const ServerNetStats& net_stats() const noexcept {
        return net_stats_;
    }

    // Net.Broadcast (player 0) und Net.Send der Skripte: an Clients, die die Entity kennen, bzw.
    // an den Spieler der Figur player. Zugestellt im Takt des nächsten Schnappschusses.
    void send_event(u64 entity, u64 player, std::string_view name, f32 value) {
        const auto message = replication::encode_event({.tick = server_.tick() + 1,
                                                        .entity = entity,
                                                        .value = value,
                                                        .name = std::string{name}});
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

    // Audio.Play der Skripte ohne Audio-Gerät: an Clients in Hörweite, ohne Ort an alle.
    void send_sound(u64 sound, std::optional<math::DVec3> position, audio::AudioBus bus, f32 volume,
                    f32 pitch) {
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

    [[nodiscard]] u64 frames() const noexcept {
        return frame_;
    }
    [[nodiscard]] GameServer& players() noexcept {
        return players_;
    }
    [[nodiscard]] const GameServer& players() const noexcept {
        return players_;
    }
    [[nodiscard]] replication::Server& server() noexcept {
        return server_;
    }
    [[nodiscard]] const replication::Schema& schema() const noexcept {
        return *schema_;
    }
    [[nodiscard]] net::Transport& transport() noexcept {
        return *transport_;
    }
    [[nodiscard]] GameWorld& game() noexcept {
        return *game_;
    }
    [[nodiscard]] world::Entity scene_figure() const noexcept {
        return scene_figure_;
    }

private:
    ServerSession(GameWorld& game, std::unique_ptr<net::Transport> transport, math::DVec3 spawn,
                  input::ActionMap actions)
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
                            f32 volume,
                            f32 pitch) { send_sound(sound, position, bus, volume, pitch); };
        if (script::ScriptSystem* scripts = game.scripts()) {
            scripts->bind_net(&net_);
        }
    }

    GameWorld* game_;
    std::unique_ptr<net::Transport> transport_;
    std::unique_ptr<replication::Schema> schema_;
    replication::Server server_;
    world::Entity scene_figure_;
    GameServer players_;
    std::optional<u16> port_;
    std::vector<replication::Received> received_;
    u64 frame_ = 0;
    u64 report_interval_ = 300;
    ServerFrameStats stats_;
    ServerNetStats net_stats_;
    script::ScriptNet net_;
};

} // namespace app
