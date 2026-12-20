module;

#include <algorithm>
#include <cmath>
#include <optional>
#include <span>
#include <string>
#include <string_view>

// Schalter der Sandbox (seit R6.1 aus main.cpp, als Tabelle über app::CommandLine).
//
// Optionen:
//   --model <pfad>  glTF-Modell (.gltf oder .glb) statt des Kugelrasters
//   --image <pfad>  ohne Fenster offscreen zeichnen und als PPM-Bild speichern (mit Kugelraster,
//                   Modell oder --voxel-demo)
//   --debug-draw    Debug-Zeichnen von Anfang an (Hüllquader, Lichter, Achsenkreuz)
//   --headless      ohne Fenster und GPU starten (wie später der dedizierte Server): rechnet die
//                   Welt der Szenen-Demo über die Spielschleife (60 Bilder, mit --frames mehr)
//   --frames <n>    nach n Frames beenden (für automatische Tests)
//   --no-vsync      ohne vertikale Synchronisation präsentieren
//   --size <b> <h>  Fenstergröße in Pixeln (Vorgabe 1280 720), z. B. 1920 1080 für Messungen
//   --quality <stufe> Qualitätsstufe des Renderers: niedrig, mittel, hoch (Vorgabe) oder ultra
//                   (R6.1); gilt mit Fenster für Szene, Spielplatz, Client und Voxel-Demo
//   --no-taa        ohne temporale Kantenglättung (R6.2), z. B. zum Vergleich
//   --no-post       ohne TAA, Bloom und automatische Belichtung (Bild wie vor R6.2)
//   --lights <n>    n Punktlichter vor der Spielfigur aufstellen (R6.3, mit denen der Szene
//                   höchstens 256), schaltet den Spielplatz ein; zum Messen des Clustered Shading
//   --no-clusters   jedes Pixel geht alle Lichter durch wie vor R6.3 (Vergleich)
//   --no-local-shadows ohne Schatten der Spot- und Punktlichter (R6.3)
//   --show-lights   Zahl der Lichter je Pixel als Farbe zeigen (R6.3)
//   --night         Nacht zum Prüfen der Lichter (R6.3): Szenen mit Himmel stellen die Uhr auf
//                   0:30 (auch --server; Clients nehmen die Uhr des Servers), die übrigen dunkeln
//                   Sonne und Himmel ab; T schaltet die Taschenlampe der Figur
//   --time <hh:mm>  Uhrzeit für Szenen mit Himmel (R6.4: Spielplatz, Voxel-Demo, Server), z. B.
//                   6:30 für Morgennebel oder 21 für die Dämmerung
//   --timelapse [f] Zeitraffer: f Spielsekunden je Sekunde (Vorgabe 1440, ein Tag pro Minute)
//   --fog <dichte>  Dichte des Nebels (Extinktion je Meter, Vorgabe der Szene meist 0.004), z. B.
//                   0.03 für dichten Nebel mit deutlichem Kegel der Taschenlampe
//   --no-sky        Himmel als Farbe und Umgebungslicht wie vor R6.4 (Vergleich)
//   --no-fog        ohne volumetrischen Nebel (R6.4, Vergleich)
//   --no-vegetation ohne Bäume und Büsche im Bild (R6.5, Vergleich; die Stämme bleiben in der
//                   Physik)
//   --no-grass      ohne Gras (R6.5, Vergleich)
//   --no-wind       Pflanzen stehen still (R6.5, Vergleich)
//   --wind <m/s>    Stärke des Winds in Szenen mit Wind (R6.5), z. B. 12 für Sturm
//   --flashlight    Taschenlampe der Figur von Anfang an an (R6.3)
//   --no-raytracing ohne Raytracing (R6.6): Kaskaden, Verdeckung im Bildraum, Umgebungslicht aus
//                   dem Himmel, wie ohne die Stufe der GPU, aber mit Mesh Shadern (Vergleich)
//   --no-soft-shadows Sonne nur aus den Kaskaden, auch mit Raytracing (R6.6, Vergleich)
//   --no-ao         ohne Verdeckung des Umgebungslichts (R6.6, Vergleich)
//   --no-gi         ohne indirektes Licht aus den Probes (R6.6, Vergleich)
//   --show-indirect nur das diffuse Umgebungslicht zeigen (R6.6: Probes bzw. Himmel)
//   --show-occlusion nur die Verdeckung zeigen (R6.6)
//   --no-denoise    ohne Denoiser für Verdeckung und indirektes Licht (R6.7, Vergleich wie R6.6)
//   --resolution <f> Szene mit f mal der Fenstergröße zeichnen (R6.7, 0.25 bis 1), die TAA skaliert
//                   auf die Fenstergröße hoch; die Qualitätsstufe gibt sonst den Faktor vor
//   --dynamic-resolution [ms] Auflösung der Szene folgt der GPU-Zeit (R6.7, Ziel Vorgabe 16.6 ms,
//                   z. B. 33.3 für 30 fps); braucht die TAA
//   --no-impostors  ferne Bäume und Büsche als Modelle statt als Impostors (R6.7, Vergleich)
//   --no-particles  ohne GPU-Partikel (R6.8, Vergleich; Lichter der Emitter bleiben)
//   --no-soft-particles Partikel ohne weiches Ausblenden vor Flächen (R6.8, Vergleich)
//   --particle-budget <n> höchstens n Partikel auf der GPU (R6.8, sonst nach Qualitätsstufe)
//   --no-decals     ohne Decals (R6.8, Vergleich)
//   --no-light-masks Lichter ohne Muster und Lichtprofile (R6.8, Vergleich)
//   --no-camera-effects ohne Tiefenschärfe, Bewegungsunschärfe, Vignette, Korn, Aberration,
//                   Linsenschmutz und Linsenreflexe (R6.8, Vergleich)
//   --danger <f>    Kameraeffekte der Gefahr mit Stärke f (0 bis 1) von Anfang an (R6.8, für Bilder
//                   und Messungen; sonst setzt sie das Skript Gefahr nach der Nähe der Figur)
//   --lens-flare <f> Linsenreflexe der Kameras mit Stärke f (0 bis 1, R6.8; nur mit Bloom)
//   --baseline      optionale GPU-Stufen (Mesh Shader, Raytracing) abschalten, um die
//                   Rückfallpfade auf starker Hardware zu prüfen
//   --jobs-demo     Job-System und Speicher vorführen (ohne Fenster; mit --frames die Länge)
//   --scene-demo    ECS, Systeme und Szenen vorführen: bewegen, speichern, laden, vergleichen
//   --scene <pfad>  Szenendatei für --scene-demo (sonst im Benutzerordner) bzw. für --server
//                   (relativ zum Asset-Ordner, z. B. szenen/spielplatz.json)
//   --voxel-demo    Voxel-Terrain vorführen: prozedurale Welt aus 12 × 4 × 12 Chunks (Hügel,
//                   Felswände, Höhlen, Überhänge) mit Materialien, Licht und Schatten, mit der
//                   Maus veränderbar, auch über Chunk-Grenzen (links abtragen, rechts auftragen,
//                   Mitte glätten, Rad zoomt, Leertaste hält die Kamera an). F schaltet den
//                   Flugmodus um (rechte Maustaste dreht, W/A/S/D, E/Q, Shift; links abtragen,
//                   Mitte auftragen), F1 zeigt die Chunks. Mit --frames ändert sich das Terrain
//                   automatisch; mit --headless ohne GPU, dann misst die Demo Erzeugen und
//                   Meshing vieler Chunks seriell und parallel.
//   --seed <n>      Startwert der Welt für --voxel-demo (Standard 1)
//   --playground    Spielplatz der Physik (R4.2, seit R4.3 auf dem Terrain mit Spielfigur):
//                   W/A/S/D laufen, Maus schaut (rechte Maustaste nicht nötig, die Maus ist
//                   gefangen), Shift rennt, Leertaste springt, Strg duckt, V wechselt Ich- und
//                   Schulterperspektive, rechte Maustaste gräbt (mit Shift trägt sie auf), linke
//                   Maustaste bzw. X am Gamepad wirft eine Kugel, F4 schaltet in den Flugmodus,
//                   F3 zeigt die Kollisionsformen. Mit --headless ohne Fenster und GPU: Die Figur
//                   läuft eine feste Spur, gräbt unter einer Kiste, am Ende eine Prüfsumme
//   --bodies <n>    auf dem Spielplatz n weitere Körper herabregnen lassen und die Zeiten von
//                   Physik und update_transforms() messen
//   --characters <n> auf dem Spielplatz ohne Fenster n Figuren im Kreis laufen lassen und messen
//   --animators <n> n animierte Puppen (R4.6): mit --headless Zeit des AnimationSystem im
//                   Hauptthread und in Jobs messen, sonst auf dem Spielplatz aufstellen (Zeit des
//                   Skinning-Passes in den GPU-Zeiten im Log)
//   --save-playground <pfad>  Spielplatz aus Code als Szene speichern (für
//                   assets/szenen/spielplatz.json), ohne Fenster
//   --far           Szene 10 000 km vom Ursprung: zeigt, dass kamerarelatives Zeichnen mit
//                   64-Bit-Positionen nicht zittert
//   --script-demo   C#-Scripting vorführen: .NET starten, Skripte laden, Daten ändern, neu laden
//   --scripts <n>   n Skript-Komponenten mit Update pro Bild messen (R4.4), ohne Fenster
//   --no-scripts    ohne C#-Skripte aus assets/skripte (Steuerung der Figur dann in C++)
//   --net-demo      Netzwerk vorführen: Server und Client im selben Prozess über localhost
//   --server        dedizierter Server ohne Fenster und GPU (R5.1, Port mit --port, Standard
//                   27020): rechnet den Spielplatz (oder --scene) mit Physik, Skripten und
//                   Figuren, pro Client eine Figur; ohne --frames läuft er, bis man ihn beendet
//   --track         mit --server: Die Figur der Szene läuft die feste Spur von --headless
//                   --playground, so schnell es geht (gleiche Prüfsumme)
//   --client <adr>  zu einem Server verbinden, z. B. 127.0.0.1 oder host:27020 (R5.2): zeigt die
//                   Welt des Servers mit Fenster, W/A/S/D, Maus, Shift, Leertaste, Strg und V wie
//                   auf dem Spielplatz; F3 zeigt das Fenster „Netzwerk“. Mit --headless ohne
//                   Fenster, die eigene Figur läuft die feste Spur (R5.1)
//   --host [port]   Listen-Server (R5.5): Server und Client in einem Prozess, der Host spielt mit
//                   Fenster wie --client und verbindet sich im Speicher; weitere Clients kommen
//                   über UDP (Port, Standard 27020) mit --client. Mit --headless ohne Fenster, der
//                   Client des Hosts läuft die feste Spur (mit --frames die Länge)
//   --bots <n>      n Clients ohne Fenster in einem Prozess (Messung der Bandbreite, R5.2), zu
//                   --client oder 127.0.0.1; mit --frames die Länge (Standard 30 s)
//   --net-sim <ms> <prozent>  Latenz (zusätzliche Rundlaufzeit) und Verlust je Richtung simulieren
//                   (R5.2), für Server, Client und Bots
//   --no-cache      Modelle aus den Quellen laden statt gekocht aus dem Cache (Vergleich, R2.5)
//   --no-audio      ohne Audio-Gerät (Null-Gerät; die Welt klingt, man hört nur nichts)
//   --mute          Audio stumm schalten (Master-Bus), z. B. für Messungen
//   --audio-voices <n> n geortete Klangquellen um den Hörer kreisen lassen und messen (R4.5),
//                   ohne Fenster; mit --headless oder --no-audio über das Null-Gerät
export module sandbox.options;

