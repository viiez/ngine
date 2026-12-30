module;

#include <algorithm>
#include <array>
#include <chrono>
#include <expected>
#include <format>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Messung des Server-Benchmarks (R7.2): ein Server mit Spielwelt ohne Fenster und GPU, wie ihn die
// Sandbox mit --server startet, und seine Spieler als Bots (app.bots) über UDP auf localhost im
// selben Prozess und Thread. Je Tick:
//
//   1. Alle Bots wenden an, was der Server geschickt hat, und schicken einen Befehl (nicht
//   gemessen)
//   2. ServerSession::frame(): Nachrichten, Eingaben, Physik, Schnappschüsse. Seine Dauer ist die
//      Bildzeit des Berichts, die Abschnitte (ngine.profile) sind nur in dieser Zeit an.
//   3. Warten bis zum nächsten sechzigstel einer Sekunde
//
// Die Stufen laufen nacheinander auf demselben Server, neue Spieler kommen dazu. Alle starten am
// selben Ort und bleiben in Sichtweite: Jeder bekommt jeden, der teuerste Fall für die
// Replikation. Der Server läuft ohne Skripte und ohne Statusbericht im Log.
export module benchmark.server_run;

import ngine.animation;
import ngine.asset;
import ngine.core;
import ngine.game;
import ngine.math;
import ngine.net;
import ngine.platform;
import ngine.profile;
import ngine.replication;
import ngine.world;
import app.bots;
import app.playground;
import benchmark.heap;
import benchmark.path;
import benchmark.record;
import benchmark.report;
import benchmark.rules;
import benchmark.server;
import benchmark.stress;

namespace benchmark {

using namespace ngine;

export struct ServerRunConfig {
    const asset::AssetDatabase* database = nullptr;
    const asset::AssetCache* cache = nullptr;
    Rules rules;
    // Ticks vor jedem Lauf, die nicht zählen: Ein Beitritt schickt die ganze Welt auf einmal.
    u32 settle_ticks = 120;
};

// Lädt die Szene des Servers und liefert den Startpunkt neuer Figuren: dort steht die Figur der
// Szene.
export [[nodiscard]] std::expected<math::DVec3, std::string>
load_server_scene(game::GameWorld& game, const ServerDesc& desc) {
    if (auto loaded = game.load_scene(desc.scene); !loaded) {
        return std::unexpected(loaded.error());
    }
    const world::Entity player = game::find_player(game.world());
    const auto* transform = player ? player.get<world::WorldTransform>() : nullptr;
    return transform != nullptr ? transform->position() : math::DVec3{};
}

namespace {

using Clock = std::chrono::steady_clock;

constexpr u32 ticks_per_second = 60;
// So weit muss eine Figur in einem Lauf vom Anfang wegkommen, damit ihr Spieler als bewegt zählt.
constexpr f64 moving_distance = 1.0;
constexpr std::chrono::seconds join_timeout{60};

f64 ms_since(Clock::time_point start) {
    return std::chrono::duration<f64, std::milli>(Clock::now() - start).count();
}

class ServerBench {
public:
    [[nodiscard]] static std::expected<std::unique_ptr<ServerBench>, std::string>
    create(const ServerDesc& desc, const asset::AssetDatabase* database,
           const asset::AssetCache* cache) {
        std::unique_ptr<ServerBench> bench{new ServerBench{database, cache}};
        game::GameWorld& game = bench->game_;
        game.animation().set_rendering(false);
        game.animation().set_parameter_sync(animation::ParameterSync::Publish);
        const auto spawn = load_server_scene(game, desc);
        if (!spawn) {
            return std::unexpected(spawn.error());
        }
        auto session = game::ServerSession::create(game, *spawn);
        if (!session) {
            return std::unexpected(session.error());
        }
        bench->session_ = *std::move(session);
        bench->session_->set_report_interval(0);
        // Das erste Bild wartet auf Terrain und Kollision um die Figuren.
        bench->session_->frame();
        const auto port = bench->session_->listen(0, net::ListenOn::Localhost);
        if (!port) {
            return std::unexpected(port.error());
        }
        bench->address_ = std::format("127.0.0.1:{}", *port);
        return bench;
    }

    // Neue Spieler, bis es count sind, und warten, bis jeder seine Figur hat.
    [[nodiscard]] std::expected<void, std::string> add_players(u32 count) {
        while (bots_.size() < count) {
            // Versatz auf der Spur wie bei --bots: 97 und die Länge der Spur sind teilerfremd.
            auto bot = std::make_unique<app::Bot>(nullptr, nullptr, u64{bots_.size()} * 97);
            if (auto connected = bot->connect(address_); !connected) {
                return connected;
            }
            bots_.push_back(std::move(bot));
        }
        const auto deadline = Clock::now() + join_timeout;
        while (!std::ranges::all_of(bots_, [](const auto& bot) { return bot->ready(); })) {
            if (Clock::now() > deadline) {
                return std::unexpected(std::format("Not all {} players got a character", count));
            }
            if (auto ticked = tick(); !ticked) {
                return std::unexpected(ticked.error());
            }
        }
        return {};
    }

    // Lässt den Server ticks Bilder lang ohne Messung laufen.
    [[nodiscard]] std::expected<void, std::string> run(u32 ticks) {
        for (u32 i = 0; i < ticks; ++i) {
            if (auto ticked = tick(); !ticked) {
                return std::unexpected(ticked.error());
            }
        }
        return {};
    }

