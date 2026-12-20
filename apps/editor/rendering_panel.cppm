module;

#include <array>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Fenster „Rendering“ des Editors (R6.2): Qualitätsstufe, Schalter und Regler des Bildaufbaus
// (TAA, Nachschärfen, Bloom, automatische Belichtung), seit R6.3 der Lichter (Zellen, Schatten der
// Spot- und Punktlichter), seit R6.4 von Himmel und Nebel, seit R6.5 von Vegetation und Wind, seit
// R6.6 von Raytracing und globaler Beleuchtung, seit R6.7 von Denoiser, Auflösung und Impostors,
// seit R6.8 von Partikeln, Decals, Lichtmasken und Kameraeffekten und weitere Schalter des
// Renderers, dazu die Kosten der Pässe des Bildaufbaus, der Lichter, des Himmels, des Grases, der
// Strahlen, des Denoisers, der Impostors, der Partikel und der Kameraeffekte auf der GPU. Die Werte
// der Kamera (Grenzen der Belichtung, Bloom, Farbkorrektur) stehen in ihrer Komponente PostProcess
// im Inspector.
export module editor.rendering;

import ngine.core;
import ngine.editor_ui;
import ngine.render;
import ngine.rhi;
import ngine.world;

namespace editor {

using namespace ngine;
namespace ui = editor_ui;

export constexpr const char* rendering_window = "Rendering";

export class RenderingPanel {
public:
    void draw(render::Renderer& renderer, world::World& world, const render::GpuProfiler& profiler,
              bool& open) {
        if (!open) {
            return;
        }
        if (ui::begin_window(rendering_window, &open)) {
            draw_quality(renderer);
            ui::separator();
            draw_post(renderer, world);
            ui::separator();
            draw_lights(renderer);
            ui::separator();
            draw_sky(renderer, world);
            ui::separator();
            draw_vegetation(renderer, world);
            ui::separator();
            draw_rays(renderer);
            ui::separator();
            draw_calm(renderer);
            ui::separator();
            draw_effects(renderer);
            ui::separator();
            draw_other(renderer);
            ui::separator();
            draw_costs(profiler);
        }
        ui::end_window();
    }

private:
    static void draw_quality(render::Renderer& renderer) {
        static const std::array<std::string, render::quality_count> names{
            std::string{render::quality_name(render::Quality::Low)},
            std::string{render::quality_name(render::Quality::Medium)},
            std::string{render::quality_name(render::Quality::High)},
            std::string{render::quality_name(render::Quality::Ultra)}};
        usize current = static_cast<usize>(renderer.settings().quality);
        ui::set_next_item_width(160.0f);
        if (ui::combo("Qualitätsstufe", current, names)) {
            renderer.apply_settings(
                render::quality_settings(static_cast<render::Quality>(current)));
        }
        ui::text_disabled("Setzt alle Werte unten auf die Vorgaben der Stufe.");
    }

    static void draw_post(render::Renderer& renderer, world::World& world) {
        ui::text("Bildaufbau");
        ui::checkbox("Temporale Kantenglättung (TAA)", renderer.temporal_aa);
        ui::begin_disabled(!renderer.temporal_aa);
        constexpr f64 min_sharpen = 0.0;
        constexpr f64 max_sharpen = 1.0;
        ui::set_next_item_width(160.0f);
        ui::drag_scalars("Nachschärfen", ui::DataType::F32, &renderer.sharpen, 1, 0.005f,
                         &min_sharpen, &max_sharpen, "%.2f");
        ui::end_disabled();
        ui::checkbox("Bloom", renderer.bloom);
        ui::begin_disabled(!renderer.bloom);
        constexpr f64 min_levels = 1.0;
        constexpr f64 max_levels = 8.0;
        ui::set_next_item_width(160.0f);
        ui::drag_scalars("Stufen des Bloom", ui::DataType::U32, &renderer.bloom_levels, 1, 0.05f,
                         &min_levels, &max_levels);
        ui::end_disabled();
        ui::checkbox("Automatische Belichtung", renderer.auto_exposure);
        // Woher die Werte der Kamera kommen: im Editor von der ersten Kamera der Szene.
        const std::optional<render::CameraView> camera = render::find_camera(world);
        if (camera && camera->post) {
            ui::text_disabled(std::format("Kamera der Szene: Bloom {:.3f}, Belichtung {:+.1f} bis "
                                          "{:+.1f} EV, Korrektur {:+.1f} EV",
                                          camera->post->bloom_intensity, camera->post->exposure_min,
                                          camera->post->exposure_max,
                                          camera->post->exposure_compensation));
        } else {
            ui::text_disabled("Keine Kamera mit PostProcess in der Szene: Vorgaben gelten.");
        }
        ui::text_disabled("Grenzen, Bloom und Farbkorrektur: PostProcess der Kamera (Inspector).");
    }

