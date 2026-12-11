module;

#include <array>
#include <span>
#include <string_view>
#include <vector>

// Bildaufbau ohne GPU (R6.2, REND-11, REND-17): Jitter der TAA, Belichtung in Blendenstufen und
// die Farbtabelle der Farbkorrektur. Die Pässe selbst stehen in post_pass.cpp.
export module ngine.render:post;

import ngine.core;
import ngine.math;
import :components;

export namespace ngine::render {

// Element index (ab 1) der Halton-Folge zur Basis base, in [0, 1).
[[nodiscard]] f32 halton(u32 index, u32 base);

// Versatz unter einem Pixel für den Frame frame in NDC (Halton 2/3, acht Schritte): x, y in
// (-1 / width, 1 / width) bzw. (-1 / height, 1 / height).
inline constexpr u32 jitter_phases = 8;
[[nodiscard]] math::Vec2 taa_jitter(u64 frame, u32 width, u32 height);

// Faktor zu einer Belichtung in Blendenstufen (EV): 2^ev.
[[nodiscard]] f32 exposure_from_ev(f32 ev);

// Ob eine Farbkorrektur nichts ändert (dann spart das Tone Mapping die Tabelle).
[[nodiscard]] bool grading_is_identity(const PostProcess& post);

// Farbkorrektur einer Farbe nach dem Tone Mapping (linear, 0 bis 1): Filter und Weißabgleich,
// Kontrast um Mittelgrau (in Gamma 2.2), Sättigung um die Helligkeit.
[[nodiscard]] math::Vec3 grade_color(math::Vec3 color, const PostProcess& post);

// Kantenlänge der Farbtabelle.
inline constexpr u32 lut_size = 32;

// Farbtabelle als Streifen von lut_size Schichten (Breite lut_size², Höhe lut_size), RGBA mit
// halber Genauigkeit wie Format::RGBA16Float: Schicht b, Spalte r, Zeile g.
[[nodiscard]] std::vector<u16> make_lut(const PostProcess& post);

// Zahl in halbe Genauigkeit (IEEE 754 binary16, gerundet).
[[nodiscard]] u16 to_half(f32 value);

// Namen der Pässe des Bildaufbaus im Render-Graph und in den GPU-Zeiten (für das Fenster
// „Rendering“ des Editors).
inline constexpr std::array<std::string_view, 7> post_pass_names{
    "TAA",        "Bloom abwärts", "Bloom aufwärts", "Histogramm leeren",
    "Histogramm", "Belichtung",    "Tone Mapping"};
[[nodiscard]] bool is_post_pass(std::string_view name);

} // namespace ngine::render
