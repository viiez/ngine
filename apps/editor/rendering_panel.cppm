module;

#include <array>
#include <format>
#include <optional>
#include <string>
#include <vector>

// Fenster „Rendering“ des Editors (R6.2): Qualitätsstufe, Schalter und Regler des Bildaufbaus
// (TAA, Nachschärfen, Bloom, automatische Belichtung), seit R6.3 der Lichter (Zellen, Schatten der
// Spot- und Punktlichter), seit R6.4 von Himmel und Nebel und weitere Schalter des Renderers, dazu
// die Kosten der Pässe des Bildaufbaus, der Lichter und des Himmels auf der GPU. Die Werte der
// Kamera (Grenzen der Belichtung, Bloom, Farbkorrektur) stehen in ihrer Komponente PostProcess im
// Inspector.
export module editor.rendering;

import ngine.core;
import ngine.editor_ui;
import ngine.render;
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
        // und Nebel.
        for (const render::PassGroup& group : render::grouped_pass_times(profiler)) {
            if (render::is_light_pass(group.name) || render::is_sky_pass(group.name)) {
                ui::text(std::format("  {:<20} {:7.3f} ms", group.name, group.milliseconds));
            }
        }
    }
};

} // namespace editor
