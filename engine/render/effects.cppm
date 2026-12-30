module;

#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Feuer, Spuren und Kamera ohne GPU (R6.8, REND-21 bis REND-24): eingebaute Texturen (Flipbooks der
// Partikel, Atlas der Decals, Lichtmasken, Linsenschmutz), Budget und Zeitplan der Partikel,
// Decals als Boxen, Lichtprofile aus IES-Dateien und die Unschärfe der Tiefenschärfe. Die Pässe
// stehen in particle_pass.cpp, decals in den Vorwärts-Shadern, Kameraeffekte in post_pass.cpp.
export module ngine.render:effects;

import ngine.core;
import ngine.math;
import ngine.asset;
import ngine.scene;

export namespace ngine::render {

// --- Partikel (REND-21) -------------------------------------------------------------------------

// Atlas der Flipbooks: je Form (ParticleShape) eine Kachel mit 4 × 4 Bildern über das Leben eines
// Partikels, die Formen nebeneinander. RGBA8 linear: rgb Helligkeit (Faktor auf die Farbe des
// Emitters), a Dichte.
inline constexpr u32 flipbook_columns = 4;
inline constexpr u32 flipbook_frames = flipbook_columns * flipbook_columns;
inline constexpr u32 flipbook_frame_size = 64;
[[nodiscard]] asset::Image make_particle_atlas(u32 frame_size = flipbook_frame_size);

// Budget der Partikel auf der GPU je Qualitätsstufe (RenderSettings::particle_budget) und die
// Grenzen eines Emitters.
inline constexpr u32 max_emitters = 64;
inline constexpr u32 max_particles_per_emitter = 16384;

// Plätze, die ein Emitter braucht: was in einer Lebensdauer (mit Streuung) entsteht, dazu der
// Ausbruch, mindestens 1, höchstens max_particles_per_emitter.
[[nodiscard]] u32 particle_capacity(const scene::ParticleEmitter& emitter);

// Bereich eines Emitters im Puffer der Partikel.
struct ParticleRange {
    u32 offset = 0;
    u32 count = 0;
};

// Verteilt den Puffer der Partikel auf Emitter: Ein Emitter behält seinen Bereich, solange es ihn
// gibt (seine Partikel leben dort weiter); freie Bereiche verschmelzen mit ihren Nachbarn.
class ParticleAllocator {
public:
    explicit ParticleAllocator(u32 capacity = 0) {
        reset(capacity);
    }

    // Alles frei, capacity Plätze.
    void reset(u32 capacity);
    // Der erste freie Bereich mit count Plätzen; gibt es keinen, der größte freie, wenn er
    // mindestens minimum Plätze hat; sonst nichts.
    [[nodiscard]] std::optional<ParticleRange> allocate(u32 count, u32 minimum = 1);
    // Gibt einen Bereich aus allocate() zurück.
    void release(ParticleRange range);