    // Misst einen Lauf über ticks Bilder.
    [[nodiscard]] std::expected<Run, std::string> measure(u32 ticks) {
        RunRecorder recorder{ticks, true};
        const std::vector<math::DVec3> start = positions();
        std::vector<bool> moved(start.size(), false);
        NetLoad net;
        u32 late = 0;
        u32 samples = 0;
        for (u32 i = 0; i < ticks; ++i) {
            const auto ticked = tick();
            if (!ticked) {
                return std::unexpected(ticked.error());
            }
            recorder.add_frame(CameraPose{}, std::span{sections_}.first(ticked->sections),
                               ticked->allocations);
            recorder.set_frame_time(i, ticked->ms);
            late += ticked->on_time ? 0u : 1u;
            // Der Transport mittelt über rund eine Sekunde.
            if ((i + 1) % ticks_per_second != 0 && i + 1 != ticks) {
                continue;
            }
            for (const auto& bot : bots_) {
                const replication::ClientStats stats = bot->net().client().stats();
                net.to_player += static_cast<f64>(stats.receive_bytes_per_second);
                net.to_player_peak =
                    std::max(net.to_player_peak, static_cast<f64>(stats.receive_bytes_per_second));
                net.from_player += static_cast<f64>(stats.send_bytes_per_second);
                ++samples;
            }
            const std::vector<math::DVec3> now = positions();
            for (usize p = 0; p < std::min(now.size(), start.size()); ++p) {
                moved[p] = moved[p] || math::length(now[p] - start[p]) > moving_distance;
            }
        }
        recorder.note_reached(static_cast<f64>(std::ranges::count(moved, true)));
        recorder.note_ram(platform::process_memory().resident_bytes);
        Run run = recorder.finish();
        // Ohne Kamera gibt es keine Prüfsumme.
        run.camera_hash = 0;
        net.to_player /= std::max(samples, 1u);
        net.from_player /= std::max(samples, 1u);
        net.entities = static_cast<f64>(session_->server().entity_count());
        net.late = static_cast<f64>(late) / std::max(ticks, 1u);
        run.net = net;
        return run;
    }

private:
    struct Tick {
        f64 ms = 0.0;
        // Zeiten je Abschnitt in sections_.
        u32 sections = 0;
        bool on_time = true;
        // Anforderungen auf dem Heap, alle Threads.
        u64 allocations = 0;
    };

    ServerBench(const asset::AssetDatabase* database, const asset::AssetCache* cache)
        : game_{{.content = app::sandbox_content(),
                 .database = database,
                 .cache = cache,
                 .deterministic = true}} {}

    [[nodiscard]] std::expected<Tick, std::string> tick() {
        for (usize i = 0; i < bots_.size(); ++i) {
            if (auto result = bots_[i]->frame(); !result) {
                return std::unexpected(std::format("Player {}: {}", i + 1, result.error()));
            }
        }
        Tick tick;
        static_cast<void>(profile::take_section_times(sections_));
        profile::set_sections_enabled(true);
        const u64 allocations = process_allocations();
        const auto start = Clock::now();
        session_->frame();
        tick.ms = ms_since(start);
        tick.allocations = process_allocations() - allocations;
        profile::set_sections_enabled(false);
        tick.sections = profile::take_section_times(sections_);
        tick.on_time = clock_.wait();
        return tick;
    }

    // Lage der Figur jedes Spielers.
    [[nodiscard]] std::vector<math::DVec3> positions() {
        std::vector<math::DVec3> result;
        const auto clients = session_->server().clients();
        result.reserve(clients.size());
        for (const auto client : clients) {
            const world::Entity figure =
                game_.world().entity(session_->players().figure_of(client));
            const auto* transform = figure ? figure.get<world::Transform>() : nullptr;
            result.push_back(transform != nullptr ? transform->position : math::DVec3{});
        }
        return result;
    }

    game::GameWorld game_;
    std::unique_ptr<game::ServerSession> session_;
    std::string address_;
    // Enden vor dem Server, mit dem sie verbunden sind.
    std::vector<std::unique_ptr<app::Bot>> bots_;
    game::TickClock clock_;
    std::array<profile::SectionTime, profile::max_sections> sections_{};
};

} // namespace

// Misst einen Server nach desc und config; name steht im Bericht.
export [[nodiscard]] std::expected<StressResult, std::string>
run_server(std::string_view name, const ServerDesc& desc, const ServerRunConfig& config) {
    const auto load_start = Clock::now();
    auto created = ServerBench::create(desc, config.database, config.cache);
    if (!created) {
        return std::unexpected(created.error());
    }
    ServerBench& bench = **created;
    SceneResult measured{.scene = std::string{name}, .runs = {}, .load_ms = ms_since(load_start)};
    const auto ticks_of = [](f64 seconds) {
        return std::max(1u, static_cast<u32>(seconds * ticks_per_second));
    };
    const u32 ticks = ticks_of(desc.stress.seconds);
    for (usize stage = 0; stage < desc.stress.stages.size(); ++stage) {
        const auto players = static_cast<u32>(desc.stress.stages[stage]);
        log::info("Benchmark: {} with {} players", name, players);
        if (auto joined = bench.add_players(players); !joined) {
            return std::unexpected(joined.error());
        }
        if (stage == 0 && config.rules.warmup_seconds > 0.0) {
            if (auto warm = bench.run(ticks_of(config.rules.warmup_seconds)); !warm) {
                return std::unexpected(warm.error());
            }
        }
        for (u32 run = 0; run < config.rules.runs; ++run) {
            if (auto settled = bench.run(config.settle_ticks); !settled) {
                return std::unexpected(settled.error());
            }
            auto result = bench.measure(ticks);
            if (!result) {
                return std::unexpected(result.error());
            }
            measured.runs.push_back(*std::move(result));
        }
    }
    return split_stages(std::move(measured), desc.title, desc.stress, config.rules.runs);
}

} // namespace benchmark