    static void draw_lights(render::Renderer& renderer) {
        ui::text("Lichter");
        ui::checkbox("Lichter in Zellen (Clustered Shading)", renderer.clustered_lights);
        ui::checkbox("Zahl der Lichter zeigen", renderer.show_light_count);
        if (renderer.show_light_count) {
            ui::text_disabled("Blau: wenige Lichter je Pixel, Rot: 32 und mehr.");
        }
        ui::checkbox("Schatten der Spot- und Punktlichter", renderer.local_shadows.enabled);
        ui::begin_disabled(!renderer.local_shadows.enabled);
        constexpr f64 min_count = 0.0;
        constexpr f64 max_spots = render::atlas_spot_tiles;
        constexpr f64 max_points = render::atlas_point_lights;
        ui::set_next_item_width(160.0f);
        ui::drag_scalars("Spotlichter mit Schatten", ui::DataType::U32,
                         &renderer.local_shadows.max_spot, 1, 0.05f, &min_count, &max_spots);
        ui::set_next_item_width(160.0f);
        ui::drag_scalars("Punktlichter mit Schatten", ui::DataType::U32,
                         &renderer.local_shadows.max_point, 1, 0.05f, &min_count, &max_points);
        ui::end_disabled();
        const render::RenderStats& stats = renderer.stats();
        ui::text_disabled(std::format("{} Lichter, {} Zellen, Schatten: {} Spot, {} Punkt",
                                      stats.lights, stats.clusters, stats.shadow_spots,
                                      stats.shadow_points));
    }

    // Himmel und Nebel (R6.4): Schalter und Gitter des Renderers; Uhrzeit, Luft und Nebel stehen
    // in TimeOfDay und Atmosphere der Szene (Inspector, Entity „Himmel“).
    static void draw_sky(render::Renderer& renderer, world::World& world) {
        ui::text("Himmel und Nebel");
        ui::checkbox("Atmosphäre und Tageszeit", renderer.sky);
        ui::begin_disabled(!renderer.sky);
        ui::checkbox("Volumetrischer Nebel", renderer.fog);
        ui::begin_disabled(!renderer.fog);
        ui::checkbox("Nebel zeitlich glätten", renderer.fog_temporal);
        ui::checkbox("Lichter im Nebel", renderer.fog_local_lights);
        constexpr f64 min_cells = 8.0;
        constexpr f64 max_cells = 256.0;
        ui::set_next_item_width(160.0f);
        ui::drag_scalars("Zellen des Nebels", ui::DataType::U32, renderer.fog_cells.data(), 3, 0.2f,
                         &min_cells, &max_cells);
        ui::end_disabled();
        ui::end_disabled();
        const std::optional<render::SkySetup> sky = render::find_sky(world);
        if (!sky) {
            ui::text_disabled(
                "Szene ohne TimeOfDay und Atmosphere: Himmel als Farbe wie vor R6.4.");
            return;
        }
        const f64 hours = sky->time.hours;
        const auto whole = static_cast<i32>(hours);
        const auto minutes = static_cast<i32>((hours - static_cast<f64>(whole)) * 60.0);
        const render::RenderStats& stats = renderer.stats();
        ui::text_disabled(std::format(
            "{:02}:{:02} Uhr, Tag {}, Tempo {:g}; Nebel {}", whole, minutes, sky->time.day_of_year,
            sky->time.speed,
            stats.fog_cells > 0 ? std::format("{} Zellen", stats.fog_cells) : std::string{"aus"}));
        ui::text_disabled("Uhrzeit, Luft und Nebel: TimeOfDay und Atmosphere (Inspector).");
    }

