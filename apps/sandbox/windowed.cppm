module;

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <variant>

// Sandbox mit Fenster (seit R6.1 aus main.cpp): Kugelraster, Modell, Spielplatz, Voxel-Demo und
// Client bzw. Listen-Server mit dem Fenster „Netzwerk“.
export module sandbox.windowed;

import ngine.core;
import ngine.filesystem;
import ngine.render;
import ngine.rhi;
import ngine.rhi.vulkan;
import ngine.shaders;
import ngine.profile;
import sandbox.options;
import sandbox.jobs_demo;
import sandbox.scene_demo;
import sandbox.frame_stats;
import sandbox.voxel_demo;
import sandbox.model_demo;
import app.model_scene;
import app.paths;
import app.input_bindings;
import app.player;
import app.prediction;
import ngine.input;
import ngine.asset;
import sandbox.script_demo;
import sandbox.net_demo;
import sandbox.game_server;
import app.net_client;
import app.game_server;
import ngine.net;
import ngine.replication;
import ngine.world;
import ngine.math;
import ngine.physics;
import ngine.editor_ui;
import sandbox.playground;
import sandbox.animation_bench;
import sandbox.audio_bench;
import ngine.audio;
import app.scripting;
import ngine.script;
import ngine.voxel;
#if NGINE_WITH_WINDOW
import ngine.platform;
#endif

