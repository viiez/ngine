module;

#include <span>
#include <vector>

// Verteilung der Pflanzen auf dem Terrain (NAT-01, R6.5, ADR 0060): Bäume und Büsche wachsen je
// Chunk aus Startwert, Material, Neigung und einem Dichtefeld. Gerechnet wird nach den Regeln des
// Generators (ADR 0039): nur f64 mit Grundrechenarten und sqrt, Ganzzahlen und Vergleiche, ohne
// FMA. So haben Server und Clients auf allen Plattformen dieselben Stämme, ohne sie zu übertragen.
// Gras gehört nicht dazu; es entsteht im Shader aus dem Netz des Chunks (render).
export module ngine.voxel:vegetation;

import ngine.core;
import :grid;
import :chunk;

export namespace ngine::voxel {

// Regeln einer Pflanzenart für die Verteilung (Ausschnitt aus terrain::VegetationKind). Längen in
// Voxeln der Stufe 0.
struct PlantRule {
    // Kandidaten liegen in einem Raster dieser Weite, je Zelle einer an zufälliger Stelle.
    f64 spacing = 12.0;
    // Anteil der Kandidaten, die wachsen (0 bis 1).
    f64 density = 0.5;
    // Bitmaske der Materialien, auf denen die Art wächst (Bit n für Material n, bis 63).
    u64 materials = u64{1} << 1;
    // Kleinstes y der Normale der Oberfläche (Kosinus der größten Neigung).
    f64 min_normal_y = 0.8;
    // Dichtefeld für Gruppen (Wald, Gebüsch): Wellenlänge in Voxeln (0 aus) und Stärke 0 bis 1.
    // Mit Stärke 1 wächst die Art nur, wo das Feld hoch ist.
    f64 cluster_scale = 0.0;
    f64 cluster = 0.0;
    // Größe als Faktor zwischen min_scale und max_scale.
    f64 min_scale = 1.0;
    f64 max_scale = 1.0;
    // Bis zu dieser Stufe der Chunks wächst die Art (feinere Stufen immer).
    u8 max_level = 2;
};

// Alles, was die Verteilung eines Terrains bestimmt.
struct PlantDesc {
    u64 seed = 1;
    std::span<const PlantRule> rules;
    // Faktor auf die Dichte aller Arten.
    f64 density = 1.0;
    // Lichtung ohne Pflanzen: Mitte in Voxeln relativ zum Ursprung des Terrains (x, z) und Radius;
    // Radius 0 heißt keine.
    f64 clearing_x = 0.0;
    f64 clearing_z = 0.0;
    f64 clearing_radius = 0.0;
};

// Eine Pflanze. Lage in Voxeln (Stufe 0) relativ zum Ursprung des Terrains: Fußpunkt auf der
// Oberfläche.
struct Plant {
    f64 x = 0.0;
    f64 y = 0.0;
    f64 z = 0.0;
    // Drehung um die Hochachse im Bogenmaß und Größe.
    f32 yaw = 0.0f;
    f32 scale = 1.0f;
    // Zufallswert 0 bis 1 zum Ausdünnen beim Zeichnen (Qualitätsstufen); die Kollision zählt alle.
    f32 rank = 0.0f;
    // Index der Art in PlantDesc::rules.
    u16 kind = 0;

    friend bool operator==(const Plant&, const Plant&) = default;
};

// Pflanzen eines Chunks (jede Stufe): Kandidaten im Raster jeder Art, deren Fußpunkt in x und z im
// Chunk liegt, auf jeder Oberfläche nach oben in seiner Säule (fest darunter, Luft darüber) mit
// passendem Material und flach genug. Liest nur Samples des Chunks und seiner Nachbarn derselben
// Stufe in +x, +y und +z; fehlt ein nötiger Nachbar, fällt der Kandidat weg. Reine Funktion der
// Samples: gleiche Samples, gleiche Pflanzen, auch aus vielen Threads.
[[nodiscard]] std::vector<Plant> place_plants(const ChunkStore& store, ChunkCoord coord,
                                              const PlantDesc& desc);

// Prüfsumme (FNV-1a, 64 Bit) über alle Felder der Pflanzen, für Tests auf Bitgleichheit.
[[nodiscard]] u64 checksum(std::span<const Plant> plants) noexcept;

} // namespace ngine::voxel
