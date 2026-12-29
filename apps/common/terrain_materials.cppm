module;

#include <optional>
#include <string>
#include <vector>

// Materialtabelle des Terrains für Sandbox und Editor (R4.3): terrain/default.terrain-materials
// aus dem Asset-Ordner, im laufenden Betrieb neu geladen, wenn sich die Datei ändert (auch wenn
// der Editor sie speichert). Ohne Datei gilt die eingebaute Tabelle
// (terrain::standard_terrain_materials()). Renderer und Physik bekommen dieselbe Tabelle.
export module app.terrain_materials;

import ngine.core;
import ngine.asset;
import ngine.filesystem;
import ngine.world;
import ngine.terrain;

namespace app {

using namespace ngine;

// Pfad der Standardtabelle im Asset-Ordner.
export constexpr const char* terrain_materials_path = "terrain/default.terrain-materials";

export class TerrainMaterialLibrary {
public:
    // database darf fehlen und muss sonst die Bibliothek überleben.
    explicit TerrainMaterialLibrary(const asset::AssetDatabase* database) {
        const asset::AssetInfo* info =
            database != nullptr ? database->find_path(terrain_materials_path) : nullptr;
        if (info != nullptr) {
            path_ = filesystem::normalize(info->file);
            watcher_.emplace(filesystem::parent_path(path_));
            (void)watcher_->scan();
        }
        table_ = load();
    }

    [[nodiscard]] const terrain::TerrainMaterials& table() const noexcept {
        return table_;
    }
    // Datei der Tabelle, leer ohne Asset-Ordner.
    [[nodiscard]] const std::string& path() const noexcept {
        return path_;
    }

    // Lädt neu, wenn sich die Datei geändert hat; true, wenn die Tabelle jetzt anders ist. Eine
    // fehlerhafte Datei lässt die alte Tabelle stehen.
    bool poll() {
        if (!watcher_) {
            return false;
        }
        bool changed = false;
        for (const filesystem::FileEvent& event : watcher_->poll()) {
            changed = changed || filesystem::normalize(event.path) == path_;
        }
        if (!changed) {
            return false;
        }
        auto table = terrain::load_terrain_materials_file(path_);
        if (!table) {
            log::warn("Terrain materials: {}", table.error());
            return false;
        }
        if (*table == table_) {
            return false;
        }
        log::info("Terrain materials reloaded ({} materials)", table->materials.size());
        table_ = *std::move(table);
        return true;
    }

    // Übernimmt eine Tabelle sofort (Editor), ohne sie zu speichern.
    void set(terrain::TerrainMaterials table) {
        table_ = std::move(table);
    }

private:
    [[nodiscard]] terrain::TerrainMaterials load() const {
        if (!path_.empty()) {
            auto table = terrain::load_terrain_materials_file(path_);
            if (table) {
                log::info("Terrain materials from {} ({} materials)", path_,
                          table->materials.size());
                return *std::move(table);
            }
            log::warn("Terrain materials: {}; using the built-in table", table.error());
        }
        return terrain::standard_terrain_materials();
    }

    std::string path_;
    std::optional<filesystem::FileWatcher> watcher_;
    terrain::TerrainMaterials table_;
};

} // namespace app
