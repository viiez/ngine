module;

#include <algorithm>
#include <chrono>
#include <expected>
#include <format>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Misst das Bild eines Spiels, wie es der Host sieht (R7.3, L7): Listen-Server und Client mit
// Vorhersage in einem Prozess, C#-Skripte in beiden Welten, Klang über das Null-Gerät und die Szene
// im Renderer. Die eigene Figur läuft die feste Spur der Bots, die übrigen Spieler sind Bots über
// UDP auf localhost. Jeder Frame:
//
//   1. Die Bots wenden an, was der Server geschickt hat, und schicken Befehle. Das gehört nicht zum
//      Frame (outside_frame()), und die Uhr des Spiels steht so lange.
//   2. Eingaben, fällige Bilder des Servers, Schnappschüsse, feste Schritte, Animation und Klang,
//   in
//      derselben Reihenfolge wie im Fenster der Sandbox
//   3. Zeichnen (run_subject())
//
// Das Spiel folgt immer der Uhr. Ohne .NET läuft die Messung ohne Skripte und heißt auch so, damit
// ein Vergleich die beiden nicht verwechselt.
export module benchmark.host_run;

import ngine.audio;
import ngine.core;
import ngine.game;
import ngine.input;
import ngine.math;
import ngine.net;
import ngine.platform;
import ngine.render;
import ngine.rhi;
import ngine.script;
import app.bots;
import app.model_scene;
import app.playground;
import app.scripting;
import benchmark.display;
import benchmark.path;
import benchmark.report;
import benchmark.runner;
import benchmark.schedule;
import benchmark.server;
import benchmark.server_run;

namespace benchmark {

using namespace ngine;

namespace {

constexpr f64 tick = 1.0 / 60.0;
// Wie der Listen-Server: Wer weiter zurückliegt, holt nicht alles nach.
constexpr f64 max_ticks_per_frame = 4.0;
constexpr std::chrono::seconds join_timeout{60};

// Zählt fällige feste Schritte aus der Zeit der Frames.
class Ticks {
public:
    [[nodiscard]] u32 advance(f64 dt) {
        pending_ = std::min(pending_ + dt / tick, max_ticks_per_frame);
        const auto due = static_cast<u32>(pending_);
        pending_ -= due;
        return due;
    }

private:
    f64 pending_ = 0.0;
};

class HostSubject final : public Subject {
public:
    // runtime darf fehlen (ohne Skripte). device, runtime und config müssen es überleben.
    [[nodiscard]] static std::expected<std::unique_ptr<HostSubject>, std::string>
    create(rhi::Device& device, script::ScriptRuntime* runtime, const ServerDesc& desc,
           const RunConfig& config) {
        std::unique_ptr<HostSubject> subject{new HostSubject{device, runtime, config}};
        auto scene = app::ModelScene::create_client(
            device, subject_format,
            {.database = config.database,
             .loading = {.cache = config.cache, .cook = {}, .cook_image = {}}});
        if (!scene) {
            return std::unexpected(scene.error());
        }
        subject->scene_ = *std::move(scene);
        app::ModelScene& client = *subject->scene_;
        client.renderer().apply_settings(config.settings);
        client.enable_audio(subject->audio_);
        if (runtime != nullptr) {
            client.enable_scripts(
                *runtime, &subject->actions_,
                {.watch = false, .wait = true, .role = script::ScriptRole::Client});
        }
        auto server = game::ListenServer::create(
            {.content = app::sandbox_content(),
             .database = config.database,
             .cache = config.cache,
             .jobs = &client.game().jobs(),
             .runtime = runtime,
             .load = [&desc](game::GameWorld& game) { return load_server_scene(game, desc); },
             .port = {},
             .actions = subject->actions_.map()});
        if (!server) {
            return std::unexpected(server.error());
        }
        subject->server_ = *std::move(server);
        subject->server_->session().set_report_interval(0);
        const auto port = subject->server_->session().listen(0, net::ListenOn::Localhost);
        if (!port) {
            return std::unexpected(port.error());
        }
        subject->address_ = std::format("127.0.0.1:{}", *port);
        auto session = game::ClientSession::connect_local(client.game(), subject->actions_,
                                                          subject->server_->transport());
        if (!session) {
            return std::unexpected(session.error());
        }
        subject->session_ = *std::move(session);
        subject->session_->set_audio(client.audio());
        return subject;
    }

    void finish_loading() override {
        const app::LoadReport report = scene_->load_all(*device_);
        if (report.failed > 0) {
            log::warn("Benchmark: {} of {} models are missing", report.failed, report.models);
        }
    }