    [[nodiscard]] u32 capacity() const noexcept {
        return capacity_;
    }
    [[nodiscard]] u32 free_slots() const noexcept;
    // Freie Bereiche nach Lage sortiert (für Tests).
    [[nodiscard]] std::span<const ParticleRange> free_ranges() const noexcept {
        return free_;
    }

private:
    u32 capacity_ = 0;
    std::vector<ParticleRange> free_;
};

// Wie viele Partikel ein Emitter mit rate je Sekunde bis zur Zeit time (s) erzeugt hat. Aus der
// Zeit der Welt gerechnet, damit alle Clients dieselben Partikel erzeugen.
[[nodiscard]] u64 particles_emitted(f32 rate, f64 time);

// Fächer der Sortierung nach Tiefe (wie particles.slang): logarithmisch zwischen particle_near und
// particle_far, das fernste Fach zuerst (Fach 0), damit von hinten nach vorn gezeichnet wird.
inline constexpr u32 particle_sort_bins = 1024;
inline constexpr f32 particle_near = 0.05f;
inline constexpr f32 particle_far = 2000.0f;
[[nodiscard]] u32 particle_depth_bin(f32 view_depth);

// Zufallszahl in [0, 1) aus zwei Zahlen (wie particle_random() in particles.slang).
[[nodiscard]] f32 particle_random(u32 seed, u32 index);

// --- Decals (REND-22) ---------------------------------------------------------------------------

// Höchstzahl der Decals je Bild (zwei Wörter je Zelle des Froxel-Gitters); weitere bleiben weg.
inline constexpr u32 max_decals = 64;
inline constexpr u32 decal_words = (max_decals + 31) / 32;

// Atlas der Decals: je Form (DecalShape) eine Kachel, nebeneinander; RGBA8 in sRGB (Farbe und
// Deckung).
inline constexpr u32 decal_tile = 256;
[[nodiscard]] asset::Image make_decal_atlas(u32 tile = decal_tile);

// Ein Decal für die GPU (112 Bytes, wie Decal in scene.slang).
struct GpuDecal {
    // Zeilen der Abbildung von kamerarelativen Weltkoordinaten in die Box [-0,5; 0,5]³.
    math::Vec4 rows[3];
    // xyz: +y der Box in der Welt (normiert), w: cos des Winkels angle_fade.
    math::Vec4 axis;
    // rgb: Farbe, a: Deckung.
    math::Vec4 color;
    // x: Form, y: Roughness (negativ: unverändert), z, w: cos und sin der Drehung des Bilds.
    math::Vec4 params;
    // xyz: Mitte relativ zur Kamera, w: Radius der umschließenden Kugel.
    math::Vec4 bounds;
};
static_assert(sizeof(GpuDecal) == 112);

// Decal an der Lage transform (mit Skalierung) relativ zu origin (Kamera). Nichts, wenn die Lage
// auf einer Achse die Skalierung 0 hat.
[[nodiscard]] std::optional<GpuDecal> make_gpu_decal(const math::Affine& transform,
                                                     const scene::Decal& decal, math::DVec3 origin);

// Koordinaten im Bild des Decals (0 bis 1, vor der Kachel im Atlas) für einen kamerarelativen
// Punkt, wenn er in der Box liegt; wie apply_decal() in lighting.slang.
[[nodiscard]] std::optional<math::Vec2> decal_uv(const GpuDecal& decal, math::Vec3 point);

// --- Lichtmasken (REND-23) ----------------------------------------------------------------------

// Eingebaute Lichtmasken: 256 × 256, RGBA8 linear, außerhalb des Kreises schwarz.
inline constexpr u32 cookie_size = 256;
[[nodiscard]] asset::Image make_light_cookie(scene::LightCookie cookie, u32 size = cookie_size);

// Achsen quer zur Richtung eines Lichts (wie light_basis() in lighting.slang): rechts und oben.
struct LightBasis {
    math::Vec3 right;
    math::Vec3 up;
};
[[nodiscard]] LightBasis light_basis(math::Vec3 axis);

// Stelle in der Lichtmaske eines Spots mit Achse axis und halbem Öffnungswinkel outer_angle für
// die Richtung vom Licht zum Punkt (wie in lighting.slang); nichts außerhalb des Kegels.
[[nodiscard]] std::optional<math::Vec2> cookie_uv(math::Vec3 axis, f32 outer_angle,
                                                  math::Vec3 direction);

// Lichtprofil nach IES LM-63 (Typ C): Candela je vertikalem Winkel (0 Grad entlang der Achse des
// Lichts) und horizontalem Winkel (um die Achse), Werte je horizontalem Winkel hintereinander.
struct IesProfile {
    std::vector<f32> vertical;
    std::vector<f32> horizontal;
    std::vector<f32> candela;
    f32 peak = 0.0f;
};

// Liest eine IES-Datei (LM-63-1995 und -2002, TILT=NONE oder INCLUDE).
[[nodiscard]] std::expected<IesProfile, std::string> parse_ies(std::string_view text);

// Candela in einer Richtung (Winkel in Grad), linear zwischen den Werten der Datei, mit den
// Symmetrien von LM-63 (ein horizontaler Winkel: rund, bis 90: Viertel, bis 180: Hälfte).
[[nodiscard]] f32 ies_candela(const IesProfile& profile, f32 vertical, f32 horizontal);

// Profil als kleine Textur (RGBA8 linear, Wert in r, g, b): x horizontal 0 bis 360 Grad
// (wiederholt), y vertikal 0 bis 180 Grad, je an den Mitten der Texel, geteilt durch den
// Höchstwert.
inline constexpr u32 ies_width = 16;
inline constexpr u32 ies_height = 64;
[[nodiscard]] asset::Image bake_ies(const IesProfile& profile, u32 width = ies_width,
                                    u32 height = ies_height);

// --- Kameraeffekte (REND-24) --------------------------------------------------------------------

// Radius der Unschärfe in Anteilen der Bildhöhe in einer Tiefe (m) entlang der Blickrichtung (wie
// coc() in camera.slang): 0 im scharfen Bereich focus_distance ± focus_range, nach außen weich
// ansteigend bis dof_blur.
[[nodiscard]] f32 circle_of_confusion(f32 depth, const scene::PostProcess& post);

// Ob die Kameraeffekte einer Kamera etwas tun.
[[nodiscard]] bool has_depth_of_field(const scene::PostProcess& post);
[[nodiscard]] bool has_motion_blur(const scene::PostProcess& post);
[[nodiscard]] bool has_lens_flare(const scene::PostProcess& post);

// Linsenreflexe (wie flare.slang, nach dem bildbasierten Lens Flare in Unreal und dem Screen
// Space Lens Flare in Unitys HDRP): Jeder Geist ist eine um die Bildmitte skalierte, meist
// gespiegelte Kopie der hellen Stellen. Das Pixel uv liest für Geist index die Stelle
// 0,5 + (uv − 0,5) · Faktor; mit |Faktor| ≥ 1 ist der Geist höchstens so groß wie die Quelle und
// liegt näher an der Mitte. Außerhalb des Bilds liest er nichts (kein Umbruch).
inline constexpr u32 lens_flare_ghosts = 5;
[[nodiscard]] f32 lens_flare_scale(u32 index);
[[nodiscard]] math::Vec2 lens_flare_ghost(math::Vec2 uv, u32 index);
// Nur was nach der Belichtung heller als die Schwelle ist, wirft Reflexe (Sonne, Feuer, Lampen;
// nicht der Himmel und nicht der Fleck der Taschenlampe in der Nacht), und davon höchstens cap
// (ebenfalls nach der Belichtung): Ein Feuer direkt vor der Kamera füllt sonst das Bild mit
// Reflexen.
inline constexpr f32 lens_flare_threshold = 12.0f;
inline constexpr f32 lens_flare_cap = 2.0f;

// Flecken und Schlieren einer Linse (RGBA8 linear, Helligkeit in rgb) für den Linsenschmutz.
inline constexpr u32 lens_dirt_size = 256;
[[nodiscard]] asset::Image make_lens_dirt(u32 size = lens_dirt_size, u32 seed = 7);

// Namen der Pässe von R6.8 (Fenster „Rendering“ des Editors, GPU-Zeiten).
inline constexpr std::string_view particle_simulate_pass_name = "Particles (Simulation)";
inline constexpr std::string_view particle_draw_pass_name = "Particles";
inline constexpr std::string_view depth_of_field_pass_name = "Depth of Field";
inline constexpr std::string_view motion_blur_pass_name = "Motion Blur";
inline constexpr std::string_view lens_flare_pass_name = "Lens Flare";
[[nodiscard]] bool is_effect_pass(std::string_view name);

} // namespace ngine::render
