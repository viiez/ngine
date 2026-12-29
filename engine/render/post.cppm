module;

#include <array>
#include <span>
#include <string_view>
#include <vector>

// Bildaufbau ohne GPU (R6.2, REND-11, REND-17): Jitter der TAA, Belichtung in Blendenstufen und
// die Farbtabelle der Farbkorrektur; seit R6.7 (REND-19) Größe der Szene und dynamische
// Auflösung. Die Pässe selbst stehen in post_pass.cpp.
export module ngine.render:post;

import ngine.core;
import ngine.math;
import ngine.rhi;
import ngine.scene;

export namespace ngine::render {

// Element index (ab 1) der Halton-Folge zur Basis base, in [0, 1).
[[nodiscard]] f32 halton(u32 index, u32 base);

// Versatz unter einem Pixel für den Frame frame in NDC (Halton 2/3, phases Schritte): x, y in
// (-1 / width, 1 / width) bzw. (-1 / height, 1 / height).
inline constexpr u32 jitter_phases = 8;
[[nodiscard]] math::Vec2 taa_jitter(u64 frame, u32 width, u32 height, u32 phases = jitter_phases);

// Hochskalieren (R6.7): Schritte des Jitters, damit jedes Pixel des Ziels in der Folge etwa
// gleich oft getroffen wird: acht je Pixel der Szene mal Pixel des Ziels je Pixel der Szene
// (scale ist Szene zu Ziel, 0,25 bis 1), höchstens 64.
[[nodiscard]] u32 upscale_jitter_phases(f32 scale);
// Größe der Szene zu einer Größe des Ziels und einem Faktor (geklemmt auf 0,25 bis 1, gerundet,
// mindestens 1 Pixel je Achse).
[[nodiscard]] rhi::Extent2D scene_extent(rhi::Extent2D target, f32 scale);

// Namen der Pässe des Denoisers (R6.7, denoise.slang): Bewegung je Kachel, Verlauf, Filter im
// Bild (eine je Stufe, die letzte trägt auf).
inline constexpr std::array<std::string_view, 3> denoise_pass_names{
    "Denoise (Motion)", "Denoise (History)", "Denoise (Filter)"};
[[nodiscard]] bool is_denoise_pass(std::string_view name);
// Name des Passes, der das Bild hochskaliert und glättet (TAA bzw. TAAU).
inline constexpr std::string_view taa_pass_name = "TAA";

// Dynamische Auflösung (R6.7): Faktor der Auflösung, der einem Ziel für die GPU-Zeit folgt. Die
// Zeit eines Bilds wird über einige Bilder geglättet; liegt sie über dem Ziel oder deutlich
// darunter, rechnet der Regler den Faktor nach der Fläche (Kosten wie Pixel, also Faktor²) neu
// aus, in Schritten von scale_step, und wartet danach cooldown Bilder, bis die Messung die neue
// Größe zeigt. Jede neue Größe verwirft den Verlauf des Denoisers und die Hi-Z-Pyramide, daher
// selten.
class DynamicResolution {
public:
    static constexpr f32 scale_step = 0.05f;
    static constexpr u32 cooldown = 30;

    // Nächster Faktor zu einer gemessenen GPU-Zeit (ms) eines Bilds.
    f32 update(f32 gpu_ms, f32 target_ms, f32 min_scale, f32 max_scale);
    [[nodiscard]] f32 scale() const noexcept {
        return scale_;
    }
    // Beginnt bei scale ohne Messung (z. B. beim Einschalten).
    void reset(f32 scale) noexcept;

private:
    f32 scale_ = 1.0f;
    f32 smoothed_ = 0.0f;
    u32 wait_ = 0;
};

// Faktor zu einer Belichtung in Blendenstufen (EV): 2^ev.
[[nodiscard]] f32 exposure_from_ev(f32 ev);

// Ob eine Farbkorrektur nichts ändert (dann spart das Tone Mapping die Tabelle).
[[nodiscard]] bool grading_is_identity(const scene::PostProcess& post);

// Farbkorrektur einer Farbe nach dem Tone Mapping (linear, 0 bis 1): Filter und Weißabgleich,
// Kontrast um Mittelgrau (in Gamma 2.2), Sättigung um die Helligkeit.
[[nodiscard]] math::Vec3 grade_color(math::Vec3 color, const scene::PostProcess& post);

// Kantenlänge der Farbtabelle.
inline constexpr u32 lut_size = 32;

// Farbtabelle als Streifen von lut_size Schichten (Breite lut_size², Höhe lut_size), RGBA mit
// halber Genauigkeit wie Format::RGBA16Float: Schicht b, Spalte r, Zeile g.
[[nodiscard]] std::vector<u16> make_lut(const scene::PostProcess& post);

// Zahl in halbe Genauigkeit (IEEE 754 binary16, gerundet).
[[nodiscard]] u16 to_half(f32 value);

// Namen der Pässe des Bildaufbaus im Render-Graph und in den GPU-Zeiten (für das Fenster
// „Rendering“ des Editors).
inline constexpr std::array<std::string_view, 7> post_pass_names{
    "TAA",       "Bloom Downsample", "Bloom Upsample", "Histogram Clear",
    "Histogram", "Exposure",         "Tone Mapping"};
[[nodiscard]] bool is_post_pass(std::string_view name);

} // namespace ngine::render
