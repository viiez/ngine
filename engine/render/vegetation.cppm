module;

#include <array>
#include <optional>
#include <string_view>

// Vegetation und Wind im Renderer (NAT-01, NAT-02, R6.5, ADR 0060): der Wind als globale
// Komponente, seine Werte im Frame und die Rechnungen des Shaders (wind.slang) zum Testen ohne
// GPU, die eingebauten Formen der Pflanzen und die Plätze der Halme je Chunk. Die Verteilung der
// Bäume und Büsche rechnet die Welt (world::TerrainData::plants), der Renderer zeichnet sie als
// Instanzen mit Meshlets; Gras entsteht im Shader (grass.slang).
export module ngine.render:vegetation;

import ngine.core;
import ngine.math;
import ngine.asset;
import ngine.world;

export namespace ngine::render {

// Wind der Welt (NAT-02). Eine globale Komponente wie TimeOfDay, repliziert und in der Szene
// gespeichert: Alle Rechner sehen dieselben Böen, weil das Feld nur aus Ort und Zeit der Welt
// folgt. Pflanzen biegen sich danach, und der Nebel zieht mit ihm (statt Atmosphere::fog_wind).
struct Wind {
    // Richtung, in die der Wind weht (x, z; y zählt nicht).
    math::Vec3 direction{2.0f, 0.0f, 1.0f};
    // Mittlere Geschwindigkeit in m/s (mit der Richtung wie Atmosphere::fog_wind vor R6.5).
    f32 speed = 2.236f;
    // Anteil der Böen 0 bis 1: Die Stärke schwankt zwischen (1 − gusts) und (1 + gusts) mal speed.
    f32 gusts = 0.6f;
    // Größe der Böen in Metern; sie ziehen mit dem Wind. Das Feld wiederholt sich nach wind_cells
    // Böen (200 m), das teilt runde Entfernungen wie die 10 000 km von --far.
    f32 gust_size = 25.0f;
};

// Periode des Rauschens der Böen in Zellen und der Zeit in Sekunden (wie wind.slang).
inline constexpr u32 wind_cells = 8;
inline constexpr f64 wind_period = 600.0;

// Werte des Winds in einem Frame (GpuFrame::wind, wind_noise, wind_previous).
struct WindFrame {
    // xy Richtung (x, z), z Stärke (speed / 10 m/s), w Anteil der Böen.
    math::Vec4 wind;
    // xy Versatz des Felds in Metern (kamerarelativ, eingerastet), z 1 / gust_size, w Zeit.
    math::Vec4 noise;
    // Dasselbe für den letzten Frame, relativ zur Kamera dieses Frames.
    math::Vec4 previous;
};

// Werte für die Kamera an camera zur Zeit time (Sekunden der Welt); previous_time ist die Zeit des
// letzten Frames.
[[nodiscard]] WindFrame wind_frame(const Wind& wind, math::DVec3 camera, f64 time,
                                   f64 previous_time) noexcept;
// Geschwindigkeit des Winds in m/s (y = 0).
[[nodiscard]] math::Vec3 wind_velocity(const Wind& wind) noexcept;
// Stärke der Böen 0 bis 1 an einer Stelle des Felds (Koordinaten in Böen), wie wind_gust() im
// Shader.
[[nodiscard]] f32 wind_gust(math::Vec2 p) noexcept;
// Biegung an der Spitze je Meter Ausschlag (x, z), wie wind_bend() im Shader; root kamerarelativ.
[[nodiscard]] math::Vec2 wind_bend(const WindFrame& frame, math::Vec3 root, f32 phase,
                                   bool previous = false) noexcept;
// Obergrenze von |wind_bend()| für diesen Wind (Hülle der Pflanzen beim Prüfen der Meshlets).
[[nodiscard]] f32 wind_max_bend(const Wind& wind) noexcept;
// Der erste Wind der Welt.
[[nodiscard]] std::optional<Wind> find_wind(world::World& world);

// Eingebaute Form einer Pflanzenart (world::PlantShape) in der Größe 1: Stamm und Krone als
// Teilnetze (der Stamm ist leer beim Busch), Fußpunkt im Ursprung, y oben, Höhe kind.height.
struct PlantModel {
    asset::Primitive trunk;
    asset::Primitive crown;
    f32 height = 0.0f;
    // Größter Abstand eines Punkts von der Hochachse.
    f32 radius = 0.0f;
};
[[nodiscard]] PlantModel build_plant_model(const world::VegetationKind& kind);

// Wie weit eine Art zu sehen ist: kleine Pflanzen (unter 2 m) nur bis 40 % der Weite der
// Vegetation.
[[nodiscard]] f32 plant_distance(const world::VegetationKind& kind, f32 distance) noexcept;

// Plätze für Halme je Dreieck eines Chunks, dessen nächster Punkt distance Meter von der Kamera
// entfernt ist: genug für die Dichte (Halme je m²) auf Dreiecken bis 0,25 m², in der Ferne
// weniger. 0 heißt: Der Chunk bekommt kein Gras.
[[nodiscard]] u32 grass_slots(f32 distance, f32 start, f32 end, f32 density) noexcept;
inline constexpr u32 max_grass_slots = 8;

// Name des Passes, der das Gras zeichnet (GPU-Zeiten, Fenster „Rendering“).
inline constexpr std::string_view grass_pass_name = "Gras";

} // namespace ngine::render
