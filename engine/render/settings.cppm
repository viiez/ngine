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
};

// Vorgaben einer Stufe.
[[nodiscard]] RenderSettings quality_settings(Quality quality);
// Name der Stufe, wie die Kommandozeile ihn nimmt: niedrig, mittel, hoch, ultra.
[[nodiscard]] std::string_view quality_name(Quality quality);
// Stufe aus ihrem Namen (deutsch oder englisch, Groß- und Kleinschreibung egal) oder ihrer Nummer
// 0 bis 3.
[[nodiscard]] std::optional<Quality> parse_quality(std::string_view text);

} // namespace ngine::render
