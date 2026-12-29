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
#include <thread>
#include <vector>

// Dedizierter Server mit Spielwelt (R5.1, NET-02): ohne Fenster und GPU rechnet er über
// app::GameWorld dieselbe Welt wie Sandbox, Editor und --headless, standardmäßig den Spielplatz mit
// Terrain, Physik, Skripten (aus dem Cache) und Automaten der Animation. Ein Bild ist genau ein
// fester Schritt zu 1/60 s; hinkt er hinterher, holt er ohne Pause auf. So hängt das Ergebnis
// nicht von der Uhr ab, und ohne Clients rechnet er bitgleich wie --headless --playground.
//
// Spieler, Befehle (R5.3), Replikation (R5.2) und Terrain (R5.4) stecken seit R5.5 in
// app::ServerSession (apps/common/game_server.cppm), die auch der Listen-Server nutzt; hier
// bleiben Takt, Laden und die feste Spur (--track).
//
// Clients ohne Fenster (--client --headless) und Bots (--bots) stehen ebenfalls hier; die Sandbox
// mit Fenster als Client steht in main.cpp.
//
// Bis R4.6 rechnete --server die Kugeln der Szenen-Demo aus D3 (TD-54, TD-63).
export module sandbox.game_server;

import ngine.core;
import ngine.animation;
import ngine.asset;
import ngine.input;
import ngine.jobs;
import ngine.math;
import ngine.net;
import ngine.physics;
import ngine.platform;
import ngine.profile;
import ngine.reflect;
import ngine.scene;
import ngine.replication;
import ngine.script;
import ngine.world;
import app.game_world;
import app.input_bindings;
import app.player;
import app.prediction;
import app.scripting;
import app.bots;
import app.game_server;
import app.net_client;
import app.playground;
import sandbox.playground;