    // Vegetation und Wind (R6.5): Schalter und Weiten des Renderers; Verteilung und Lichtung
    // stehen in Vegetation am Terrain, Stärke und Böen in Wind (Inspector, Entity „Himmel“).
    static void draw_vegetation(render::Renderer& renderer, world::World& world) {
        ui::text("Vegetation und Wind");
        const auto drag_float = [](std::string_view label, f32& value, f32 speed, f64 min,
                                   f64 max) {
            (void)ui::drag_scalars(label, ui::DataType::F32, &value, 1, speed, &min, &max);
        };
        constexpr f32 drag = 0.5f;
        ui::checkbox("Bäume und Büsche", renderer.vegetation);
        ui::begin_disabled(!renderer.vegetation);
        ui::set_next_item_width(160.0f);
        drag_float("Weite der Pflanzen (m)", renderer.vegetation_distance, drag, 10.0f, 1000.0f);
        ui::set_next_item_width(160.0f);
        drag_float("Schatten bis (m)", renderer.vegetation_shadows, drag, 0.0f, 1000.0f);
        ui::set_next_item_width(160.0f);
        drag_float("Anteil der Pflanzen", renderer.vegetation_density, 0.01f, 0.0f, 1.0f);
        ui::end_disabled();
        ui::checkbox("Gras", renderer.grass);
        ui::begin_disabled(!renderer.grass);
        ui::set_next_item_width(160.0f);
        drag_float("Weite des Grases (m)", renderer.grass_distance, drag, 5.0f, 200.0f);
        ui::set_next_item_width(160.0f);
        drag_float("Dichte des Grases", renderer.grass_density, 0.01f, 0.0f, 4.0f);
        ui::end_disabled();
        ui::checkbox("Wind", renderer.wind);
        const render::RenderStats& stats = renderer.stats();
        ui::text_disabled(
            std::format("{} Pflanzen ({} mit Schatten), Gras auf {} Chunks, {} Halmplätze",
                        stats.plants, stats.plant_shadows, stats.grass_chunks, stats.grass_blades));
        const std::optional<render::Wind> wind = render::find_wind(world);
        ui::text_disabled(
            wind ? std::format("Wind {:.1f} m/s, Böen {:.0f} %", wind->speed, wind->gusts * 100.0f)
                 : std::string{"Szene ohne Wind: Pflanzen stehen still."});
    }

    // Raytracing und globale Beleuchtung (R6.6): Schalter, Weiten und Budget; ohne die Stufe
    // Raytracing der GPU gelten nur Verdeckung im Bildraum und Umgebungslicht aus dem Himmel.
    static void draw_rays(render::Renderer& renderer) {
        ui::text("Raytracing und globale Beleuchtung");
        const auto drag_float = [](std::string_view label, f32& value, f32 speed, f64 min,
                                   f64 max) {
            ui::set_next_item_width(160.0f);
            (void)ui::drag_scalars(label, ui::DataType::F32, &value, 1, speed, &min, &max);
        };
        const auto drag_count = [](std::string_view label, u32& value, f64 min, f64 max) {
            ui::set_next_item_width(160.0f);
            (void)ui::drag_scalars(label, ui::DataType::U32, &value, 1, 0.1f, &min, &max);
        };
        const bool capable = renderer.device().capabilities().features.ray_tracing;
        ui::begin_disabled(!capable);
        ui::checkbox("Raytracing (Ray Queries)", renderer.ray_tracing);
        ui::begin_disabled(!renderer.ray_tracing);
        drag_float("Weite der TLAS (m)", renderer.ray_distance, 1.0f, 10.0f, 1000.0f);
        drag_count("BLAS-Budget (Dreiecke je Bild)", renderer.blas_budget, 1.0, 5.0e6);
        ui::checkbox("Weiche Schatten der Sonne", renderer.soft_shadows);
        drag_float("Strahlen bis (m)", renderer.soft_shadow_distance, 0.5f, 1.0f, 500.0f);
        drag_count("Strahlen je Pixel", renderer.soft_shadow_rays, 1.0, 16.0);
        drag_float("Winkel der Sonne (°)", renderer.sun_angle, 0.05f, 0.0f, 20.0f);
        ui::checkbox("Indirektes Licht (Probes)", renderer.global_illumination);
        ui::begin_disabled(!renderer.global_illumination);
        drag_float("Abstand der Probes (m)", renderer.gi_spacing, 0.05f, 0.5f, 16.0f);
        drag_count("Kaskaden", renderer.gi_cascades, 1.0, render::max_probe_cascades);
        drag_count("Strahlen je Probe", renderer.gi_rays, 16.0, 128.0);
        drag_count("Jedes n-te Bild", renderer.gi_update_period, 1.0, 64.0);
        ui::end_disabled();
        ui::end_disabled();
        ui::end_disabled();
        if (!capable) {
            ui::text_disabled("Die GPU hat die Stufe Raytracing nicht (oder --baseline).");
        }
        ui::checkbox("Verdeckung (AO)", renderer.ambient_occlusion);
        ui::begin_disabled(!renderer.ambient_occlusion);
        drag_float("Radius der Verdeckung (m)", renderer.ao_radius, 0.01f, 0.05f, 10.0f);
        drag_float("Stärke der Verdeckung", renderer.ao_strength, 0.01f, 0.0f, 4.0f);
        ui::end_disabled();
        ui::checkbox("Nur indirektes Licht zeigen", renderer.show_indirect);
        ui::checkbox("Nur Verdeckung zeigen", renderer.show_occlusion);
        const render::RenderStats& stats = renderer.stats();
        if (stats.ray_tracing) {
            ui::text_disabled(std::format("{} Instanzen in der TLAS ({} mit alter BLAS), {} BLAS "
                                          "({:.1f} MiB), {} gebaut, {} wartend",
                                          stats.ray_instances, stats.ray_stale, stats.blas_count,
                                          static_cast<f64>(stats.blas_bytes) / (1024.0 * 1024.0),
                                          stats.blas_builds, stats.blas_pending));
            ui::text_disabled(std::format("Probes {} ({} je Bild aktualisiert)", stats.probes,
                                          stats.probes_updated));
        }
        ui::text_disabled(std::format("Verdeckung: {}", stats.ambient_occlusion == 2 ? "per Strahl"
                                                        : stats.ambient_occlusion == 1
                                                            ? "im Bildraum"
                                                            : "aus"));
    }

