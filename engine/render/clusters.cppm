module;

#include <array>
#include <string_view>
#include <vector>

// Clustered Shading (R6.3, TD-24, ADR 0058): Der Sichtstumpf ist in Zellen geteilt (Froxel), in
// x und y gleichmäßig über das Bild, in der Tiefe exponentiell. Ein Compute-Pass (clusters.slang)
// schreibt je Zelle eine Bitmaske der Lichter, die sie berühren; der Vorwärts-Pass liest pro Pixel
// nur die Lichter seiner Zelle. Hier stehen die Rechnungen dazu ohne GPU, dieselben wie im Shader,
// damit sie testbar sind. R6.4 legt den Nebel in dieselbe Einteilung.
export module ngine.render:clusters;

import ngine.core;
import ngine.math;
import :lights;

export namespace ngine::render {

// Wörter der Bitmaske je Zelle: ein Bit je Licht der Liste.
inline constexpr u32 cluster_words = (max_lights + 31) / 32;

struct ClusterGrid {
    // Zellen über das Bild (x nach rechts, y von oben) und in der Tiefe.
    u32 x = 32;
    u32 y = 18;
    u32 z = 48;
    // Tiefe der ersten und letzten Grenze in Metern; davor liegt Schicht 0, dahinter die letzte.
    f32 near = 0.1f;
    f32 far = 500.0f;

    [[nodiscard]] u32 count() const noexcept {
        return x * y * z;
    }
};

// Schicht der Tiefe depth (Meter entlang der Blickrichtung).
[[nodiscard]] u32 cluster_slice(const ClusterGrid& grid, f32 depth) noexcept;
// Vordere Grenze einer Schicht; slice == grid.z liefert die hintere der letzten (unendlich).
[[nodiscard]] f32 slice_depth(const ClusterGrid& grid, u32 slice) noexcept;
// Index der Zelle, wie der Shader ihn rechnet: x + X · (y + Y · z).
[[nodiscard]] u32 cluster_index(const ClusterGrid& grid, u32 x, u32 y, u32 z) noexcept;

// Quader einer Zelle im Raum der Kamera: x nach rechts, y nach oben, z die Tiefe (positiv nach
// vorn). tan_x und tan_y sind die Tangenten der halben Öffnungswinkel.
struct ClusterBounds {
    math::Vec3 min;
    math::Vec3 max;
};
[[nodiscard]] ClusterBounds cluster_bounds(const ClusterGrid& grid, f32 tan_x, f32 tan_y, u32 x,
                                           u32 y, u32 z) noexcept;

// Ein Licht im Raum der Kamera (wie cluster_bounds()).
struct ViewLight {
    LightType type = LightType::Point;
    math::Vec3 position;
    // Reichweite, 0 = unbegrenzt.
    f32 range = 0.0f;
    // Nur Spot: Richtung und Kosinus und Sinus des äußeren Winkels.
    math::Vec3 direction{0.0f, 0.0f, 1.0f};
    f32 cos_outer = 0.0f;
    f32 sin_outer = 1.0f;
};

// Licht der Liste (kamerarelativ) im Raum einer Kamera mit den Achsen right, up und forward.
[[nodiscard]] ViewLight view_light(const GpuLight& light, math::Vec3 right, math::Vec3 up,
                                   math::Vec3 forward) noexcept;
// Ob das Licht die Zelle erreichen kann: Kugel der Reichweite gegen den Quader, beim Spot dazu
// der Kegel gegen die Hüllkugel des Quaders. Gerichtete und unbegrenzte Lichter immer.
[[nodiscard]] bool light_touches(const ViewLight& light, const ClusterBounds& bounds) noexcept;

// Namen der Pässe der Lichter im Render-Graph und in den GPU-Zeiten (Fenster „Rendering“ des
// Editors): Zellen, Atlas der lokalen Schatten und die Vorwärts-Pässe, die die Lichter lesen.
inline constexpr std::array<std::string_view, 4> light_pass_names{
    "Lichter einsortieren", "Schatten (Lichter)", "Vorwärts", "Vorwärts (Phase 2)"};
[[nodiscard]] bool is_light_pass(std::string_view name);

// Bitmasken aller Zellen auf der CPU (Prüfung des Shaders in Tests): cluster_words Wörter je
// Zelle in der Reihenfolge von cluster_index().
[[nodiscard]] std::vector<u32> assign_lights(const ClusterGrid& grid, f32 tan_x, f32 tan_y,
                                             const std::vector<ViewLight>& lights);

} // namespace ngine::render