namespace sandbox {

using namespace ngine;

export struct GameServerOptions {
    // Ohne Angabe läuft der Server, bis man ihn beendet.
    std::optional<u64> frames;
    std::optional<u16> port;
    // Szene relativ zum Asset-Ordner oder als Pfad; ohne Angabe der Spielplatz.
    std::optional<std::string> scene;
    // Die Figur der Szene läuft die feste Spur von --headless --playground (wie ein Client).
    bool track = false;
    bool scripts = true;
    // Weitere Körper auf dem Spielplatz, z. B. 500 für die Messung der Bandbreite (--bodies).
    u32 bodies = 0;
    // Uhr der Szene (R6.4, --time, --timelapse); die Clients übernehmen sie.
    std::optional<f64> time;
    std::optional<f32> timelapse;
    std::optional<f32> fog_density;
    const asset::AssetDatabase* database = nullptr;
    const asset::AssetCache* cache = nullptr;
};

export int run_game_server(const GameServerOptions& options) {
    // Vor der Welt angelegt, damit sie nach deren Skripten endet.
    const std::unique_ptr<script::ScriptRuntime> runtime =
        options.scripts ? app::start_script_runtime() : nullptr;
    app::GameWorld game{{.content = app::sandbox_content(),
                         .database = options.database,
                         .cache = options.cache,
                         .deterministic = true}};
    world::World& world = game.world();
    game.animation().set_rendering(false);
    // Parameter der Automaten für die Clients (R5.2).
    game.animation().set_parameter_sync(animation::ParameterSync::Publish);
    // Skripte aus dem Cache; mit .NET-SDK baut der Server sie vorher, wenn sie veraltet sind.
    // Gewartet wird, damit die Szene ihre Skript-Komponenten kennt.
    if (runtime) {
        game.enable_scripts(*runtime, nullptr,
                            {.watch = false, .wait = true, .role = script::ScriptRole::Server});
    }
    const auto loading = std::chrono::steady_clock::now();
    math::DVec3 spawn{};
    if (options.scene) {
        if (auto loaded = game.load_scene(*options.scene)) {
            log::info("Server: scene {} ({} entries)", *options.scene, *loaded);
        } else {
            log::error("Server: scene {}: {}", *options.scene, loaded.error());
            return 1;
        }
        if (const world::Entity player = app::find_player(world)) {
            spawn = player.get<world::WorldTransform>()->position();
        }
    } else {
        spawn = app::load_playground(game, {}, options.bodies).spawn;
    }
    if ((options.time || options.timelapse) &&
        !scene::set_time_of_day(world, options.time, options.timelapse)) {
        log::warn("Server: the scene has no time of day (TimeOfDay)");
    }
    if (options.fog_density) {
        world.each<scene::Atmosphere>([&](world::Entity entity, scene::Atmosphere& atmosphere) {
            atmosphere.fog_density = *options.fog_density;
            entity.modified<scene::Atmosphere>();
        });
    }
    auto created = app::ServerSession::create(game, spawn, app::InputBindings{}.load());
    if (!created) {
        log::error("{}", created.error());
        return 1;
    }
    app::ServerSession& session = **created;
    const world::Entity scene_figure = session.scene_figure();
    std::optional<PlaygroundTrack> track;
    if (options.track && scene_figure) {
        session.players().reserve_scene_figure();
        track.emplace(game, scene_figure);
    }
    // Gelauscht wird erst nach dem ersten Bild: Es wartet auf Terrain und Kollision um die Figuren
    // (deterministisch, im Debug-Build mehrere Sekunden), und ein Client, der in dieser Zeit
    // verbindet, bekäme keine Antwort.
    const auto listen = [&]() -> bool {
        const auto bound = session.listen(options.port.value_or(app::default_game_port));
        if (!bound) {
            log::error("{}", bound.error());
            return false;
        }
        const std::chrono::duration<f64, std::milli> load_time =
            std::chrono::steady_clock::now() - loading;
        log::info("Server ready on port {}: {} entities, {} bodies, {} replicated components, "
                  "scripts {}, character of the scene {}{}, loaded in {:.0f} ms",
                  *bound, world.entity_count(), game.physics().body_count(),
                  session.schema().size(), game.scripts_running() ? "running" : "off",
                  scene_figure ? scene_figure.name() : std::string_view{"missing"},
                  track ? " (walks the track)" : "", load_time.count());
        // Sofort sichtbar, auch wenn stdout in eine Datei geht: Skripte warten auf diese Zeile.
        log::flush();
        return true;
    };
    if (options.frames && *options.frames == 0 && !listen()) {
        return 1;
    }

    app::TickClock clock;
    const auto apply_track = [&](u64 frame) {
        if (track) {
            track->apply(frame);
        }
    };
    for (u64 frame = 0; !options.frames || frame < *options.frames; ++frame) {
        session.frame(apply_track);
        if (!session.port() && !listen()) {
            return 1;
        }
        // Mit --track rechnet der Server so schnell es geht (Vergleich mit --headless).
        if (!track) {
            clock.wait();
        }
    }
    log::info("Server: {} fixed steps, re-timed {} times", game.simulation().time().tick,
              clock.resets());
    log::info("Checksum of the poses: {:016x}", physics::checksum(world));
    return 0;
}

// Client ohne Fenster (R5.1): schickt pro festem Schritt einen Befehl aus der festen Spur und
// meldet, wo seine Figur steht. Seit R5.2 mit der ganzen Welt als Delta, seit R5.3 mit Vorhersage
// der eigenen Figur über app::GameWorld (Physik im Modus remote), seit R5.5 mit Client-Skripten
// (dieselben Skript-Typen wie der Server, sonst passt das Schema nicht) und als Client des
// Listen-Servers (--host --headless).
class HeadlessClient {
public:
    HeadlessClient(const asset::AssetDatabase* database, const asset::AssetCache* cache,
                   script::ScriptRuntime* runtime, jobs::JobSystem* jobs = nullptr)
        : game_{{.content = app::sandbox_content(),
                 .database = database,
                 .cache = cache,
                 .jobs = jobs}},
          actions_{app::InputBindings{}.load()} {
        game_.animation().set_rendering(false);
        game_.animation().set_parameter_sync(animation::ParameterSync::Follow);
        if (runtime != nullptr) {
            game_.enable_scripts(
                *runtime, nullptr,
                {.watch = false, .wait = true, .role = script::ScriptRole::Client});
        }
        replication::register_types(game_.types());
        schema_ = std::make_unique<replication::Schema>(game_.types());
    }
    HeadlessClient(const HeadlessClient&) = delete;
    HeadlessClient& operator=(const HeadlessClient&) = delete;

    [[nodiscard]] bool connect(const std::string& address) {
        return adopt(app::NetClient::connect(game_.world(), *schema_, address));
    }
    [[nodiscard]] bool connect_local(net::Transport& server) {
        return adopt(app::NetClient::connect_local(game_.world(), *schema_, server));
    }

