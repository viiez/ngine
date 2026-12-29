module;

#include <array>
#include <string_view>

// Himmel und Nebel im Renderer (R6.4, NAT-04, NAT-05, ADR 0059): Dichte des Nebels, sein Gitter und
// Umgebungslicht als sphärische Harmonische. Uhr, Atmosphäre und der Stand von Sonne und Mond
// stehen in ngine.scene. Alles hier rechnet ohne GPU, damit Tests die Rechnungen prüfen; die
// Tabellen der Atmosphäre und den Nebel im Froxel-Gitter rechnen Compute-Shader (atmosphere.slang,
// fog.slang) mit denselben Formeln.
export module ngine.render:sky;

import ngine.core;
import ngine.math;
import ngine.scene;
import :clusters;

export namespace ngine::render {

// Anteil des Nebels der Nacht zur Uhrzeit (0 bis 1): wächst ab 20 Uhr, am größten um 6:30 Uhr,
// gegen 10 Uhr fort.
[[nodiscard]] f32 morning_fog_factor(f64 hours) noexcept;
// Dichte des Nebels ohne Rauschen auf Höhe height (y in Metern) zur Uhrzeit hours.
[[nodiscard]] f32 fog_density(const scene::Atmosphere& atmosphere, f64 hours, f32 height) noexcept;
// Optische Tiefe des Nebels ohne Rauschen auf einem geraden Weg von height über length Meter mit
// Steigung dir_y (y der normierten Richtung), geschlossen gerechnet wie in fog.slang hinter dem
// Gitter.
[[nodiscard]] f32 fog_optical_depth(const scene::Atmosphere& atmosphere, f64 hours, f32 height,
                                    f32 dir_y, f32 length) noexcept;
// Versatz des Rauschens im Nebel (Sky::fog_noise.xyz in scene.slang): Der Shader liest das Rauschen
// an kamerarelativ + Versatz. Er rastet auf eine Periode des Rauschens ein (256 Schwaden), damit
// f32 reicht; die Schwaden bleiben in der Welt verankert und ziehen mit fog_wind (time in s).
[[nodiscard]] math::Vec3 fog_noise_offset(const scene::Atmosphere& atmosphere, math::DVec3 camera,
                                          f64 time) noexcept;
// Henyey-Greenstein mit Anisotropie g für den Kosinus zwischen Licht- und Blickrichtung.
[[nodiscard]] f32 henyey_greenstein(f32 cos_theta, f32 g) noexcept;

// Gitter des Nebels (dieselbe Einteilung wie die Lichter, :clusters), nahe Grenze 1 m, ferne
// fog_distance.
[[nodiscard]] ClusterGrid fog_grid(u32 x, u32 y, u32 z, f32 distance) noexcept;
// Koordinate w (0 bis 1) für das Lesen des integrierten Nebels in einer Tiefe: Texel k hält den
// Nebel bis zum Ende seiner Schicht.
[[nodiscard]] f32 fog_lookup_w(const ClusterGrid& grid, f32 depth) noexcept;

// Sphärische Harmonische bis Grad 2 (neun Koeffizienten je Farbe) für das Umgebungslicht aus
// dem Himmel. sh_basis() wertet die Basis in einer Richtung aus; irradiance_sh() faltet
// Koeffizienten der Strahldichte zur Bestrahlung (Ramamoorthi und Hanrahan 2001); sh_evaluate()
// liest einen Wert in einer Richtung. Dieselben Rechnungen in atmosphere.slang und sky.slang.
using Sh9 = std::array<math::Vec3, 9>;
[[nodiscard]] std::array<f32, 9> sh_basis(math::Vec3 direction) noexcept;
[[nodiscard]] Sh9 irradiance_sh(const Sh9& radiance) noexcept;
[[nodiscard]] math::Vec3 sh_evaluate(const Sh9& coefficients, math::Vec3 direction) noexcept;

// Namen der Pässe von Himmel und Nebel im Render-Graph und in den GPU-Zeiten (Fenster
// „Rendering“ des Editors).
inline constexpr std::array<std::string_view, 8> sky_pass_names{
    "Atmosphere (Tables)", "Sky (View)", "Aerial Perspective", "Ambient Light",
    "Fog Scatter",         "Fog Filter", "Fog Integrate",      "Sky"};
[[nodiscard]] bool is_sky_pass(std::string_view name);

} // namespace ngine::render
