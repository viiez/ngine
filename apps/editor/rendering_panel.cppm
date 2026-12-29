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
import ngine.scene;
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
        if (ui::combo("Quality level", current, names)) {
            renderer.apply_settings(
                render::quality_settings(static_cast<render::Quality>(current)));
        }
        ui::text_disabled("Sets all values below to the defaults of the level.");
    }

    static void draw_post(render::Renderer& renderer, world::World& world) {
        ui::text("Image composition");
        ui::checkbox("Temporal anti-aliasing (TAA)", renderer.temporal_aa);
        ui::begin_disabled(!renderer.temporal_aa);
        constexpr f64 min_sharpen = 0.0;
        constexpr f64 max_sharpen = 1.0;
        ui::set_next_item_width(160.0f);
        ui::drag_scalars("Sharpening", ui::DataType::F32, &renderer.sharpen, 1, 0.005f,
                         &min_sharpen, &max_sharpen, "%.2f");
        ui::end_disabled();
        ui::checkbox("Bloom", renderer.bloom);
        ui::begin_disabled(!renderer.bloom);
        constexpr f64 min_levels = 1.0;
        constexpr f64 max_levels = 8.0;
        ui::set_next_item_width(160.0f);
        ui::drag_scalars("Bloom levels", ui::DataType::U32, &renderer.bloom_levels, 1, 0.05f,
                         &min_levels, &max_levels);
        ui::end_disabled();
        ui::checkbox("Automatic exposure", renderer.auto_exposure);
        // Woher die Werte der Kamera kommen: im Editor von der ersten Kamera der Szene.
        const std::optional<render::CameraView> camera = render::find_camera(world);
        if (camera && camera->post) {
            ui::text_disabled(std::format("Camera of the scene: bloom {:.3f}, exposure {:+.1f} to "
                                          "{:+.1f} EV, compensation {:+.1f} EV",
                                          camera->post->bloom_intensity, camera->post->exposure_min,
                                          camera->post->exposure_max,
                                          camera->post->exposure_compensation));
        } else {
            ui::text_disabled("No camera with PostProcess in the scene: defaults apply.");
        }
        ui::text_disabled(
            "Limits, bloom and color grading: PostProcess of the camera (Inspector).");
    }

    static void draw_lights(render::Renderer& renderer) {
        ui::text("Lights");
        ui::checkbox("Lights in cells (clustered shading)", renderer.clustered_lights);
        ui::checkbox("Show the number of lights", renderer.show_light_count);
        if (renderer.show_light_count) {
            ui::text_disabled("Blue: few lights per pixel, red: 32 and more.");
        }
        ui::checkbox("Shadows of the spot and point lights", renderer.local_shadows.enabled);
        ui::begin_disabled(!renderer.local_shadows.enabled);
        constexpr f64 min_count = 0.0;
        constexpr f64 max_spots = render::atlas_spot_tiles;
        constexpr f64 max_points = render::atlas_point_lights;
        ui::set_next_item_width(160.0f);
        ui::drag_scalars("Spot lights with shadows", ui::DataType::U32,
                         &renderer.local_shadows.max_spot, 1, 0.05f, &min_count, &max_spots);
        ui::set_next_item_width(160.0f);
        ui::drag_scalars("Point lights with shadows", ui::DataType::U32,
                         &renderer.local_shadows.max_point, 1, 0.05f, &min_count, &max_points);
        ui::end_disabled();
        const render::RenderStats& stats = renderer.stats();
        ui::text_disabled(std::format("{} lights, {} cells, shadows: {} spot, {} point",
                                      stats.lights, stats.clusters, stats.shadow_spots,
                                      stats.shadow_points));
    }

    // Himmel und Nebel (R6.4): Schalter und Gitter des Renderers; Uhrzeit, Luft und Nebel stehen
    // in TimeOfDay und Atmosphere der Szene (Inspector, Entity „Sky“).
    static void draw_sky(render::Renderer& renderer, world::World& world) {
        ui::text("Sky and fog");
        ui::checkbox("Atmosphere and time of day", renderer.sky);
        ui::begin_disabled(!renderer.sky);
        ui::checkbox("Volumetric fog", renderer.fog);
        ui::begin_disabled(!renderer.fog);
        ui::checkbox("Smooth the fog over time", renderer.fog_temporal);
        ui::checkbox("Lights in the fog", renderer.fog_local_lights);
        constexpr f64 min_cells = 8.0;
        constexpr f64 max_cells = 256.0;
        ui::set_next_item_width(160.0f);
        ui::drag_scalars("Fog cells", ui::DataType::U32, renderer.fog_cells.data(), 3, 0.2f,
                         &min_cells, &max_cells);
        ui::end_disabled();
        ui::end_disabled();
        const std::optional<scene::SkySetup> sky = scene::find_sky(world);
        if (!sky) {
            ui::text_disabled(
                "Scene without TimeOfDay and Atmosphere: sky as a color as before R6.4.");
            return;
        }
        const f64 hours = sky->time.hours;
        const auto whole = static_cast<i32>(hours);
        const auto minutes = static_cast<i32>((hours - static_cast<f64>(whole)) * 60.0);
        const render::RenderStats& stats = renderer.stats();
        ui::text_disabled(std::format("{:02}:{:02}, day {}, speed {:g}; fog {}", whole, minutes,
                                      sky->time.day_of_year, sky->time.speed,
                                      stats.fog_cells > 0 ? std::format("{} cells", stats.fog_cells)
                                                          : std::string{"off"}));
        ui::text_disabled("Time, air and fog: TimeOfDay and Atmosphere (Inspector).");
    }

    // Vegetation und Wind (R6.5): Schalter und Weiten des Renderers; Verteilung und Lichtung
    // stehen in Vegetation am Terrain, Stärke und Böen in Wind (Inspector, Entity „Sky“).
    static void draw_vegetation(render::Renderer& renderer, world::World& world) {
        ui::text("Vegetation and wind");
        const auto drag_float = [](std::string_view label, f32& value, f32 speed, f64 min,
                                   f64 max) {
            (void)ui::drag_scalars(label, ui::DataType::F32, &value, 1, speed, &min, &max);
        };
        constexpr f32 drag = 0.5f;
        ui::checkbox("Trees and bushes", renderer.vegetation);
        ui::begin_disabled(!renderer.vegetation);
        ui::set_next_item_width(160.0f);
        drag_float("Plant distance (m)", renderer.vegetation_distance, drag, 10.0f, 1000.0f);
        ui::set_next_item_width(160.0f);
        drag_float("Shadows up to (m)", renderer.vegetation_shadows, drag, 0.0f, 1000.0f);
        ui::set_next_item_width(160.0f);
        drag_float("Fraction of the plants", renderer.vegetation_density, 0.01f, 0.0f, 1.0f);
        ui::end_disabled();
        ui::checkbox("Grass", renderer.grass);
        ui::begin_disabled(!renderer.grass);
        ui::set_next_item_width(160.0f);
        drag_float("Grass distance (m)", renderer.grass_distance, drag, 5.0f, 200.0f);
        ui::set_next_item_width(160.0f);
        drag_float("Grass density", renderer.grass_density, 0.01f, 0.0f, 4.0f);
        ui::end_disabled();
        ui::checkbox("Wind", renderer.wind);
        const render::RenderStats& stats = renderer.stats();
        ui::text_disabled(
            std::format("{} plants ({} with shadows), grass on {} chunks, {} blade slots",
                        stats.plants, stats.plant_shadows, stats.grass_chunks, stats.grass_blades));
        const std::optional<scene::Wind> wind = render::find_wind(world);
        ui::text_disabled(
            wind ? std::format("Wind {:.1f} m/s, gusts {:.0f} %", wind->speed, wind->gusts * 100.0f)
                 : std::string{"Scene without wind: plants stand still."});
    }

    // Raytracing und globale Beleuchtung (R6.6): Schalter, Weiten und Budget; ohne die Stufe
    // Raytracing der GPU gelten nur Verdeckung im Bildraum und Umgebungslicht aus dem Himmel.
    static void draw_rays(render::Renderer& renderer) {
        ui::text("Raytracing and global illumination");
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
        drag_float("TLAS distance (m)", renderer.ray_distance, 1.0f, 10.0f, 1000.0f);
        drag_count("BLAS budget (triangles per frame)", renderer.blas_budget, 1.0, 5.0e6);
        ui::checkbox("Soft sun shadows", renderer.soft_shadows);
        drag_float("Rays up to (m)", renderer.soft_shadow_distance, 0.5f, 1.0f, 500.0f);
        drag_count("Rays per pixel", renderer.soft_shadow_rays, 1.0, 16.0);
        drag_float("Sun angle (°)", renderer.sun_angle, 0.05f, 0.0f, 20.0f);
        ui::checkbox("Indirect light (probes)", renderer.global_illumination);
        ui::begin_disabled(!renderer.global_illumination);
        drag_float("Probe spacing (m)", renderer.gi_spacing, 0.05f, 0.5f, 16.0f);
        drag_count("Cascades", renderer.gi_cascades, 1.0, render::max_probe_cascades);
        drag_count("Rays per probe", renderer.gi_rays, 16.0, 128.0);
        drag_count("Every n-th frame", renderer.gi_update_period, 1.0, 64.0);
        ui::end_disabled();
        ui::end_disabled();
        ui::end_disabled();
        if (!capable) {
            ui::text_disabled("The GPU does not have the raytracing feature (or --baseline).");
        }
        ui::checkbox("Occlusion (AO)", renderer.ambient_occlusion);
        ui::begin_disabled(!renderer.ambient_occlusion);
        drag_float("Occlusion radius (m)", renderer.ao_radius, 0.01f, 0.05f, 10.0f);
        drag_float("Occlusion strength", renderer.ao_strength, 0.01f, 0.0f, 4.0f);
        ui::end_disabled();
        ui::checkbox("Show only indirect light", renderer.show_indirect);
        ui::checkbox("Show only occlusion", renderer.show_occlusion);
        const render::RenderStats& stats = renderer.stats();
        if (stats.ray_tracing) {
            ui::text_disabled(std::format("{} instances in the TLAS ({} with an old BLAS), {} BLAS "
                                          "({:.1f} MiB), {} built, {} waiting",
                                          stats.ray_instances, stats.ray_stale, stats.blas_count,
                                          static_cast<f64>(stats.blas_bytes) / (1024.0 * 1024.0),
                                          stats.blas_builds, stats.blas_pending));
            ui::text_disabled(std::format("Probes {} ({} updated per frame)", stats.probes,
                                          stats.probes_updated));
        }
        ui::text_disabled(std::format("Occlusion: {}", stats.ambient_occlusion == 2 ? "by ray"
                                                       : stats.ambient_occlusion == 1
                                                           ? "in screen space"
                                                           : "off"));
    }

    // Ruhiges Bild und Auflösung (R6.7): Denoiser für Verdeckung und indirektes Licht, Auflösung
    // der Szene (fest oder nach GPU-Zeit) und Impostors für ferne Pflanzen.
    static void draw_calm(render::Renderer& renderer) {
        ui::text("Stable image and resolution");
        const auto drag_float = [](std::string_view label, f32& value, f32 speed, f64 min,
                                   f64 max) {
            ui::set_next_item_width(160.0f);
            (void)ui::drag_scalars(label, ui::DataType::F32, &value, 1, speed, &min, &max, "%.2f");
        };
        ui::checkbox("Denoiser (occlusion, indirect light)", renderer.denoise);
        ui::begin_disabled(!renderer.denoise);
        constexpr f64 min_passes = 1.0;
        constexpr f64 max_passes = 5.0;
        ui::set_next_item_width(160.0f);
        ui::drag_scalars("Filter levels", ui::DataType::U32, &renderer.denoise_passes, 1, 0.05f,
                         &min_passes, &max_passes);
        drag_float("History length (frames)", renderer.denoise_history, 0.2f, 1.0, 256.0);
        ui::end_disabled();
        ui::begin_disabled(!renderer.temporal_aa);
        drag_float("Scene resolution", renderer.resolution_scale, 0.005f, 0.25, 1.0);
        ui::checkbox("Dynamic resolution", renderer.dynamic_resolution);
        ui::begin_disabled(!renderer.dynamic_resolution);
        drag_float("Target GPU time (ms)", renderer.gpu_target_ms, 0.1f, 1.0, 100.0);
        drag_float("Smallest resolution", renderer.min_resolution_scale, 0.005f, 0.25, 1.0);
        ui::end_disabled();
        ui::end_disabled();
        if (!renderer.temporal_aa) {
            ui::text_disabled("Without TAA the scene is rendered at full size.");
        }
        ui::checkbox("Impostors for distant plants", renderer.impostors);
        ui::begin_disabled(!renderer.impostors);
        drag_float("Impostors from (m)", renderer.impostor_distance, 0.5f, 10.0, 1000.0);
        ui::end_disabled();
        const render::RenderStats& stats = renderer.stats();
        ui::text_disabled(
            std::format("Scene {} × {} ({:.0f} %), {}; impostors: {} plants on {} chunks, {} "
                        "atlases ({} building)",
                        stats.scene_width, stats.scene_height, stats.resolution_scale * 100.0f,
                        stats.denoised ? "denoised" : "without denoiser", stats.impostor_plants,
                        stats.impostor_chunks, stats.impostor_atlases, stats.impostor_baking));
    }

    // Feuer, Spuren und Kamera (R6.8). Die Werte der Effekte stehen in den Komponenten
    // (ParticleEmitter, Decal, SpotLight, PostProcess der Kamera).
    static void draw_effects(render::Renderer& renderer) {
        ui::text("Fire, traces and camera");
        ui::checkbox("GPU particles", renderer.particles);
        ui::begin_disabled(!renderer.particles);
        constexpr f64 min_budget = 256.0;
        constexpr f64 max_budget = 262144.0;
        ui::set_next_item_width(160.0f);
        ui::drag_scalars("Budget (particles)", ui::DataType::U32, &renderer.particle_budget, 1,
                         64.0f, &min_budget, &max_budget);
        ui::checkbox("Soft near surfaces", renderer.soft_particles);
        ui::end_disabled();
        ui::checkbox("Decals", renderer.decals);
        ui::checkbox("Light masks and light profiles (IES)", renderer.light_masks);
        ui::checkbox("Camera effects", renderer.camera_effects);
        ui::begin_disabled(!renderer.camera_effects);
        constexpr f64 min_samples = 1.0;
        constexpr f64 max_dof = 64.0;
        constexpr f64 max_blur = 32.0;
        ui::set_next_item_width(160.0f);
        ui::drag_scalars("Depth of field samples", ui::DataType::U32, &renderer.dof_samples, 1,
                         0.1f, &min_samples, &max_dof);
        ui::set_next_item_width(160.0f);
        ui::drag_scalars("Motion blur samples", ui::DataType::U32, &renderer.motion_blur_samples, 1,
                         0.1f, &min_samples, &max_blur);
        ui::end_disabled();
        const render::RenderStats& stats = renderer.stats();
        ui::text_disabled(std::format("{} emitters ({} slots, {} without a slot), {} decals ({} "
                                      "without), {} lights with a mask{}{}{}",
                                      stats.emitters, stats.particle_slots, stats.emitters_skipped,
                                      stats.decals, stats.decals_skipped, stats.masked_lights,
                                      stats.depth_of_field ? ", depth of field" : "",
                                      stats.motion_blur ? ", motion blur" : "",
                                      stats.lens_flare ? ", lens flare" : ""));
    }

    static void draw_other(render::Renderer& renderer) {
        ui::text("More");
        ui::checkbox("Sun shadows", renderer.shadows.enabled);
        ui::checkbox("Cull occluded meshlets", renderer.occlusion_culling);
        ui::checkbox("Mesh shader (if the GPU supports it)", renderer.use_mesh_shaders);
        ui::checkbox("Tint the cascades", renderer.show_cascades);
        ui::checkbox("Show motion vectors", renderer.show_motion);
        if (renderer.show_motion) {
            ui::text_disabled("Red: motion to the right, green: down; gray stands still.");
        }
    }

    static void draw_costs(const render::GpuProfiler& profiler) {
        ui::text("Cost on the GPU");
        if (!profiler.active()) {
            ui::text_disabled("No timestamps on this device");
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
        ui::text(std::format("  {:<20} {:7.3f} ms of {:.3f} ms", "Image composition", sum,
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