    // Ruhiges Bild und Auflösung (R6.7): Denoiser für Verdeckung und indirektes Licht, Auflösung
    // der Szene (fest oder nach GPU-Zeit) und Impostors für ferne Pflanzen.
    static void draw_calm(render::Renderer& renderer) {
        ui::text("Ruhiges Bild und Auflösung");
        const auto drag_float = [](std::string_view label, f32& value, f32 speed, f64 min,
                                   f64 max) {
            ui::set_next_item_width(160.0f);
            (void)ui::drag_scalars(label, ui::DataType::F32, &value, 1, speed, &min, &max, "%.2f");
        };
        ui::checkbox("Denoiser (Verdeckung, indirektes Licht)", renderer.denoise);
        ui::begin_disabled(!renderer.denoise);
        constexpr f64 min_passes = 1.0;
        constexpr f64 max_passes = 5.0;
        ui::set_next_item_width(160.0f);
        ui::drag_scalars("Stufen des Filters", ui::DataType::U32, &renderer.denoise_passes, 1,
                         0.05f, &min_passes, &max_passes);
        drag_float("Länge des Verlaufs (Bilder)", renderer.denoise_history, 0.2f, 1.0, 256.0);
        ui::end_disabled();
        ui::begin_disabled(!renderer.temporal_aa);
        drag_float("Auflösung der Szene", renderer.resolution_scale, 0.005f, 0.25, 1.0);
        ui::checkbox("Dynamische Auflösung", renderer.dynamic_resolution);
        ui::begin_disabled(!renderer.dynamic_resolution);
        drag_float("Ziel der GPU-Zeit (ms)", renderer.gpu_target_ms, 0.1f, 1.0, 100.0);
        drag_float("Kleinste Auflösung", renderer.min_resolution_scale, 0.005f, 0.25, 1.0);
        ui::end_disabled();
        ui::end_disabled();
        if (!renderer.temporal_aa) {
            ui::text_disabled("Ohne TAA rechnet die Szene in voller Größe.");
        }
        ui::checkbox("Impostors für ferne Pflanzen", renderer.impostors);
        ui::begin_disabled(!renderer.impostors);
        drag_float("Impostors ab (m)", renderer.impostor_distance, 0.5f, 10.0, 1000.0);
        ui::end_disabled();
        const render::RenderStats& stats = renderer.stats();
        ui::text_disabled(
            std::format("Szene {} × {} ({:.0f} %), {}; Impostors: {} Pflanzen auf "
                        "{} Chunks, {} Atlanten ({} im Bau)",
                        stats.scene_width, stats.scene_height, stats.resolution_scale * 100.0f,
                        stats.denoised ? "entrauscht" : "ohne Denoiser", stats.impostor_plants,
                        stats.impostor_chunks, stats.impostor_atlases, stats.impostor_baking));
    }