import ngine.core;
import ngine.net;
import ngine.render;
import ngine.world;
import app.command_line;

export namespace sandbox {

// Was die Kommandozeile verlangt; main() wählt daraus den Modus.
struct Options {
    bool headless = false;
    bool vsync = true;
    // Größe des Fensters in Pixeln (--size).
    ngine::u32 width = 1280;
    ngine::u32 height = 720;
    bool jobs_demo = false;
    bool scene_demo = false;
    std::optional<std::string> scene_path;
    bool voxel_demo = false;
    ngine::u32 seed = 1;
    // Sichtweite des endlosen Terrains der Voxel-Demo in Metern (R3.3).
    float view = 2000.0f;
    // Autopilot der Voxel-Demo: fliegt so viele Meter, misst und beendet dann die Sandbox.
    std::optional<double> flight;
    // Wie --flight, aber die Kamera schwebt so viele Sekunden an der Startstelle (Vergleichswert).
    std::optional<double> hover;
    bool script_demo = false;
    bool net_demo = false;
    bool server = false;
    bool track = false;
    std::optional<ngine::u16> port;
    std::optional<std::string> client_address;
    bool host = false;
    std::optional<ngine::u32> bots;
    std::optional<ngine::net::NetworkConditions> net_sim;
    std::optional<std::string> image_path;
    std::optional<std::string> model_path;
    bool baseline = false;
    bool far = false;
    bool debug_draw = false;
    bool no_cache = false;
    bool no_scripts = false;
    // Audio (R4.5): Null-Gerät, stumm, Messung mit vielen Quellen.
    bool no_audio = false;
    bool mute = false;
    std::optional<ngine::u32> audio_voices;
    std::optional<ngine::u32> script_count;
    // Spielplatz der Physik und weitere Körper zum Messen (R4.2).
    bool playground = false;
    ngine::u32 bodies = 0;
    // Viele Figuren messen und Spielplatz als Szene speichern (R4.3).
    ngine::u32 characters = 0;
    std::optional<ngine::u32> animators;
    std::optional<std::string> save_playground;
    std::optional<ngine::u64> frames;
    // Qualitätsstufe des Renderers (R6.1); ohne Angabe die Vorgabe des Renderers (hoch).
    std::optional<ngine::render::Quality> quality;
    // Bildaufbau abschalten (R6.2): nur die TAA oder alles.
    bool no_taa = false;
    bool no_post = false;
    // Lichter im Dunkeln (R6.3): Lichtfeld zum Messen, Vergleich ohne Zellen, ohne lokale
    // Schatten, Zahl der Lichter zeigen.
    std::optional<ngine::u32> lights;
    bool no_clusters = false;
    bool no_local_shadows = false;
    bool show_lights = false;
    // Nacht zum Prüfen der Lichter (R6.3); seit R6.4 mit Himmel die Uhr auf 0:30.
    bool night = false;
    // Tageszeit (R6.4): Uhrzeit, Zeitraffer, Himmel und Nebel abschalten.
    std::optional<double> time;
    std::optional<float> timelapse;
    std::optional<float> fog_density;
    bool no_sky = false;
    bool no_fog = false;
    // Vegetation und Wind (R6.5): abschalten zum Vergleich, Stärke des Winds.
    bool no_vegetation = false;
    bool no_grass = false;
    bool no_wind = false;
    std::optional<float> wind_speed;
    // Raytracing und globale Beleuchtung (R6.6): abschalten zum Vergleich, Prüfansichten.
    bool no_raytracing = false;
    bool no_soft_shadows = false;
    bool no_ao = false;
    bool no_gi = false;
    bool show_indirect = false;
    bool show_occlusion = false;
    // Ruhiges Bild und Auflösung (R6.7): Denoiser und Impostors abschalten, Faktor der Auflösung
    // der Szene, dynamische Auflösung mit Ziel der GPU-Zeit in Millisekunden.
    bool no_denoise = false;
    bool no_impostors = false;
    // Feuer, Spuren und Kamera (R6.8): abschalten zum Vergleich, Budget, Kameraeffekte von Anfang
    // an.
    bool no_particles = false;
    bool no_soft_particles = false;
    std::optional<unsigned> particle_budget;
    bool no_decals = false;
    bool no_light_masks = false;
    bool no_camera_effects = false;
    std::optional<float> danger;
    std::optional<float> lens_flare;
    std::optional<float> resolution_scale;
    std::optional<float> gpu_target_ms;
    // Taschenlampen der Figuren von Anfang an an (für Bilder und Messungen).
    bool flashlight = false;
};

// Liest die Kommandozeile; Unbekanntes und ungültige Werte meldet das Log als Warnung.
Options parse_options(std::span<char*> args);

// Qualitätsstufe und Schalter des Bildaufbaus (--quality, --no-taa, --no-post), der Lichter
// (--no-clusters, --no-local-shadows, --show-lights), seit R6.4 von Himmel und Nebel (--no-sky,
// --no-fog), seit R6.5 von Vegetation und Wind (--no-vegetation, --no-grass, --no-wind) und seit
// R6.6 von Raytracing und globaler Beleuchtung (--no-raytracing, --no-soft-shadows, --no-ao,
// --no-gi, --show-indirect, --show-occlusion), seit R6.7 von Denoiser, Auflösung und Impostors
// (--no-denoise, --resolution, --dynamic-resolution, --no-impostors) und seit R6.8 von Partikeln,
// Decals, Lichtmasken und Kameraeffekten (--no-particles, --no-soft-particles, --particle-budget,
// --no-decals, --no-light-masks, --no-camera-effects) für renderer.
void apply_render_options(ngine::render::Renderer& renderer, const Options& options);

// Uhr und Nebel der Szene (--time, --timelapse, --night mit Himmel, --fog, R6.4), seit R6.5 die
// Stärke des Winds (--wind), seit R6.8 die Kameraeffekte der Gefahr (--danger) und Linsenreflexe
// (--lens-flare). Ohne TimeOfDay, Atmosphere, Wind bzw. Kamera mit PostProcess in der Welt
// passiert nichts.
void apply_time_options(ngine::world::World& world, const Options& options);

} // namespace sandbox

