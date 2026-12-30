module;

#include <optional>
#include <string_view>
#include <utility>

// Pflanzenarten der Terrains für Sandbox, Editor und Server (R6.5, ADR 0060):
// terrain/default.vegetation aus dem Asset-Ordner, im laufenden Betrieb neu geladen, wenn sich die
// Datei ändert. Ohne Datei gilt die eingebaute Tabelle (terrain::standard_vegetation()). Welt,
// Renderer und Physik sehen dieselbe Tabelle (terrain::TerrainData::plant_source).
export module ngine.game:vegetation;

import ngine.asset;
import ngine.filesystem;
import ngine.terrain;
import :terrain_materials;

export namespace ngine::game {

// Pfad der Standardtabelle im Asset-Ordner.
constexpr const char* vegetation_path = "terrain/default.vegetation";

class VegetationLibrary {
public:
    // database darf fehlen und muss sonst die Bibliothek überleben.
    explicit VegetationLibrary(const asset::AssetDatabase* database);

    [[nodiscard]] const terrain::VegetationTable& table() const noexcept {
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
    void set(terrain::VegetationTable table) {
        table_ = std::move(table);
    }

private:
    [[nodiscard]] terrain::VegetationTable load() const;

    std::optional<filesystem::WatchedFile> file_;
    terrain::VegetationTable table_;
};

} // namespace ngine::game
