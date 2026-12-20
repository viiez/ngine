module;

#include <optional>
#include <string_view>

// Qualitätsstufen des Renderers (R6.1, REND-17): Eine Stufe gibt Werte für alle Effekte vor;
// einzelne Werte lassen sich danach überschreiben. Jede Iteration von R6 ordnet ihre Effekte hier
// ein, der Benchmark in R7 läuft über dieselben Stufen.
export module ngine.render:settings;

import ngine.core;

export namespace ngine::render {

enum class Quality : u8 { Low, Medium, High, Ultra };
inline constexpr u32 quality_count = 4;

struct RenderSettings {
    Quality quality = Quality::High;
    // Schatten der Sonne: an oder aus, Kantenlänge jeder Kaskade in Texeln.
    bool shadows = true;
    u32 shadow_resolution = 2048;
    // Verdeckte Meshlets über das Hi-Z aussortieren.
    bool occlusion_culling = true;
    // Bildaufbau (R6.2): temporale Kantenglättung und wie stark danach nachgeschärft wird, Bloom
    // mit seiner Zahl verkleinerter Stufen, automatische Belichtung.
    bool temporal_aa = true;
    f32 sharpen = 0.25f;
    bool bloom = true;
    u32 bloom_levels = 6;
    bool auto_exposure = true;
    // Lichter im Dunkeln (R6.3): Zellen des Froxel-Gitters für die Lichter (über das Bild und in
    // der Tiefe), Schatten der Spot- und Punktlichter mit Kantenlänge des Atlas und Budget.
    u32 cluster_x = 32;
    u32 cluster_y = 18;
    u32 cluster_z = 48;
    bool local_shadows = true;
    u32 shadow_atlas = 4096;
    u32 spot_shadows = 8;
    u32 point_shadows = 2;
    // Himmel und Nebel (R6.4): Atmosphäre mit Tabellen und Luftperspektive, volumetrischer Nebel
    // im Froxel-Gitter (Zellen über das Bild und in der Tiefe), über Bilder geglättet, und die
    // Lichtkegel lokaler Lichter darin.
    bool sky = true;
    bool fog = true;
    u32 fog_x = 160;
    u32 fog_y = 90;
    u32 fog_z = 64;
    bool fog_temporal = true;
    bool fog_local_lights = true;
    // Vegetation (R6.5): Bäume und Büsche bis vegetation_distance Meter (die letzten 20 % blenden
    // aus), Schatten bis vegetation_shadows, Anteil der gezeichneten Pflanzen (0 bis 1); Gras bis
    // grass_distance mit einem Faktor auf die Dichte der Halme. Die Verteilung und die Stämme der
    // Physik hängen nicht davon ab.
    bool vegetation = true;
    f32 vegetation_distance = 250.0f;
    f32 vegetation_shadows = 80.0f;
    f32 vegetation_density = 1.0f;
    bool grass = true;
    f32 grass_distance = 50.0f;
    f32 grass_density = 1.0f;
    // Raytracing und globale Beleuchtung (R6.6): wirkt nur mit der Stufe Raytracing der GPU, sonst
    // gelten die Rückfälle (Schatten aus den Kaskaden, Verdeckung im Bildraum, Umgebungslicht aus
    // dem Himmel). Instanzen bis ray_distance Meter kommen in die TLAS, Terrain nur in den Stufen 0
    // und 1; neue BLAS mit zusammen höchstens blas_budget Dreiecken je Bild.
    bool ray_tracing = true;
    f32 ray_distance = 150.0f;
    u32 blas_budget = 250000;
    // Weiche Schatten der Sonne per Strahl bis soft_shadow_distance Meter von der Fläche zur
    // Sonne (was dahinter liegt, werfen die Kaskaden), die Sonne als Scheibe mit sun_angle Grad,
    // soft_shadow_rays Strahlen je Pixel, geschichtet über die Scheibe.
    bool soft_shadows = true;
    f32 soft_shadow_distance = 60.0f;
    u32 soft_shadow_rays = 4;
    f32 sun_angle = 1.5f;
    // Verdeckung des Umgebungslichts (AO): per Strahl (ao_rays je Pixel) mit Raytracing, sonst im
    // Bildraum (ao_samples Proben je Pixel), bis ao_radius Meter.
    bool ambient_occlusion = true;
    f32 ao_radius = 1.0f;
    f32 ao_strength = 1.0f;
    u32 ao_samples = 8;
    u32 ao_rays = 1;
    // Indirektes Licht über Probes um die Kamera (nur mit Raytracing): Probes je Achse, Abstand in
    // der feinsten Kaskade, Kaskaden (je viermal so grob), Strahlen je Probe; jede Probe kommt
    // jedes gi_update_period-te Bild dran.
    bool global_illumination = true;
    u32 gi_probes_x = 24;
    u32 gi_probes_y = 12;
    u32 gi_probes_z = 24;
    f32 gi_spacing = 2.0f;
    u32 gi_cascades = 2;
    u32 gi_rays = 96;
    u32 gi_update_period = 4;
    // Ruhiges Bild (R6.7): Denoiser für Verdeckung und indirektes Licht nach dem Muster von SVGF,
    // Verlauf je Pixel über die Bewegungsvektoren (höchstens denoise_history Bilder), danach
    // denoise_passes Stufen eines Filters im Bild mit Kanten aus Tiefe und Normale.
    bool denoise = true;
    u32 denoise_passes = 3;
    f32 denoise_history = 32.0f;
    // Hochskalieren (R6.7): Die Szene rechnet in resolution_scale mal der Auflösung des Fensters,
    // das TAA rechnet auf die volle Auflösung hoch (TAAU). Mit dynamic_resolution folgt der Faktor
    // einem Ziel für die GPU-Zeit (gpu_target_ms) zwischen min_resolution_scale und
    // resolution_scale.
    f32 resolution_scale = 1.0f;
    bool dynamic_resolution = false;
    f32 gpu_target_ms = 16.6f;
    f32 min_resolution_scale = 0.5f;
    // Impostors (R6.7, TD-77): Bäume und Büsche ab impostor_distance Metern als Ansicht aus einer
    // Atlas-Textur statt als Netz, die letzten 15 % davor überblendet.
    bool impostors = true;
    f32 impostor_distance = 90.0f;
    // Feuer, Spuren und Kamera (R6.8): GPU-Partikel mit höchstens particle_budget Partikeln
    // gleichzeitig (verteilt auf die Emitter), weich an Geometrie; Decals; Lichtmasken und
    // Lichtprofile; Kameraeffekte mit dof_samples Proben der Tiefenschärfe und
    // motion_blur_samples Proben der Bewegungsunschärfe je Pixel.
    bool particles = true;
    u32 particle_budget = 16384;
    bool soft_particles = true;
    bool decals = true;
    bool light_masks = true;
    bool camera_effects = true;
    u32 dof_samples = 16;
    u32 motion_blur_samples = 8;
};

// Vorgaben einer Stufe.
[[nodiscard]] RenderSettings quality_settings(Quality quality);
// Name der Stufe, wie die Kommandozeile ihn nimmt: niedrig, mittel, hoch, ultra.
[[nodiscard]] std::string_view quality_name(Quality quality);
// Stufe aus ihrem Namen (deutsch oder englisch, Groß- und Kleinschreibung egal) oder ihrer Nummer
// 0 bis 3.
[[nodiscard]] std::optional<Quality> parse_quality(std::string_view text);

} // namespace ngine::render
