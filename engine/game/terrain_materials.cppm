module;

#include <optional>
#include <string_view>
#include <utility>

// Materialtabelle des Terrains für Sandbox und Editor (R4.3): terrain/default.terrain-materials
// aus dem Asset-Ordner, im laufenden Betrieb neu geladen, wenn sich die Datei ändert (auch wenn
// der Editor sie speichert). Ohne Datei gilt die eingebaute Tabelle
// (terrain::standard_terrain_materials()). Renderer und Physik bekommen dieselbe Tabelle.
export module ngine.game:terrain_materials;

import ngine.asset;
import ngine.filesystem;
import ngine.terrain;

export namespace ngine::game {

// Pfad der Standardtabelle im Asset-Ordner.
constexpr const char* terrain_materials_path = "terrain/default.terrain-materials";

class TerrainMaterialLibrary {
public:
    // database darf fehlen und muss sonst die Bibliothek überleben.
    explicit TerrainMaterialLibrary(const asset::AssetDatabase* database);

    [[nodiscard]] const terrain::TerrainMaterials& table() const noexcept {
        return table_;
    }
    // Datei der Tabelle, leer ohne Asset-Ordner.
    [[nodiscard]] std::string_view path() const noexcept {
        return file_ ? std::string_view{file_->path()} : std::string_view{};
    }

    // Lädt neu, wenn sich die Datei geändert hat; true, wenn die Tabelle jetzt anders ist. Eine
    // fehlerhafte Datei lässt die alte Tabelle stehen.
    bool poll();

    // Übernimmt eine Tabelle sofort (Editor), ohne sie zu speichern.
    void set(terrain::TerrainMaterials table) {
        table_ = std::move(table);
    }

private:
    [[nodiscard]] terrain::TerrainMaterials load() const;

    std::optional<filesystem::WatchedFile> file_;
    terrain::TerrainMaterials table_;
};

} // namespace ngine::game