    // Ein Bild; false bei einem Fehler der Verbindung.
    [[nodiscard]] bool frame(u64 frame) {
        app::NetClient& net = *net_;
        if (auto result = net.poll(); !result) {
            log::error("{}", result.error());
            return false;
        }
        if (net.disconnected()) {
            log::error("No connection to the server");
            return false;
        }
        prediction_->set_figure(net.figure(), net.figure_on_server(), net.client().mirror());
        for (const replication::OwnerState& owner : net.owner_states()) {
            prediction_->handle_owner(owner);
        }
        net.client().mirror().interpolate(1.0 / 60.0);
        net.deliver();
        actions_.begin_frame();
        if (prediction_->figure() != 0) {
            // Die Spur beginnt, sobald die Figur feststeht.
            for (const platform::Event& event : app::scripted_events(track_frame_++)) {
                actions_.handle(event);
            }
        }
        actions_.end_frame(1.0f / 60.0f);
        prediction_->look(actions_);
        (void)game_.update(1.0 / 60.0);
        prediction_->update(1.0f / 60.0f);
        world::World& world = game_.world();
        if (const auto* transform =
                prediction_->figure() != 0
                    ? world.entity(prediction_->figure()).get<world::Transform>()
                    : nullptr) {
            if (!first_) {
                first_ = transform->position;
            }
            last_ = transform->position;
        }
        if (frame % 60 == 59 && first_) {
            log::info(
                "Client: character {:.2f} m from the first state, {} entities mirrored, tick {}",
                math::length(last_ - *first_), net.client().mirror().entity_count(),
                net.client().mirror().last_tick());
        }
        if (frame % 180 == 179) {
            log::info("{}", net.report());
            log::info("{}", app::describe_prediction(prediction_->report()));
        }
        return true;
    }

    // Trennt und prüft: Fehlschlag, wenn keine Figur kam oder sie sich nicht bewegt hat.
    [[nodiscard]] int finish(const std::function<void()>& pump = {}) {
        app::NetClient& net = *net_;
        log::info("Client: {} snapshots applied", net.client().snapshots_applied());
        log::info("{}", net.report());
        log::info("{}", app::describe_prediction(prediction_->report()));
        net.disconnect();
        // Kurz weiterpollen, damit die Trennung beim Server ankommt.
        for (int i = 0; i < 10; ++i) {
            (void)net.poll();
            if (pump) {
                pump();
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{5});
        }
        if (net.figure_on_server() == 0 || !first_) {
            log::error("Got no character from the server");
            return 1;
        }
        const f64 moved = math::length(last_ - *first_);
        if (moved < 1.0) {
            log::error("The character did not move ({:.2f} m)", moved);
            return 1;
        }
        log::info("Client: character walked {:.1f} m (predicted)", moved);
        return 0;
    }

    [[nodiscard]] app::NetClient& net() noexcept {
        return *net_;
    }
    [[nodiscard]] app::GameWorld& game() noexcept {
        return game_;
    }
    [[nodiscard]] const input::ActionMap& actions() const noexcept {
        return actions_.map();
    }

private:
    bool adopt(std::expected<std::unique_ptr<app::NetClient>, std::string> connected) {
        if (!connected) {
            log::error("{}", connected.error());
            return false;
        }
        net_ = std::move(*connected);
        net_->set_scripts(game_.scripts());
        app::NetClient* net = net_.get();
        prediction_ = std::make_unique<app::PlayerPrediction>(
            game_, actions_, [net](std::span<const std::byte> data) { net->send_game(data); });
        prediction_->set_terrain(&net_->terrain());
        return true;
    }