    // Feuer, Spuren und Kamera (R6.8). Die Werte der Effekte stehen in den Komponenten
    // (ParticleEmitter, Decal, SpotLight, PostProcess der Kamera).
    static void draw_effects(render::Renderer& renderer) {
        ui::text("Feuer, Spuren und Kamera");
        ui::checkbox("GPU-Partikel", renderer.particles);
        ui::begin_disabled(!renderer.particles);
        constexpr f64 min_budget = 256.0;
        constexpr f64 max_budget = 262144.0;
        ui::set_next_item_width(160.0f);
        ui::drag_scalars("Budget (Partikel)", ui::DataType::U32, &renderer.particle_budget, 1,
                         64.0f, &min_budget, &max_budget);
        ui::checkbox("Weich vor Flächen", renderer.soft_particles);
        ui::end_disabled();
        ui::checkbox("Decals", renderer.decals);
        ui::checkbox("Lichtmasken und Lichtprofile (IES)", renderer.light_masks);
        ui::checkbox("Kameraeffekte", renderer.camera_effects);
        ui::begin_disabled(!renderer.camera_effects);
        constexpr f64 min_samples = 1.0;
        constexpr f64 max_dof = 64.0;
        constexpr f64 max_blur = 32.0;
        ui::set_next_item_width(160.0f);
        ui::drag_scalars("Proben der Tiefenschärfe", ui::DataType::U32, &renderer.dof_samples, 1,
                         0.1f, &min_samples, &max_dof);
        ui::set_next_item_width(160.0f);
        ui::drag_scalars("Proben der Bewegungsunschärfe", ui::DataType::U32,
                         &renderer.motion_blur_samples, 1, 0.1f, &min_samples, &max_blur);
        ui::end_disabled();
        const render::RenderStats& stats = renderer.stats();
        ui::text_disabled(std::format("{} Emitter ({} Plätze, {} ohne Platz), {} Decals ({} ohne), "
                                      "{} Lichter mit Maske{}{}{}",
                                      stats.emitters, stats.particle_slots, stats.emitters_skipped,
                                      stats.decals, stats.decals_skipped, stats.masked_lights,
                                      stats.depth_of_field ? ", Tiefenschärfe" : "",
                                      stats.motion_blur ? ", Bewegungsunschärfe" : "",
                                      stats.lens_flare ? ", Linsenreflexe" : ""));
    }

    static void draw_other(render::Renderer& renderer) {
        ui::text("Weiteres");
        ui::checkbox("Schatten der Sonne", renderer.shadows.enabled);
        ui::checkbox("Verdeckte Meshlets aussortieren", renderer.occlusion_culling);
        ui::checkbox("Mesh Shader (wenn die GPU sie kann)", renderer.use_mesh_shaders);
        ui::checkbox("Kaskaden einfärben", renderer.show_cascades);
        ui::checkbox("Bewegungsvektoren zeigen", renderer.show_motion);
        if (renderer.show_motion) {
            ui::text_disabled("Rot: Bewegung nach rechts, Grün: nach unten; Grau steht still.");
        }
    }

    static void draw_costs(const render::GpuProfiler& profiler) {
        ui::text("Kosten auf der GPU");
        if (!profiler.active()) {
            ui::text_disabled("Keine Zeitstempel auf diesem Gerät");
            return;
        }
        f64 sum = 0.0;
        for (const render::PassGroup& group : render::grouped_pass_times(profiler)) {
            if (!render::is_post_pass(group.name)) {
                continue;
            }
            sum += group.milliseconds;
            ui::text(
                std::format("  {:<20} {:7.3f} ms{}", group.name, group.milliseconds,
                            group.count > 1 ? std::format(" ({}×)", group.count) : std::string{}));
        }
        ui::text(std::format("  {:<20} {:7.3f} ms von {:.3f} ms", "Bildaufbau", sum,
                             profiler.total_ms()));
        // Lichter (R6.3): Zellen, Atlas und die Vorwärts-Pässe, die sie lesen; seit R6.4 Himmel
        // und Nebel, seit R6.7 Denoiser und Impostors, seit R6.8 Partikel und Kameraeffekte.
        for (const render::PassGroup& group : render::grouped_pass_times(profiler)) {
            if (render::is_light_pass(group.name) || render::is_sky_pass(group.name) ||
                group.name == render::grass_pass_name || render::is_ray_pass(group.name) ||
                render::is_denoise_pass(group.name) || group.name == render::impostor_pass_name ||
                render::is_effect_pass(group.name)) {
                ui::text(std::format("  {:<20} {:7.3f} ms", group.name, group.milliseconds));
            }
        }
    }
};

} // namespace editor