    // load Spieler, der Host eingeschlossen. Wartet, bis alle ihre Figur haben und das Terrain um
    // die eigene da ist.
    [[nodiscard]] std::expected<void, std::string> begin_run(f64 load) override {
        const auto players = static_cast<usize>(load);
        bots_.resize(std::min(bots_.size(), players - 1));
        while (bots_.size() + 1 < players) {
            // Versatz auf der Spur wie bei --bots: 97 und die Länge der Spur sind teilerfremd.
            auto bot = std::make_unique<app::Bot>(runtime_, config_->database,
                                                  u64{bots_.size() + 1} * 97, actions_.map());
            if (auto connected = bot->connect(address_); !connected) {
                return connected;
            }
            bots_.push_back(std::move(bot));
        }
        const auto deadline = Clock::now() + join_timeout;
        game::TickClock clock;
        while (!joined(players)) {
            if (Clock::now() > deadline) {
                return std::unexpected(std::format("Not all {} players got a character", players));
            }
            if (auto played = run_bots(1); !played) {
                return played;
            }
            if (auto played = play(static_cast<f32>(tick)); !played) {
                return played;
            }
            // Sonst lädt das Terrain des Clients erst beim Zeichnen.
            scene_->wait_for_terrain();
            clock.wait();
        }
        frame_start_ = Clock::now();
        return {};
    }

    [[nodiscard]] std::expected<Update, std::string> update(f64 /*time*/) override {
        const f64 dt = ms_since(frame_start_) * 1e-3;
        std::expected<void, std::string> played;
        Update result;
        result.excluded_ms = outside_frame([&] { played = run_bots(bot_ticks_.advance(dt)); });
        frame_start_ = Clock::now();
        if (played) {
            played = play(static_cast<f32>(dt));
        }
        if (!played) {
            return std::unexpected(played.error());
        }
        return result;
    }

    void add_passes(render::RenderGraph& graph, render::TextureHandle target,
                    f64 /*time*/) override {
        scene_->add_passes(graph, target);
    }
    [[nodiscard]] render::Renderer& renderer() override {
        return scene_->renderer();
    }
    [[nodiscard]] f64 reached() override {
        return static_cast<f64>(server_->session().players().player_count());
    }

private:
    HostSubject(rhi::Device& device, script::ScriptRuntime* runtime, const RunConfig& config)
        : device_{&device}, runtime_{runtime}, config_{&config} {}

    // Ein Bild des Spiels, dt Sekunden nach dem vorigen.
    [[nodiscard]] std::expected<void, std::string> play(f32 dt) {
        actions_.begin_frame();
        for (u32 due = track_ticks_.advance(dt); due > 0; --due) {
            for (const platform::Event& event : app::scripted_events(track_frame_)) {
                actions_.handle(event);
            }
            track_frame_ = (track_frame_ + 1) % app::track_length;
        }
        actions_.end_frame(dt);
        static_cast<void>(server_->advance(dt));
        if (auto received = session_->receive(dt); !received) {
            return received;
        }
        session_->simulate(
            dt, [&] { scene_->update_predicted(dt, session_->figure(), session_->server_time()); });
        return {};
    }

    [[nodiscard]] std::expected<void, std::string> run_bots(u32 ticks) {
        for (u32 i = 0; i < ticks; ++i) {
            for (const auto& bot : bots_) {
                if (auto result = bot->frame(); !result) {
                    return result;
                }
            }
        }
        return {};
    }

    [[nodiscard]] bool joined(usize players) {
        return session_->net().ready() && session_->net().terrain().complete() &&
               server_->session().players().player_count() == players &&
               std::ranges::all_of(bots_, [](const auto& bot) { return bot->ready(); });
    }

    rhi::Device* device_;
    script::ScriptRuntime* runtime_;
    const RunConfig* config_;
    // Null-Gerät im Takt der Uhr: mischt wie ein echtes, nur hört man nichts.
    audio::AudioEngine audio_{{.mode = audio::DeviceMode::Null}};
    input::ActionState actions_{input::ActionMap::standard()};
    std::unique_ptr<app::ModelScene> scene_;
    std::unique_ptr<game::ListenServer> server_;
    std::string address_;
    std::unique_ptr<game::ClientSession> session_;
    std::vector<std::unique_ptr<app::Bot>> bots_;
    Ticks track_ticks_;
    Ticks bot_ticks_;
    u64 track_frame_ = 0;
    Clock::time_point frame_start_ = Clock::now();
};

} // namespace

// Misst das Spielen als Host nach desc und config; name steht im Bericht. display darf fehlen (ohne
// Fenster).
export [[nodiscard]] std::expected<StressResult, std::string>
run_host(rhi::Device& device, Display* display, std::string_view name, const ServerDesc& desc,
         RunConfig config) {
    const auto load_start = Clock::now();
    const Realtime realtime;
    config.time_base = &realtime;
    const std::unique_ptr<script::ScriptRuntime> runtime = app::start_script_runtime();
    const std::string full_name =
        runtime ? std::string{name} : std::format("{}-without-scripts", name);
    const auto subject = HostSubject::create(device, runtime.get(), desc, config);
    if (!subject) {
        return std::unexpected(subject.error());
    }
    auto measured = run_subject(device, display, **subject,
                                {.name = full_name,
                                 .title = desc.title,
                                 .duration = desc.stress.seconds,
                                 .stress = &desc.stress,
                                 .load_start = load_start},
                                config);
    if (!measured) {
        return std::unexpected(measured.error());
    }
    return split_stages(*std::move(measured), desc.title, desc.stress, config.rules.runs);
}

} // namespace benchmark
