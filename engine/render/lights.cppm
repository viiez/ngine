module;

#include <bit>
#include <optional>
#include <vector>

// Lichter der Welt in GPU-Daten (REND-09): Sonne für Schatten und Grundlicht, alle übrigen
// Lichter als Liste. Seit R6.3 liest der Vorwärts-Pass pro Pixel nur die Lichter seiner Zelle
// (:clusters), und Spot- und Punktlichter können Schatten werfen (:local_shadows).
export module ngine.render:lights;

import ngine.core;
import ngine.math;
import ngine.world;
import ngine.asset;
import ngine.scene;

export namespace ngine::render {

// Höchstzahl der Lichter in der Liste pro Frame; weitere werden mit Warnung übergangen.
inline constexpr u32 max_lights = 256;

enum class LightType : u32 { Directional = 0, Point = 1, Spot = 2 };

// Ein Licht, wie pbr.slang es liest (64 Bytes, nur float4).
struct GpuLight {
    // xyz: Position relativ zur Kamera, w: Reichweite (0 = unbegrenzt)
    math::Vec4 position_range;
    // rgb: Farbe mal Stärke, w: LightType
    math::Vec4 color_type;
    // xyz: Richtung, in die das Licht leuchtet (normiert; beim Punktlicht die Achse des
    // Lichtprofils), w: bindloser Index der Lichtmaske als Bits eines u32 (R6.8, no_light_mask
    // ohne)
    math::Vec4 direction;
    // x: Faktor, y: Versatz für den weichen Rand des Spotkegels (wie in KHR_lights_punctual),
    // z: erster Blick des Schattens im Atlas (R6.3, −1 ohne Schatten), w: bindloser Index des
    // Lichtprofils als Bits eines u32 (R6.8, no_light_mask ohne)
    math::Vec4 spot;
};
static_assert(sizeof(GpuLight) == 64);

// Kein Bild für Lichtmaske oder Lichtprofil (wie no_texture in den Shadern).
inline constexpr u32 no_light_mask = ~u32{0};
[[nodiscard]] inline f32 light_mask_bits(u32 index) noexcept {
    return std::bit_cast<f32>(index);
}
[[nodiscard]] inline u32 light_mask_index(f32 bits) noexcept {
    return std::bit_cast<u32>(bits);
}

// Lichtmaske und Lichtprofil eines Lichts der Liste (R6.8): Der Renderer lädt die Bilder und
// trägt ihre Indizes in GpuLight::direction.w und spot.w ein.
struct LightMaskRequest {
    // Index in LightList::lights.
    u32 light = 0;
    scene::LightCookie cookie = scene::LightCookie::None;
    asset::AssetRef cookie_texture;
    asset::AssetRef ies;
};

struct Sun {
    // Richtung zur Sonne (normiert).
    math::Vec3 to_sun{0.0f, 1.0f, 0.0f};
    // Farbe mal Stärke.
    math::Vec3 radiance{0.0f, 0.0f, 0.0f};
    bool cast_shadows = false;
};

// Ein Spot- oder Punktlicht mit cast_shadows (R6.3), für die Auswahl der Schatten.
struct ShadowRequest {
    // Index in LightList::lights.
    u32 light = 0;
    LightType type = LightType::Point;
    // Kamerarelativ; Richtung nur beim Spot.
    math::Vec3 position;
    math::Vec3 direction{0.0f, 0.0f, -1.0f};
    f32 range = 0.0f;
    f32 outer_angle = 0.0f;
    bool priority = false;
};

struct LightList {
    // Das erste aktive DirectionalLight; ohne eines gibt es kein Sonnenlicht und keine Schatten.
    std::optional<Sun> sun;
    std::vector<GpuLight> lights;
    // Lichter, die Schatten werfen möchten (R6.3).
    std::vector<ShadowRequest> shadows;
    // Lichter mit Lichtmaske oder Lichtprofil (R6.8).
    std::vector<LightMaskRequest> masks;
};

// Sammelt die aktiven Lichter der Welt; Positionen relativ zu origin (der Kamera). WorldTransform
// muss aktuell sein. time ist die Zeit der Welt in Sekunden für flackernde Lichter (R6.3). Seit
// R6.8 auch das Licht aktiver ParticleEmitter (Feuer) als flackerndes Punktlicht.
[[nodiscard]] LightList collect_lights(world::World& world, math::DVec3 origin, f64 time = 0.0);

} // namespace ngine::render
