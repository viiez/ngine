module;

#include <array>
#include <span>
#include <vector>

// Schatten der Spot- und Punktlichter (R6.3, TD-25, ADR 0058): Kacheln in einem Atlas, ein
// Budget je Qualitätsstufe, Vorrang nach Nähe und Größe auf dem Bild. Die Rechnungen stehen ohne
// GPU hier: Auswahl, Aufteilung des Atlas, Matrizen der Kacheln. Dazu das Flackern der Lichter.
export module ngine.render:local_shadows;

import ngine.core;
import ngine.math;
import :lights;

export namespace ngine::render {

// Ein Blick, aus dem eine Schattenkarte entsteht: Kaskade der Sonne oder Kachel des Atlas, wie
// scene.slang ihn liest (96 Bytes).
struct GpuShadowView {
    // Zeilen der Matrix von kamerarelativen Weltkoordinaten in Clip-Koordinaten. Bei Kacheln des
    // Atlas ist die Abbildung in die Kachel schon enthalten.
    math::Vec4 rows[4];
    // Kachel im Atlas in Texturkoordinaten: min (xy), max (zw).
    math::Vec4 rect;
    // x: Kantenlänge eines Texels in Metern je Meter Abstand vom Licht, y: nahe Ebene.
    math::Vec4 params;
};
static_assert(sizeof(GpuShadowView) == 96);

// Schatten der lokalen Lichter: Atlas und wie viele Lichter gleichzeitig Schatten werfen.
struct LocalShadowSettings {
    bool enabled = true;
    // Kantenlänge des Atlas in Texeln. Spotlichter bekommen Kacheln von einem Viertel, Punktlichter
    // sechs Kacheln von einem Achtel.
    u32 atlas_resolution = 4096;
    u32 max_spot = 8;
    u32 max_point = 2;
    // Versatz des gelesenen Punkts entlang der Normale in Texeln der Kachel.
    f32 normal_offset = 1.5f;
};

// Höchstens so viele Spot- und Punktlichter passen in die feste Aufteilung des Atlas.
inline constexpr u32 atlas_spot_tiles = 8;
inline constexpr u32 atlas_point_lights = 5;

// Rechteck einer Kachel in Texeln des Atlas (Ursprung oben links).
struct AtlasTile {
    u32 x = 0;
    u32 y = 0;
    u32 size = 0;
};

// Kachel des Spotlichts index (0 bis 7): obere Hälfte, Kacheln von resolution / 4.
[[nodiscard]] AtlasTile spot_tile(u32 resolution, u32 index) noexcept;
// Kachel der Seite face (0 bis 5: +x, −x, +y, −y, +z, −z) des Punktlichts index (0 bis 4): untere
// Hälfte, Kacheln von resolution / 8.
[[nodiscard]] AtlasTile point_tile(u32 resolution, u32 index, u32 face) noexcept;

// Ein Licht mit Schatten in diesem Frame.
struct ShadowAssignment {
    u32 light = 0;
    LightType type = LightType::Point;
    // Nummer der Kachel (Spot) bzw. des Punktlichts im Atlas.
    u32 slot = 0;
};

// Wählt die Lichter mit Schatten: nur solche, deren Reichweite den Stumpf der Kamera berührt
// (planes wie frustum_planes(), kamerarelativ), zuerst die mit Vorrang, dann nach Größe auf dem
// Bild (Reichweite durch Abstand zur Kamera), höchstens max_spot bzw. max_point.
[[nodiscard]] std::vector<ShadowAssignment>
select_shadow_lights(std::span<const ShadowRequest> candidates,
                     std::span<const math::Vec4, 6> planes, const LocalShadowSettings& settings);

// Reichweite, mit der ein unbegrenztes Licht Schatten wirft.
inline constexpr f32 unbounded_shadow_range = 50.0f;

// Matrix eines Spotlichts (kamerarelativ in Clip-Koordinaten, Tiefe 0 bis 1) und die eines
// Punktlichts für Seite face.
[[nodiscard]] math::Mat4 spot_shadow_matrix(const ShadowRequest& light) noexcept;
[[nodiscard]] math::Mat4 point_shadow_matrix(const ShadowRequest& light, u32 face,
                                             u32 tile_size) noexcept;
// Öffnungswinkel dieser Matrizen.
[[nodiscard]] f32 spot_shadow_fov(const ShadowRequest& light) noexcept;
[[nodiscard]] f32 point_shadow_fov(u32 tile_size) noexcept;
// Nahe Ebene der Schatten eines Lichts.
[[nodiscard]] f32 shadow_near(const ShadowRequest& light) noexcept;
// Bildet Clip-Koordinaten einer Matrix in die Kachel des Atlas ab (für das Zeichnen mit Scissor
// und das Lesen im Vorwärts-Pass).
[[nodiscard]] math::Mat4 tile_matrix(const math::Mat4& view_projection, const AtlasTile& tile,
                                     u32 resolution) noexcept;
// Blick einer Kachel für scene.slang; fov ist der Öffnungswinkel der Matrix.
[[nodiscard]] GpuShadowView shadow_view(const math::Mat4& view_projection, const AtlasTile& tile,
                                        u32 resolution, f32 fov, f32 near) noexcept;

// Faktor auf die Stärke eines flackernden Lichts: zwei Sinusse mit krummem Verhältnis wie bisher
// in Laterne.cs, verschoben um phase. 1 ohne Flackern; bleibt zwischen 1 − flicker und 1 + flicker.
[[nodiscard]] f32 flicker_factor(f32 flicker, f64 time, f32 phase) noexcept;
// Zelle eines Orts für Zufallswerte, die am Ort hängen (Phase des Flackerns, Startwert der
// Partikel): auf allen Clients gleich, auch wenn die Entities dort andere Nummern haben. Das Raster
// wiederholt sich alle place_period Meter wie das Rauschen von Nebel und Wind; ein Ausschnitt der
// Welt sieht so fern vom Ursprung genauso aus wie dort (--far in der Sandbox).
inline constexpr u32 place_period = 2048;
[[nodiscard]] std::array<u32, 3> place_cell(math::DVec3 position, u32 cells_per_metre) noexcept;
// Phase aus dem Ort eines Lichts (auf Zentimeter gerundet): Zwei Laternen flackern verschieden,
// jeder Client rechnet für dieselbe Laterne dieselbe.
[[nodiscard]] f32 flicker_phase(math::DVec3 position) noexcept;

} // namespace ngine::render