namespace sandbox {

#if NGINE_WITH_WINDOW

namespace {

// Fenster „Netzwerk“ des Clients (R5.2, seit R5.3 mit der Vorhersage, seit R5.5 mit Ereignissen
// und als Listen-Server mit den Spielern des Servers).
void network_window(const app::NetClient& net, const app::PredictionReport& prediction,
                    app::ListenServer* host) {
    namespace ui = ngine::editor_ui;
    if (!ui::begin_window("Netzwerk")) {
        ui::end_window();
        return;
    }
    const ngine::replication::ClientStats stats = net.client().stats();
    const ngine::net::NetworkConditions simulated = ngine::net::Transport::simulated();
    ui::text(std::format("Server {}", net.address()));
    ui::text(std::format("Ping {} ms, Verlust {}", stats.ping_ms,
                         stats.loss >= 0.0f ? std::format("{:.1f} %", stats.loss * 100.0f)
                                            : std::string{"?"}));
    if (simulated.lag_ms > 0 || simulated.loss_percent > 0.0f) {
        ui::text_colored({1.0f, 0.8f, 0.3f, 1.0f},
                         std::format("Simuliert: +{} ms, {:.1f} % Verlust", simulated.lag_ms,
                                     simulated.loss_percent));
    }
    ui::text(std::format("Empfangen {:.1f} KB/s, gesendet {:.1f} KB/s",
                         stats.receive_bytes_per_second / 1024.0f,
                         stats.send_bytes_per_second / 1024.0f));
    ui::separator();
    ui::text(std::format("Schnappschüsse {}/s, {:.1f} KB/s", stats.snapshots_per_second,
                         static_cast<double>(stats.snapshot_bytes_per_second) / 1024.0));
    ui::text(std::format("Größe zuletzt {} B, höchstens {} B", stats.last_snapshot_bytes,
                         stats.largest_snapshot_bytes));
    ui::text(std::format("Entities {}, interpoliert {}", net.client().mirror().entity_count(),
                         stats.mirror.interpolated));
    ui::text(std::format("Puffer {:.1f} Ticks ({:.0f} ms)", stats.mirror.buffer_ticks,
                         stats.mirror.buffer_ticks * 1000.0 / ngine::replication::snapshot_rate));
    ui::text(std::format("Ohne Basis {}, zu spät {}, weitergerechnet {}", stats.mirror.missing_base,
                         stats.mirror.stale, stats.mirror.extrapolated));
    ui::separator();
    const ngine::replication::PredictionStats& predictor = prediction.predictor;
    ui::text(std::format("Korrekturen {} ({} pro Minute), zuletzt {:.1f} cm", predictor.corrections,
                         prediction.corrections_per_minute, predictor.last_correction * 100.0));
    ui::text(std::format("  pro Minute: {} frei, {} an Körpern, {} in der Luft",
                         prediction.minute.free, prediction.minute.bodies, prediction.minute.air));
    ui::text(std::format("  insgesamt: {} frei, {} an Körpern, {} in der Luft, {} beim Laden",
                         prediction.causes.free, prediction.causes.bodies, prediction.causes.air,
                         prediction.causes.loading));
    ui::text(std::format("Abweichung {:.2f} cm, neu gerechnet {} Schritte ({:.2f} ms)",
                         predictor.last_error * 100.0, predictor.replayed, prediction.replay_ms));
    ui::text(std::format("Befehle voraus {}, beim Server {} (Mittel {:.1f})", predictor.pending,
                         prediction.server_queue, prediction.server_queue_average));
    ui::text(std::format("Takt {:+.1f} %, Versatz {:.1f} cm", (prediction.rate - 1.0f) * 100.0f,
                         prediction.smoothing * 100.0f));
    ui::separator();
    // Terrain übers Netz (R5.4).
    const ngine::replication::TerrainReceiverStats terrain = net.terrain().stats();
    ui::text(std::format("Terrain: {} Chunks, {:.1f} KB in {} Nachrichten, {} warten",
                         terrain.chunks, static_cast<double>(terrain.bytes) / 1024.0,
                         terrain.messages, terrain.waiting));
    ui::text(std::format("Umgebung {}", net.terrain().complete() ? "vollständig"
                                                                 : (prediction.waiting_for_terrain
                                                                        ? "fehlt, Vorhersage wartet"
                                                                        : "fehlt")));
    ui::text(std::format("Pinsel {} vorhergesagt, {} offen, {} bestätigt, {} abweichend, {} "
                         "verfallen",
                         prediction.digs, terrain.predicted, terrain.confirmed, terrain.mismatched,
                         terrain.expired));
    ui::separator();
    // Ereignisse und Klänge der Skripte vom Server (R5.5).
    const app::NetClient::EventStats& events = net.event_stats();
    ui::text(std::format("Ereignisse {} ({} zugestellt, {} verworfen), Klänge {}", events.received,
                         events.delivered, events.dropped, events.sounds));
    if (host != nullptr) {
        ui::separator();
        app::ServerSession& session = host->session();
        ui::text(std::format("Listen-Server{}: {} Spieler, {} Entities, Tick {}",
                             session.port() ? std::format(" auf Port {}", *session.port())
                                            : std::string{},
                             session.players().player_count(), host->game().world().entity_count(),
                             session.server().tick()));
        for (const ngine::net::ConnectionId client : session.server().clients()) {
            const ngine::replication::EncoderClientStats client_stats =
                session.server().stats(client);
            ui::text(std::format("  Client {}: Figur {}, {:.1f} KB/s, {} Entities", client,
                                 session.players().figure_of(client),
                                 static_cast<double>(client_stats.bytes_per_second) / 1024.0,
                                 client_stats.entities));
        }
    }
    ui::end_window();
}

} // namespace

// Läuft, bis das Fenster schließt, Escape gedrückt ist oder --frames erreicht sind. Liefert den
// Rückgabewert des Programms (1, wenn die Validation Layers Fehler gemeldet haben).
export int run_windowed(const Options& options) {
    // Client eines Servers oder Listen-Server (R5.2, R5.5): Die Szene spiegelt die Server-Welt.
    const bool networked = options.client_address.has_value() || options.host;
    auto window = ngine::platform::Window::create(
        {.title = "NGine Sandbox", .width = options.width, .height = options.height});
    if (!window) {
        ngine::log::fatal("{}", window.error());
        return 1;
    }

    const auto size = window->framebuffer_size();
    ngine::rhi::DeviceDesc device_desc{
        .application_name = "NGine Sandbox",
#ifdef NDEBUG
        .enable_validation = false,
#else
        .enable_validation = true,
#endif
        .vsync = options.vsync,
        .surface =
            ngine::rhi::SurfaceDesc{
                .instance_extensions = window->vulkan_instance_extensions(),
                .create_surface =
                    [&](void* instance) { return window->create_vulkan_surface(instance); },
                .extent = {size.width, size.height},
            },
        .disabled_features = {.mesh_shader = options.baseline, .ray_tracing = options.baseline},
    };
    auto device = ngine::rhi::vulkan::create_device(device_desc);
    if (!device) {
        ngine::log::fatal("{}", device.error());
        return 1;
    }

    int exit_code = 0;
    // .NET für die Skripte (R4.4); lebt länger als die Szene.
    const std::unique_ptr<ngine::script::ScriptRuntime> script_runtime =
        options.voxel_demo || options.no_scripts ? nullptr : app::start_script_runtime();
    {
        // Ressourcen leben in diesem Block, damit sie vor dem Device zerstört werden.
        // Voxel-Demo (Durchstich D1) oder Standardansicht mit Renderer und Welt (R1.3).
        std::optional<sandbox::VoxelScene> voxels;
        // Asset-Ordner und Cache leben länger als die Szene, ebenso das Audio (R4.5).
        sandbox::SandboxAssets sandbox_assets{options.no_cache};
        ngine::audio::AudioEngine audio_engine{{.mode = options.no_audio
                                                            ? ngine::audio::DeviceMode::Null
                                                            : ngine::audio::DeviceMode::Automatic}};
        audio_engine.set_bus_muted(ngine::audio::AudioBus::Master, options.mute);
        std::unique_ptr<app::ModelScene> scene;
        if (options.voxel_demo) {
            voxels.emplace(sandbox::voxel_origin(options.far),
                           sandbox::demo_terrain(options.seed, options.view));
            if (auto result = voxels->create_gpu(**device, (*device)->swapchain_format(),
                                                 sandbox_assets.database());
                !result) {
                ngine::log::fatal("Voxel-Demo: {}", result.error());
                return 1;
            }
            apply_render_options(*voxels->renderer(), options);
            apply_time_options(voxels->world(), options);
            // Autopilot mit 80 m/s (R3.3): Messung von Frame-Zeit und Speicher beim Flug.
            if (options.flight) {
                voxels->start_flight(*options.flight, 80.0f);
            } else if (options.hover) {
                voxels->start_flight(*options.hover, 0.0f);
            }
        } else {
            auto created =
                networked ? app::ModelScene::create_client(**device, (*device)->swapchain_format(),
                                                           sandbox_assets.scene_assets())
                : options.playground
                    ? app::ModelScene::create_playground(**device, (*device)->swapchain_format(),
                                                         sandbox::voxel_origin(options.far),
                                                         sandbox_assets.scene_assets(),
                                                         options.bodies)
                    : app::ModelScene::create(**device, (*device)->swapchain_format(),
                                              options.model_path,
                                              sandbox::voxel_origin(options.far),
                                              app::SceneMode::Game, sandbox_assets.scene_assets());
            if (!created) {
                ngine::log::fatal("{}", created.error());
                return 1;
            }
            scene = *std::move(created);
            apply_render_options(scene->renderer(), options);
            scene->set_debug_draw(options.debug_draw);
            scene->enable_audio(audio_engine);
            if (options.animators) {
                scene->add_animated_crowd(*options.animators);
            }
            sandbox::prepare_scene(*scene, options);
            if (!networked) {
                sandbox::report_load(scene->load_all(**device));
            }
        }
        // Eingabe als Aktionen (R4.1); die Belegung lädt neu, wenn sich die Datei ändert.
        app::InputBindings bindings;
        ngine::input::ActionState actions{bindings.load()};
        // Client mit Fenster (R5.2): Die Welt der Szene spiegelt die des Servers. Seit R5.5 mit
        // Client-Skripten ([Client], [Everywhere]), die vor Replicated in die Registry kommen wie
        // beim Server; als Listen-Server (--host) rechnet ein app::ListenServer die Welt des
        // Servers im selben Prozess, mit dem Job-System der Szene, und der Host verbindet sich im
        // Speicher.
        std::unique_ptr<ngine::replication::Schema> schema;
        std::unique_ptr<app::ListenServer> listen_server;
        std::unique_ptr<app::NetClient> net;
        // Vorhersage der eigenen Figur (R5.3), sobald die Aktionen stehen.
        std::unique_ptr<app::PlayerPrediction> prediction;
        if (networked && scene) {
            if (script_runtime) {
                scene->enable_scripts(*script_runtime, &actions,
                                      {.wait = true, .role = ngine::script::ScriptRole::Client});
            }
            ngine::replication::register_types(scene->game().types());
            schema = std::make_unique<ngine::replication::Schema>(scene->game().types());
            if (options.host) {
                auto hosted = app::ListenServer::create(
                    {.database = sandbox_assets.database(),
                     .cache = sandbox_assets.cache(),
                     .jobs = &scene->game().jobs(),
                     .runtime = script_runtime.get(),
                     .load = {},
                     .port = options.port.value_or(app::default_game_port)});
                if (!hosted) {
                    ngine::log::fatal("{}", hosted.error());
                    return 1;
                }
                listen_server = std::move(*hosted);
            }
            auto connected =
                listen_server
                    ? app::NetClient::connect_local(scene->world(), *schema,
                                                    listen_server->transport())
                    : app::NetClient::connect(scene->world(), *schema, *options.client_address);
            if (!connected) {
                ngine::log::fatal("{}", connected.error());
                return 1;
            }
            net = std::move(*connected);
            net->set_scripts(scene->scripts());
            net->set_audio(scene->audio());
        }
        // Fenster „Netzwerk“ über die UI des Editors; der Kontext endet vor dem UiRenderer.
        std::unique_ptr<ngine::editor_ui::UiRenderer> ui_renderer;
        std::optional<ngine::editor_ui::Context> ui;
        bool show_network = true;
        if (net) {
            auto created_ui =
                ngine::editor_ui::UiRenderer::create(**device, (*device)->swapchain_format());
            if (!created_ui) {
                ngine::log::fatal("{}", created_ui.error());
                return 1;
            }
            ui_renderer = std::move(*created_ui);
            ui.emplace(*ui_renderer, ngine::editor_ui::ContextDesc{.ini_path = {},
                                                                   .scale = window->display_scale(),
                                                                   .get_clipboard = {},
                                                                   .set_clipboard = {}});
        }

        ngine::render::TexturePool pool{**device};
        // GPU-Zonen pro Pass in Tracy (CORE-07).
        ngine::render::GpuProfiler gpu_profiler{**device};
        ngine::u64 frame_count = 0;
        bool running = true;
        if (net) {
            app::NetClient* connection = net.get();
            prediction = std::make_unique<app::PlayerPrediction>(
                scene->game(), actions,
                [connection](std::span<const std::byte> data) { connection->send_game(data); });
            prediction->set_terrain(&net->terrain());
        }
        // Skripte aus assets/skripte, mit Hot Reload (R4.4); als Client nur die des Clients (oben).
        if (scene && script_runtime && !net) {
            scene->enable_scripts(*script_runtime, &actions);
        }
        bool looking = false;
        // Auf dem Spielplatz mit Figur ist die Maus gefangen und schaut ohne Taste (R4.3).
        // Als Client steuert man immer die eigene Figur des Servers (R5.2).
        const auto player_mode = [&] {
            return net != nullptr ||
                   (scene && !voxels && scene->active_player() && !scene->flying());
        };
        if (player_mode() || net) {
            looking = true;
            window->set_relative_mouse(true);
        }
        auto last_time = std::chrono::steady_clock::now();
        auto last_report = last_time;

        // Ein ganzer Frame: Zeit, Szene, Zeichnen. Läuft aus der Hauptschleife und, unter
        // Windows, aus dem Rückruf beim Ziehen des Fensters (TD-19).
        const auto run_frame = [&] {
            const auto now = std::chrono::steady_clock::now();
            const auto dt = std::chrono::duration<float>(now - last_time).count();
            last_time = now;
            actions.end_frame(dt);
            const app::FlyInput fly = app::fly_input(actions);
            if (voxels) {
                const auto extent = window->framebuffer_size();
                voxels->update(dt, {extent.width, extent.height}, fly);
                // Automatische Änderungen, wenn die Laufzeit begrenzt ist (CI).
                if (options.frames && frame_count % 10 == 0) {
                    voxels->scripted_edit(frame_count / 10);
                }
                voxels->remesh();
                // Mit --flight endet die Sandbox nach dem Flug.
                if ((options.flight || options.hover) && !voxels->flight_active()) {
                    running = false;
                }
            } else if (net) {
                if (listen_server) {
                    (void)listen_server->advance(dt);
                }
                if (auto result = net->poll(); !result) {
                    ngine::log::error("{}", result.error());
                    running = false;
                } else if (net->disconnected()) {
                    ngine::log::error("Verbindung zum Server verloren");
                    running = false;
                }
                prediction->set_figure(net->figure(), net->figure_on_server(),
                                       net->client().mirror());
                for (const ngine::replication::OwnerState& owner : net->owner_states()) {
                    prediction->handle_owner(owner);
                }
                net->client().mirror().interpolate(dt);
                net->deliver();
                prediction->look(actions);
                scene->update_predicted(dt, prediction->figure(),
                                        net->client().mirror().render_tick() /
                                            ngine::replication::snapshot_rate);
                prediction->update(dt);
            } else {
                if (options.playground && actions.pressed("throw")) {
                    scene->throw_ball();
                }
                scene->update(dt, fly, app::player_controls(actions));
            }
            if (now - last_report > std::chrono::seconds{3}) {
                ngine::log::info("{}", voxels ? "Voxel-Terrain: " + voxels->stats()
                                              : "Szene: " + scene->stats());
                if (options.playground) {
                    ngine::log::info("{}", scene->physics_stats());
                    ngine::log::info("{}", scene->character_stats());
                }
                if (net) {
                    ngine::log::info("{}", net->report());
                }
                // Zeiten je Pass auf der GPU (R4.6, TD-45).
                ngine::log::info("{}", ngine::render::pass_report(gpu_profiler));
                last_report = now;
            }

            if (auto frame = (*device)->begin_frame()) {
                gpu_profiler.begin_frame(*frame);
                // Dynamische Auflösung (R6.7): GPU-Zeit des letzten fertigen Frames.
                if (!gpu_profiler.pass_times().empty()) {
                    ngine::render::Renderer* renderer =
                        voxels ? voxels->renderer() : &scene->renderer();
                    if (renderer) {
                        renderer->gpu_time = static_cast<float>(gpu_profiler.total_ms());
                    }
                }
                // Jeder Frame ist ein Render-Graph; er setzt alle Barrieren, auch die für die
                // Präsentation am Ende.
                ngine::render::RenderGraph graph;
                const auto backbuffer = graph.import_texture("Backbuffer", *frame->backbuffer,
                                                             ngine::rhi::ResourceState::Undefined,
                                                             ngine::rhi::ResourceState::Present);
                if (voxels) {
                    voxels->add_passes(**device, graph, backbuffer);
                } else {
                    if (options.night) {
                        // Jedes Bild, damit auch die Sonne aus dem Spiegel eines Clients dunkel
                        // bleibt.
                        scene->apply_night();
                    }
                    scene->add_passes(graph, backbuffer);
                }
                if (ui) {
                    const auto extent = window->framebuffer_size();
                    ui->begin_frame(static_cast<float>(extent.width),
                                    static_cast<float>(extent.height), dt);
                    if (show_network && net) {
                        network_window(*net, prediction->report(), listen_server.get());
                    }
                    ui_renderer->add_pass(graph, ui->end_frame(), backbuffer);
                }
                graph.execute(frame->commands, pool, &gpu_profiler);
                pool.end_frame();
                (*device)->end_frame();
                ++frame_count;
            } else {
                // Minimiert oder Swapchain wird neu aufgebaut: nicht im Leerlauf kreiseln.
                std::this_thread::sleep_for(std::chrono::milliseconds{16});
            }
            sandbox::report_memory();
            ngine::profile::frame_mark();
        };
        window->set_redraw_callback([&](ngine::platform::Extent extent) {
            (*device)->resize({extent.width, extent.height});
            run_frame();
        });

        while (running) {
            namespace event = ngine::platform::event;
            using ngine::platform::Key;
            bindings.poll(actions);
            actions.begin_frame();
            for (const auto& e : window->poll_events()) {
                // Mausbewegung zählt für die Kamera nur beim Drehen; alles andere immer.
                if (looking || !std::holds_alternative<event::MouseMoved>(e)) {
                    actions.handle(e);
                }
                std::visit(
                    [&](const auto& ev) {
                        using T = std::decay_t<decltype(ev)>;
                        using ngine::platform::MouseButton;
                        if constexpr (std::is_same_v<T, event::Quit>) {
                            running = false;
                        } else if constexpr (std::is_same_v<T, event::Resized>) {
                            (*device)->resize({ev.framebuffer.width, ev.framebuffer.height});
                        } else if constexpr (std::is_same_v<T, event::KeyPressed>) {
                            if (ev.key == Key::Escape) {
                                running = false;
                            } else if (ev.key == Key::Space && voxels) {
                                voxels->toggle_rotation();
                            } else if (ev.key == Key::F && voxels) {
                                voxels->toggle_fly();
                            } else if (ev.key == Key::F1 && voxels) {
                                voxels->toggle_chunk_bounds();
                            } else if (ev.key == Key::G && voxels && !voxels->flight_active()) {
                                voxels->start_flight(4000.0, 80.0f);
                            } else if (ev.key == Key::F1 && scene) {
                                scene->toggle_debug_draw();
                            } else if (ev.key == Key::F2 && scene) {
                                scene->toggle_cascades();
                            } else if (ev.key == Key::F3 && net) {
                                show_network = !show_network;
                            } else if (ev.key == Key::F3 && scene) {
                                scene->toggle_draw_colliders();
                            } else if (ev.key == Key::F4 && scene && scene->active_player()) {
                                scene->toggle_fly();
                                looking = player_mode();
                                window->set_relative_mouse(looking);
                                actions.release_all();
                            }
                        } else if constexpr (std::is_same_v<T, event::GamepadAdded>) {
                            ngine::log::info("Gamepad angesteckt: {}", ev.name);
                        } else if constexpr (std::is_same_v<T, event::GamepadRemoved>) {
                            ngine::log::info("Gamepad abgezogen");
                        } else if constexpr (std::is_same_v<T, event::MouseMoved>) {
                            if (voxels) {
                                voxels->set_cursor(ev.x, ev.y);
                            }
                        } else if constexpr (std::is_same_v<T, event::MouseButtonPressed>) {
                            const bool look_button = ev.button == MouseButton::Right &&
                                                     (!voxels || voxels->flying()) &&
                                                     !player_mode();
                            if (voxels && !look_button) {
                                using ngine::voxel::BrushMode;
                                voxels->set_cursor(ev.x, ev.y);
                                // Im Flugmodus dreht die rechte Taste; die mittlere trägt auf.
                                const BrushMode middle =
                                    voxels->flying() ? BrushMode::Add : BrushMode::Smooth;
                                voxels->set_brush(ev.button == MouseButton::Left ? BrushMode::Remove
                                                  : ev.button == MouseButton::Right ? BrushMode::Add
                                                                                    : middle);
                            } else if (look_button) {
                                looking = true;
                                window->set_relative_mouse(true);
                            }
                        } else if constexpr (std::is_same_v<T, event::MouseButtonReleased>) {
                            if (voxels && (ev.button != MouseButton::Right || !looking)) {
                                voxels->set_brush(std::nullopt);
                            } else if (ev.button == MouseButton::Right && !player_mode()) {
                                looking = false;
                                window->set_relative_mouse(false);
                            }
                        } else if constexpr (std::is_same_v<T, event::MouseWheel>) {
                            if (voxels) {
                                voxels->zoom(ev.delta);
                            }
                        }
                    },
                    e);
            }

            run_frame();
            if (options.frames && frame_count >= *options.frames) {
                running = false;
            }
        }

        window->set_redraw_callback({});
        (*device)->wait_idle();
        if (voxels) {
            ngine::log::info("Voxel-Terrain: {}", voxels->stats());
            if (!voxels->flight_report().empty()) {
                ngine::log::info("{}", voxels->flight_report());
            }
            voxels->release_gpu();
        } else {
            ngine::log::info("Szene: {}", scene->stats());
        }
        ngine::log::info("{}", ngine::render::pass_report(gpu_profiler));
        // Mittel über den ganzen Lauf (R6.3); der Bericht davor ist nur der letzte Frame.
        ngine::log::info("{}", ngine::render::average_pass_report(gpu_profiler));
        ngine::log::info("{} Frames gezeichnet", frame_count);
    }

    if (const auto errors = (*device)->validation_errors(); errors > 0) {
        ngine::log::error("Die Validation Layers haben {} Fehler gemeldet", errors);
        exit_code = 1;
    }
    return exit_code;
}

#endif

} // namespace sandbox
