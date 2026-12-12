// Sandbox: kleine Testanwendung, an der jede Iteration sichtbar wird.
//
// Ohne Demo-Option zeigt die Sandbox ein Raster aus Kugeln mit steigendem Metallic- (nach oben)
// und Roughness-Wert (nach rechts) auf einem Boden mit Säulen, Sonne, Schatten und acht
// kreisenden Punktlichtern, oder mit --model ein glTF-Modell. Freie Kamera: rechte Maustaste
// halten und Maus bewegen, W/A/S/D fliegen, E/Q hoch und runter, Shift schneller; mit dem Gamepad
// linker Stick fliegen, rechter Stick drehen, Schultertasten hoch und runter, rechter Trigger
// schneller (Belegung in assets/eingabe/standard.input, neu geladen beim Speichern). F1 schaltet
// Debug-Zeichnen um, F2 färbt die Kaskaden der Schatten ein, F3 zeigt die Kollisionsformen.
//
//
// Die Schalter stehen in options.cppm, das Fenster in windowed.cppm; main() wählt den Modus.

#include <cstddef>
#include <optional>
#include <span>
#include <string>

import ngine.core;
import ngine.filesystem;
import ngine.net;
import ngine.render;
import ngine.world;
import sandbox.options;
import sandbox.windowed;
import sandbox.jobs_demo;
import sandbox.scene_demo;
import sandbox.frame_stats;
import sandbox.voxel_demo;
import sandbox.model_demo;
import sandbox.script_demo;
import sandbox.net_demo;
import sandbox.game_server;
import sandbox.playground;
import sandbox.animation_bench;
import sandbox.audio_bench;
import app.scripting;
import app.model_scene;

int main(int argc, char** argv) {
    const sandbox::Options options =
        sandbox::parse_options(std::span{argv, static_cast<std::size_t>(argc)});

    const auto version = ngine::engine_version;
    ngine::log::info("{} {}.{}.{} startet", ngine::engine_name, version.major, version.minor,
                     version.patch);

    if (options.net_sim) {
        ngine::net::Transport::simulate(*options.net_sim);
    }

    int exit_code = 0;
    if (options.jobs_demo) {
        exit_code = sandbox::run_jobs_demo(options.frames.value_or(120));
    } else if (options.script_demo || options.script_count) {
        // Die Assemblies liegen im Ordner „dotnet“ neben der Sandbox (TD-12).
        std::string dotnet_dir;
#if NGINE_WITH_DOTNET
        if (auto exe = ngine::filesystem::executable_dir()) {
            dotnet_dir = ngine::filesystem::join(*exe, "dotnet");
        }
#endif
        exit_code = options.script_count
                        ? sandbox::run_script_benchmark(*options.script_count,
                                                        options.frames.value_or(300), dotnet_dir)
                        : sandbox::run_script_demo(options.frames.value_or(120), dotnet_dir);
    } else if (options.net_demo) {
        exit_code = sandbox::run_net_demo(options.frames.value_or(180));
    } else if (options.server) {
        const sandbox::SandboxAssets sandbox_assets{options.no_cache};
        exit_code = sandbox::run_game_server({.frames = options.frames,
                                              .port = options.port,
                                              .scene = options.scene_path,
                                              .track = options.track,
                                              .scripts = !options.no_scripts,
                                              .bodies = options.bodies,
                                              .time = options.time    ? options.time
                                                      : options.night ? std::optional{0.5}
                                                                      : std::nullopt,
                                              .timelapse = options.timelapse,
                                              .fog_density = options.fog_density,
                                              .database = sandbox_assets.database(),
                                              .cache = sandbox_assets.cache()});
    } else if (options.bots) {
        const sandbox::SandboxAssets sandbox_assets{options.no_cache};
        const auto runtime = options.no_scripts ? nullptr : app::start_script_runtime();
        exit_code = sandbox::run_bots(options.client_address.value_or("127.0.0.1"), *options.bots,
                                      options.frames.value_or(1800), sandbox_assets.database(),
                                      runtime.get());
    } else if (options.client_address && (options.headless || !NGINE_WITH_WINDOW)) {
        const sandbox::SandboxAssets sandbox_assets{options.no_cache};
        const auto runtime = options.no_scripts ? nullptr : app::start_script_runtime();
        exit_code = sandbox::run_game_client(*options.client_address, options.frames.value_or(300),
                                             sandbox_assets.database(), sandbox_assets.cache(),
                                             runtime.get());
    } else if (options.host && (options.headless || !NGINE_WITH_WINDOW)) {
        const sandbox::SandboxAssets sandbox_assets{options.no_cache};
        const auto runtime = options.no_scripts ? nullptr : app::start_script_runtime();
        exit_code = sandbox::run_listen_server({.frames = options.frames.value_or(600),
                                                .port = options.port,
                                                .database = sandbox_assets.database(),
                                                .cache = sandbox_assets.cache(),
                                                .runtime = runtime.get()});
    } else if (options.voxel_demo && options.headless) {
        exit_code = sandbox::run_voxel_demo_headless(options.frames.value_or(120), options.seed,
                                                     options.view);
    } else if (options.voxel_demo && options.image_path) {
        const sandbox::SandboxAssets sandbox_assets{options.no_cache};
        exit_code = sandbox::run_voxel_demo_offscreen(
            options.frames.value_or(60), *options.image_path, options.baseline, options.far,
            options.seed, options.view, sandbox_assets.database(),
            [&options](ngine::render::Renderer& renderer) {
                sandbox::apply_render_options(renderer, options);
            },
            [&options](ngine::world::World& world) {
                sandbox::apply_time_options(world, options);
            });
    } else if (options.image_path && !options.voxel_demo) {
        exit_code = sandbox::run_model_offscreen(
            options.model_path, *options.image_path, options.baseline,
            sandbox::voxel_origin(options.far), options.debug_draw, options.no_cache,
            options.playground, options.night,
            [&options](ngine::render::Renderer& renderer) {
                sandbox::apply_render_options(renderer, options);
            },
            [&options](app::ModelScene& scene) { sandbox::prepare_scene(scene, options); });
    } else if (options.scene_demo) {
        exit_code = sandbox::run_scene_demo(options.frames.value_or(120), options.scene_path);
    } else if (options.save_playground) {
        const sandbox::SandboxAssets sandbox_assets{true};
        exit_code = sandbox::save_playground(*options.save_playground, sandbox_assets.database());
    } else if (options.audio_voices) {
        exit_code = sandbox::run_audio_bench(*options.audio_voices, options.frames.value_or(600),
                                             !options.headless && !options.no_audio);
    } else if (options.headless && options.animators) {
        exit_code = sandbox::run_animation_bench(*options.animators, options.frames.value_or(600));
    } else if (options.headless && options.playground) {
        const sandbox::SandboxAssets sandbox_assets{options.no_cache};
        exit_code = sandbox::run_playground_headless(
            options.frames.value_or(600), sandbox::voxel_origin(options.far), options.bodies,
            options.characters, !options.no_scripts, !options.no_audio, sandbox_assets.database(),
            sandbox_assets.cache());
    } else if (options.headless) {
        exit_code = sandbox::run_headless(options.frames.value_or(60));
    } else {
#if NGINE_WITH_WINDOW
        exit_code = sandbox::run_windowed(options);
#else
        ngine::log::error("Diese Sandbox wurde ohne Fenster gebaut (NGINE_WITH_WINDOW=OFF)");
        exit_code = 1;
#endif
    }

    ngine::log::info("Beendet");
    ngine::log::flush();
    return exit_code;
}