namespace sandbox {

using namespace ngine;

void apply_render_options(ngine::render::Renderer& renderer, const Options& options) {
    if (options.quality) {
        renderer.apply_settings(ngine::render::quality_settings(*options.quality));
    }
    if (options.no_taa || options.no_post) {
        renderer.temporal_aa = false;
    }
    if (options.no_post) {
        renderer.bloom = false;
        renderer.auto_exposure = false;
    }
    if (options.no_clusters) {
        renderer.clustered_lights = false;
    }
    if (options.no_local_shadows) {
        renderer.local_shadows.enabled = false;
    }
    renderer.show_light_count = options.show_lights;
    if (options.no_sky) {
        renderer.sky = false;
    }
    if (options.no_fog) {
        renderer.fog = false;
    }
    if (options.no_vegetation) {
        renderer.vegetation = false;
    }
    if (options.no_grass) {
        renderer.grass = false;
    }
    if (options.no_wind) {
        renderer.wind = false;
    }
    if (options.no_raytracing) {
        renderer.ray_tracing = false;
    }
    if (options.no_soft_shadows) {
        renderer.soft_shadows = false;
    }
    if (options.no_ao) {
        renderer.ambient_occlusion = false;
    }
    if (options.no_gi) {
        renderer.global_illumination = false;
    }
    renderer.show_indirect = options.show_indirect;
    renderer.show_occlusion = options.show_occlusion;
    if (options.no_denoise) {
        renderer.denoise = false;
    }
    if (options.no_impostors) {
        renderer.impostors = false;
    }
    if (options.no_particles) {
        renderer.particles = false;
    }
    if (options.no_soft_particles) {
        renderer.soft_particles = false;
    }
    if (options.particle_budget) {
        renderer.particle_budget = std::clamp(*options.particle_budget, 256u, 262144u);
    }
    if (options.no_decals) {
        renderer.decals = false;
    }
    if (options.no_light_masks) {
        renderer.light_masks = false;
    }
    if (options.no_camera_effects) {
        renderer.camera_effects = false;
    }
    if (options.resolution_scale) {
        renderer.resolution_scale = std::clamp(*options.resolution_scale, 0.25f, 1.0f);
    }
    if (options.gpu_target_ms) {
        renderer.dynamic_resolution = true;
        renderer.gpu_target_ms = std::max(*options.gpu_target_ms, 1.0f);
    }
}

void apply_time_options(ngine::world::World& world, const Options& options) {
    if (options.danger) {
        // Wie das Skript Gefahr bei voller Gefahr, mit Stärke f (R6.8).
        const f32 f = std::clamp(*options.danger, 0.0f, 1.0f);
        world.each<render::Camera, render::PostProcess>(
            [&](render::Camera&, render::PostProcess& post) {
                post.dof_blur = 0.012f * f;
                post.focus_distance = 2.5f;
                post.focus_range = 1.25f;
                post.motion_blur = 0.5f * f;
                post.film_grain = 0.6f * f;
                post.vignette = 0.75f * f;
                post.chromatic_aberration = 0.7f * f;
                post.lens_dirt = 0.3f * f;
            });
    }
    if (options.lens_flare) {
        const f32 f = std::clamp(*options.lens_flare, 0.0f, 1.0f);
        world.each<render::Camera, render::PostProcess>(
            [&](render::Camera&, render::PostProcess& post) { post.lens_flare = f; });
    }
    if (options.wind_speed) {
        world.each<render::Wind>([&](world::Entity entity, render::Wind& wind) {
            wind.speed = std::max(*options.wind_speed, 0.0f);
            entity.modified<render::Wind>();
        });
    }
    if (options.fog_density) {
        world.each<render::Atmosphere>([&](world::Entity entity, render::Atmosphere& atmosphere) {
            atmosphere.fog_density = *options.fog_density;
            entity.modified<render::Atmosphere>();
        });
    }
    std::optional<f64> hours = options.time;
    if (!hours && options.night) {
        hours = 0.5;
    }
    if (!hours && !options.timelapse) {
        return;
    }
    if (render::set_time_of_day(world, hours, options.timelapse)) {
        if (hours) {
            log::info("Tageszeit: {:02}:{:02} Uhr", static_cast<i32>(*hours) % 24,
                      static_cast<i32>((*hours - std::floor(*hours)) * 60.0));
        }
    }
}

Options parse_options(std::span<char*> args) {
    Options o;
    app::CommandLine cli;
    // Modi.
    cli.flag("--headless", o.headless);
    cli.flag("--jobs-demo", o.jobs_demo);
    cli.flag("--scene-demo", o.scene_demo);
    cli.value("--scene", o.scene_path);
    cli.flag("--script-demo", o.script_demo);
    cli.flag("--net-demo", o.net_demo);
    cli.flag("--voxel-demo", o.voxel_demo);
    cli.flag("--playground", o.playground);
    cli.value("--save-playground", o.save_playground);
    cli.value("--model", o.model_path);
    cli.value("--image", o.image_path);
    // Netz (R5).
    cli.flag("--server", o.server);
    cli.flag("--track", o.track);
    cli.value("--client", o.client_address);
    cli.optional("--host", [&o](std::span<const std::string_view> values) {
        if (values.empty()) {
            o.host = true;
            return true;
        }
        const auto port = app::parse_number<u16>(values[0]);
        if (port) {
            o.host = true;
            o.port = *port;
        }
        return port.has_value();
    });
    cli.value("--port", o.port);
    cli.value("--bots", o.bots);
    cli.values("--net-sim", 2, [&o](std::span<const std::string_view> values) {
        const auto lag = app::parse_number<u32>(values[0]);
        const auto loss = app::parse_number<f32>(values[1]);
        if (!lag || !loss) {
            log::warn("--net-sim erwartet Millisekunden und Prozent, z. B. 150 5");
            return false;
        }
        o.net_sim = net::NetworkConditions{.lag_ms = *lag, .loss_percent = *loss};
        return true;
    });
    // Voxel-Demo.
    cli.value("--seed", o.seed);
    cli.value("--view", o.view);
    cli.optional_value("--flight", o.flight, 4000.0);
    cli.optional_value("--hover", o.hover, 50.0);
    // Messungen: Zahl n schaltet den Spielplatz ein.
    const auto playground_count = [&o](u32& target) {
        return [&o, &target](std::span<const std::string_view> values) {
            const auto count = app::parse_number<u32>(values[0]);
            if (count) {
                target = *count;
                o.playground = true;
            }
            return count.has_value();
        };
    };
    cli.values("--bodies", 1, playground_count(o.bodies));
    cli.values("--characters", 1, playground_count(o.characters));
    cli.values("--animators", 1, [&o](std::span<const std::string_view> values) {
        const auto count = app::parse_number<u32>(values[0]);
        if (count) {
            o.animators = *count;
            o.playground = true;
        }
        return count.has_value();
    });
    cli.values("--lights", 1, [&o](std::span<const std::string_view> values) {
        const auto count = app::parse_number<u32>(values[0]);
        if (count) {
            o.lights = *count;
            o.playground = true;
        }
        return count.has_value();
    });
    cli.value("--scripts", o.script_count);
    cli.value("--audio-voices", o.audio_voices);
    cli.value("--frames", o.frames);
    // Darstellung und Laufzeit.
    cli.values("--quality", 1, [&o](std::span<const std::string_view> values) {
        o.quality = render::parse_quality(values[0]);
        return o.quality.has_value();
    });
    cli.values("--size", 2, [&o](std::span<const std::string_view> values) {
        const auto width = app::parse_number<u32>(values[0]);
        const auto height = app::parse_number<u32>(values[1]);
        if (!width || !height || *width < 64 || *height < 64) {
            return false;
        }
        o.width = *width;
        o.height = *height;
        return true;
    });
    cli.flag("--no-vsync", o.vsync, false);
    cli.flag("--no-taa", o.no_taa);
    cli.flag("--no-post", o.no_post);
    cli.flag("--no-clusters", o.no_clusters);
    cli.flag("--no-local-shadows", o.no_local_shadows);
    cli.flag("--show-lights", o.show_lights);
    cli.flag("--night", o.night);
    cli.values("--time", 1, [&o](std::span<const std::string_view> values) {
        o.time = render::parse_time_of_day(values[0]);
        return o.time.has_value();
    });
    cli.optional_value("--timelapse", o.timelapse, 1440.0f);
    cli.value("--fog", o.fog_density);
    cli.flag("--no-sky", o.no_sky);
    cli.flag("--no-fog", o.no_fog);
    cli.flag("--no-vegetation", o.no_vegetation);
    cli.flag("--no-grass", o.no_grass);
    cli.flag("--no-wind", o.no_wind);
    cli.value("--wind", o.wind_speed);
    cli.flag("--no-raytracing", o.no_raytracing);
    cli.flag("--no-soft-shadows", o.no_soft_shadows);
    cli.flag("--no-ao", o.no_ao);
    cli.flag("--no-gi", o.no_gi);
    cli.flag("--show-indirect", o.show_indirect);
    cli.flag("--show-occlusion", o.show_occlusion);
    cli.flag("--no-denoise", o.no_denoise);
    cli.flag("--no-impostors", o.no_impostors);
    cli.flag("--no-particles", o.no_particles);
    cli.flag("--no-soft-particles", o.no_soft_particles);
    cli.value("--particle-budget", o.particle_budget);
    cli.flag("--no-decals", o.no_decals);
    cli.flag("--no-light-masks", o.no_light_masks);
    cli.flag("--no-camera-effects", o.no_camera_effects);
    cli.value("--danger", o.danger);
    cli.value("--lens-flare", o.lens_flare);
    cli.value("--resolution", o.resolution_scale);
    cli.optional_value("--dynamic-resolution", o.gpu_target_ms, 16.6f);
    cli.flag("--flashlight", o.flashlight);
    cli.flag("--baseline", o.baseline);
    cli.flag("--far", o.far);
    cli.flag("--debug-draw", o.debug_draw);
    cli.flag("--no-cache", o.no_cache);
    cli.flag("--no-scripts", o.no_scripts);
    cli.flag("--no-audio", o.no_audio);
    cli.flag("--mute", o.mute);
    for (const std::string& problem : cli.parse(args)) {
        log::warn("{}", problem);
    }
    return o;
}

} // namespace sandbox
