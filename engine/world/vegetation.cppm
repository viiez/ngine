module;

#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Vegetation des Terrains (NAT-01, R6.5, ADR 0060): die Komponente Vegetation an einem Terrain und
// die Tabelle der Pflanzenarten als Asset (terrain/default.vegetation), wie die Materialtabelle
// des Terrains. Die Verteilung rechnet voxel::place_plants() je Chunk in update_terrains(); Gras
// entsteht im Renderer aus den Netzen und steht nur mit seinen Werten in der Tabelle.
//
//   { "format": "ngine.vegetation", "version": 1,
//     "grass": { ... }, "kinds": [ { "name": "Broadleaf", ... }, ... ] }
export module ngine.world:vegetation;

import ngine.core;
import ngine.math;
import ngine.reflect;
import ngine.voxel;
import :prefab;

export namespace ngine::world {

inline constexpr std::string_view vegetation_format = "ngine.vegetation";
inline constexpr i64 vegetation_version = 1;

// Pflanzen an einem Terrain (an derselben Entity wie Terrain). Ohne die Komponente wächst nichts.
// Server und Clients rechnen dieselben Pflanzen; die Komponente wird deshalb repliziert.
struct Vegetation {
    bool enabled = true;
    // Faktor auf die Dichte aller Bäume und Büsche (0 bis 4).
    f32 density = 1.0f;
    // Kommt zum Startwert des Terrains: andere Verteilung auf derselben Welt.
    u32 seed = 0;
    // Gras aus der Tabelle zeichnen (nur Darstellung).
    bool grass = true;
    // Lichtung ohne Bäume und Büsche: Mitte relativ zur Position des Terrains in Metern (x, z) und
    // Radius; Radius 0 heißt keine.
    math::DVec3 clearing{0.0, 0.0, 0.0};
    f32 clearing_radius = 0.0f;

    friend bool operator==(const Vegetation&, const Vegetation&) = default;
};

// Eingebaute Formen der Pflanzen, die der Renderer selbst baut (ohne Modell).
enum class PlantShape : u8 {
    // Busch: wenige Kugeln am Boden.
    Bush,
    // Laubbaum: Stamm mit einer Krone aus Kugeln.
    Broadleaf,
    // Nadelbaum: Stamm mit Kegeln übereinander.
    Conifer,
};

// Eine Pflanzenart.
struct VegetationKind {
    std::string name;
    PlantShape shape = PlantShape::Broadleaf;
    // Modell (Asset-Kennung eines glTF) statt der eingebauten Form; 0 heißt eingebaut. Sein
    // erstes Netz steht mit dem Fußpunkt im Ursprung, y oben.
    u64 model = 0;
    // Raster der Kandidaten in Metern, Anteil, der wächst, und Materialien des Terrains als
    // Bitmaske (Bit n für Material n).
    f32 spacing = 6.0f;
    f32 density = 0.5f;
    u32 materials = 1u << 1;
    // Größte Neigung des Bodens in Grad.
    f32 max_slope = 30.0f;
    // Gruppen: Wellenlänge des Dichtefelds in Metern und Stärke 0 bis 1.
    f32 cluster_scale = 60.0f;
    f32 cluster = 0.0f;
    // Größe als Faktor auf height und den Stamm.
    f32 min_scale = 0.8f;
    f32 max_scale = 1.2f;
    // Bis zu dieser Stufe der Chunks (0 bis 2); in gröberen Stufen fehlt die Art.
    u32 max_level = 2;
    // Höhe der Pflanze in Metern bei Größe 1 (eingebaute Form und Wind).
    f32 height = 8.0f;
    // Stamm als Kollision (Zylinder vom Boden aufwärts); Radius 0 heißt keine.
    f32 trunk_radius = 0.0f;
    f32 trunk_height = 0.0f;
    // Ausschlag der Spitze im Wind in Metern bei 10 m/s.
    f32 sway = 0.3f;
    // Farben der eingebauten Form (linear).
    math::Vec3 color{0.05f, 0.16f, 0.03f};
    math::Vec3 trunk_color{0.12f, 0.07f, 0.035f};

    friend bool operator==(const VegetationKind&, const VegetationKind&) = default;
};

// Gras (NAT-01): Halme entstehen im Shader auf den Dreiecken der Chunks in der Nähe, nach dem
// Gewicht der Materialien an ihren Eckpunkten. Nur Darstellung, ohne Kollision.
struct GrassDesc {
    bool enabled = true;
    u32 materials = 1u << 1;
    // Halme je Quadratmeter auf reinem Gras.
    f32 density = 24.0f;
    // Höhe und Breite eines Halms in Metern.
    f32 height = 0.45f;
    f32 width = 0.05f;
    // Größte Neigung des Bodens in Grad.
    f32 max_slope = 40.0f;
    // Farbe am Fuß und an der Spitze (linear).
    math::Vec3 color_base{0.03f, 0.09f, 0.015f};
    math::Vec3 color_tip{0.14f, 0.22f, 0.05f};
    // Ausschlag der Spitze im Wind in Metern bei 10 m/s.
    f32 sway = 0.35f;

    friend bool operator==(const GrassDesc&, const GrassDesc&) = default;
};

struct VegetationTable {
    GrassDesc grass;
    // Index ist die Art in voxel::Plant::kind; höchstens max_vegetation_kinds.
    std::vector<VegetationKind> kinds;

    friend bool operator==(const VegetationTable&, const VegetationTable&) = default;
};

inline constexpr usize max_vegetation_kinds = 64;

// Eingebaute Tabelle: Gras, Busch, Laubbaum und Nadelbaum auf Gras (Material 1). Die Datei im
// Asset-Ordner gilt, wenn es sie gibt.
[[nodiscard]] const VegetationTable& standard_vegetation();

// Regeln der Verteilung aus der Tabelle (Längen in Voxeln).
[[nodiscard]] std::vector<voxel::PlantRule> plant_rules(const VegetationTable& table);
// Beschreibung der Verteilung für ein Terrain mit Startwert terrain_seed.
[[nodiscard]] voxel::PlantDesc plant_desc(const Vegetation& vegetation, u32 terrain_seed,
                                          std::span<const voxel::PlantRule> rules);

[[nodiscard]] Result<VegetationTable> parse_vegetation(std::string_view text);
[[nodiscard]] std::string write_vegetation(const VegetationTable& table);
[[nodiscard]] Result<VegetationTable> load_vegetation_file(std::string_view path);
[[nodiscard]] Result<void> save_vegetation_file(const VegetationTable& table,
                                                std::string_view path);

// Registriert Vegetation, PlantShape, VegetationKind und GrassDesc (aus world::register_types()).
void register_vegetation_types(reflect::TypeRegistry& types);

} // namespace ngine::world
