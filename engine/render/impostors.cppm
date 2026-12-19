module;

#include <span>
#include <string_view>
#include <vector>

// Impostors für Bäume und Büsche (R6.7, REND-20, TD-77, ADR 0062): Ansichten einer Pflanze aus
// Richtungen der oberen Halbkugel, oktaedrisch angeordnet in einem Atlas (frames × frames Kacheln).
// Jede Kachel hält Grundfarbe mit Deckung und Normale mit Tiefe, gerastert auf der CPU (ohne GPU
// testbar; nur Darstellung, daher ohne die Regeln für Bitgleichheit). Der Renderer backt sie
// beim Anlegen einer Pflanzentabelle aus den eingebauten Formen und zeichnet ferne Pflanzen als
// Rechteck zur Kamera, das die nächste Ansicht zeigt (impostor.slang).
export module ngine.render:impostors;

import ngine.core;
import ngine.math;
import ngine.asset;

export namespace ngine::render {

// Ein Teil des Netzes mit einer Farbe (Grundfarbe des Materials, linear).
struct ImpostorPart {
    std::span<const asset::Vertex> vertices;
    std::span<const u32> indices;
    math::Vec3 color;
};

struct ImpostorDesc {
    // Ansichten je Achse des Atlas und Kantenlänge einer Ansicht in Texeln.
    u32 frames = 8;
    u32 tile = 64;
};

// Fertiger Atlas: (frames · tile)² Texel, Zeile für Zeile.
struct ImpostorAtlas {
    u32 frames = 0;
    u32 tile = 0;
    // Mitte und Radius der Kugel um das Netz (in seinen Koordinaten); jede Ansicht zeigt das
    // Quadrat mit Kantenlänge 2 · radius um die Mitte.
    math::Vec3 center;
    f32 radius = 0.0f;
    // RGBA8: Grundfarbe in sRGB, Deckung in Alpha (0 bis 255).
    std::vector<u8> albedo;
    // RGBA8: Normale im Netz (xyz · 0,5 + 0,5), Tiefe zur Ansicht hin (−1 bis 1 über den Radius,
    // · 0,5 + 0,5) in Alpha.
    std::vector<u8> normal;

    [[nodiscard]] u32 size() const noexcept {
        return frames * tile;
    }
};

// Richtung zur Ansicht (Länge 1, y ≥ 0) zur Lage p im Quadrat [-1, 1]² (Halbkugel oktaedrisch,
// um 45° gedreht, damit das Quadrat ganz genutzt wird) und zurück.
[[nodiscard]] math::Vec3 hemi_octahedral_decode(math::Vec2 p) noexcept;
[[nodiscard]] math::Vec2 hemi_octahedral_encode(math::Vec3 direction) noexcept;
// Richtung der Ansicht in Kachel (x, y) eines Atlas mit frames Kacheln je Achse.
[[nodiscard]] math::Vec3 impostor_frame_direction(u32 x, u32 y, u32 frames) noexcept;
// Achsen der Ebene einer Ansicht (rechts, oben) zur Richtung direction (zur Kamera hin).
struct ImpostorBasis {
    math::Vec3 right;
    math::Vec3 up;
};
[[nodiscard]] ImpostorBasis impostor_basis(math::Vec3 direction) noexcept;

// Backt den Atlas einer Pflanze aus ihren Teilen.
[[nodiscard]] ImpostorAtlas bake_impostor(std::span<const ImpostorPart> parts,
                                          const ImpostorDesc& desc = {});

// Dasselbe in Schritten, damit es sich auf Jobs verteilen lässt: begin_impostor() legt den Atlas
// an (Kugel um die Teile, alle Texel leer), bake_impostor_view() rastert Ansicht view (0 bis
// frames² − 1) samt Rand in ihre Kachel. Verschiedene Ansichten desselben Atlas dürfen
// gleichzeitig in verschiedenen Threads entstehen; jede schreibt nur ihre Kachel.
[[nodiscard]] ImpostorAtlas begin_impostor(std::span<const ImpostorPart> parts,
                                           const ImpostorDesc& desc = {});
void bake_impostor_view(ImpostorAtlas& atlas, std::span<const ImpostorPart> parts, u32 view);

// Name des Passes, der die Impostors zeichnet (GPU-Zeiten, Fenster „Rendering“).
inline constexpr std::string_view impostor_pass_name = "Impostors";
// Anteil der Entfernung, ab dem Netz und Impostor überblenden (die letzten 15 %).
inline constexpr f32 impostor_blend = 0.85f;

} // namespace ngine::render