    app::GameWorld game_;
    std::unique_ptr<replication::Schema> schema_;
    input::ActionState actions_;
    // Vor der Vorhersage zerstört, die an der Welt hängt.
    std::unique_ptr<app::PlayerPrediction> prediction_;
    std::unique_ptr<app::NetClient> net_;
    std::optional<math::DVec3> first_;
    math::DVec3 last_{};
    u64 track_frame_ = 0;
};

export int run_game_client(const std::string& address, u64 frames,
                           const asset::AssetDatabase* database, const asset::AssetCache* cache,
                           script::ScriptRuntime* runtime) {
    HeadlessClient client{database, cache, runtime};
    if (!client.connect(address)) {
        return 1;
    }
    app::TickClock clock;
    for (u64 frame = 0; frame < frames; ++frame) {
        if (!client.frame(frame)) {
            return 1;
        }
        clock.wait();
    }
    return client.finish();
}

export struct ListenServerOptions {
    u64 frames = 600;
    std::optional<u16> port;
    const asset::AssetDatabase* database = nullptr;
    const asset::AssetCache* cache = nullptr;
    script::ScriptRuntime* runtime = nullptr;
};

// Listen-Server ohne Fenster (--host --headless, R5.5): Server und Client in einem Prozess mit
// einem Job-System und zwei Skript-Welten; der Client verbindet sich im Speicher und läuft die
// feste Spur. Weitere Clients kommen über UDP (Port, Standard 27020). Misst die Zeit der
// Server-Bilder pro Bild des Hosts.
export int run_listen_server(const ListenServerOptions& options) {
    // Der Client zuerst: Seine Welt besitzt das Job-System, das der Server mitbenutzt.
    HeadlessClient client{options.database, options.cache, options.runtime};
    auto created = app::ListenServer::create(
        {.content = app::sandbox_content(),
         .database = options.database,
         .cache = options.cache,
         .jobs = &client.game().jobs(),
         .runtime = options.runtime,
         .load = [](app::GameWorld& game) { return app::load_playground(game).spawn; },
         .port = options.port.value_or(app::default_game_port),
         .actions = client.actions()});
    if (!created) {
        log::error("{}", created.error());
        return 1;
    }
    app::ListenServer& host = **created;
    // Skripte laut stdout auf diese Zeile wartend (CI).
    log::flush();
    if (!client.connect_local(host.transport())) {
        return 1;
    }
    app::TickClock clock;
    f64 server_ms = 0.0;
    f64 server_max_ms = 0.0;
    for (u64 frame = 0; frame < options.frames; ++frame) {
        const auto start = std::chrono::steady_clock::now();
        (void)host.advance(1.0 / 60.0);
        const f64 ms =
            std::chrono::duration<f64, std::milli>(std::chrono::steady_clock::now() - start)
                .count();
        server_ms += ms;
        server_max_ms = std::max(server_max_ms, ms);
        if (!client.frame(frame)) {
            return 1;
        }
        clock.wait();
    }
    log::info("Listen server: server frames {:.2f} ms on average per host frame, at most {:.2f} "
              "ms; {} client(s), {} entities on the server, {} mirrored",
              server_ms / static_cast<f64>(std::max<u64>(options.frames, 1)), server_max_ms,
              host.session().players().player_count(), host.game().world().entity_count(),
              client.net().client().mirror().entity_count());
    const int result = client.finish([&] { (void)host.advance(1.0 / 60.0); });
    log::info("Checksum of the poses on the server: {:016x}",
              physics::checksum(host.game().world()));
    return result;
}

// count Clients ohne Fenster in einem Prozess (R5.2): messen Bandbreite pro Client. Fehlschlag,
// wenn einer keine Figur bekommt oder getrennt wird.
export int run_bots(const std::string& address, u32 count, u64 frames,
                    const asset::AssetDatabase* database, script::ScriptRuntime* runtime) {
    const input::ActionMap actions = app::InputBindings{}.load();
    std::vector<std::unique_ptr<app::Bot>> bots;
    // Bytes der Schnappschüsse pro Sekunde je Bot, einmal pro Sekunde gemessen.
    std::vector<std::vector<usize>> rates(count);
    for (u32 i = 0; i < count; ++i) {
        auto bot = std::make_unique<app::Bot>(runtime, database, static_cast<u64>(i) * 97, actions);
        if (auto connected = bot->connect(address); !connected) {
            log::error("Bot {}: {}", i + 1, connected.error());
            return 1;
        }
        bots.push_back(std::move(bot));
    }
    app::TickClock clock;
    for (u64 frame = 0; frame < frames; ++frame) {
        for (usize i = 0; i < bots.size(); ++i) {
            app::Bot& bot = *bots[i];
            if (auto result = bot.frame(); !result) {
                log::error("Bot {}: {}", i + 1, result.error());
                return 1;
            }
            if (bot.ready() && frame % 60 == 59) {
                rates[i].push_back(bot.net().client().stats().snapshot_bytes_per_second);
            }
        }
        if (frame % 300 == 299) {
            log::info("Bot 1: {}", bots.front()->net().report());
        }
        clock.wait();
    }
    usize total = 0;
    usize samples = 0;
    usize peak = 0;
    bool ok = true;
    for (usize i = 0; i < bots.size(); ++i) {
        app::NetClient& net = bots[i]->net();
        // Die ersten Sekunden (Beitritt) zählen für den Höchstwert, nicht für den Mittelwert.
        usize sum = 0;
        usize n = 0;
        for (usize s = 0; s < rates[i].size(); ++s) {
            peak = std::max(peak, rates[i][s]);
            if (s >= 2) {
                sum += rates[i][s];
                ++n;
            }
        }
        total += sum;
        samples += n;
        log::info("Bot {}: character {}, {} snapshots, {} entities, {:.1f} KB/s on average; {}",
                  i + 1, net.figure_on_server(), net.client().snapshots_applied(),
                  net.client().mirror().entity_count(),
                  n > 0 ? static_cast<f64>(sum) / static_cast<f64>(n) / 1024.0 : 0.0, net.report());
        if (!net.ready()) {
            log::error("Bot {} got no character", i + 1);
            ok = false;
        }
        net.disconnect();
    }
    for (int i = 0; i < 10; ++i) {
        for (const auto& bot : bots) {
            if (auto result = bot->net().poll(); !result) {
                log::warn("Bot while disconnecting: {}", result.error());
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    log::info("Bots: {} clients, snapshots {:.1f} KB/s on average, at most {:.1f} KB/s per client "
              "(budget 64 KB/s)",
              bots.size(),
              samples > 0 ? static_cast<f64>(total) / static_cast<f64>(samples) / 1024.0 : 0.0,
              static_cast<f64>(peak) / 1024.0);
    return ok ? 0 : 1;
}

} // namespace sandbox
