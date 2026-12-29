module;

#include <optional>
#include <string>
#include <vector>

// Pflanzenarten der Terrains für Sandbox, Editor und Server (R6.5, ADR 0060):
// terrain/default.vegetation aus dem Asset-Ordner, im laufenden Betrieb neu geladen, wenn sich die
// Datei ändert. Ohne Datei gilt die eingebaute Tabelle (terrain::standard_vegetation()). Welt,
// Renderer und Physik sehen dieselbe Tabelle (terrain::TerrainData::plant_source).
export module app.vegetation;

import ngine.core;
import ngine.asset;
import ngine.filesystem;
import ngine.world;
import ngine.terrain;

namespace app {

using namespace ngine;

// Pfad der Standardtabelle im Asset-Ordner.
export constexpr const char* vegetation_path = "terrain/default.vegetation";

export class VegetationLibrary {
public:
    // database darf fehlen und muss sonst die Bibliothek überleben.
    explicit VegetationLibrary(const asset::AssetDatabase* database) {
        const asset::AssetInfo* info =
            database != nullptr ? database->find_path(vegetation_path) : nullptr;
        if (info != nullptr) {
            path_ = filesystem::normalize(info->file);
            watcher_.emplace(filesystem::parent_path(path_));
            (void)watcher_->scan();
        }
        table_ = load();
    }

    [[nodiscard]] const terrain::VegetationTable& table() const noexcept {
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
        auto table = terrain::load_vegetation_file(path_);
        if (!table) {
            log::warn("Vegetation: {}", table.error());
            return false;
        }
        if (*table == table_) {
            return false;
        }
        log::info("Vegetation reloaded ({} kinds)", table->kinds.size());
        table_ = *std::move(table);
        return true;
    }

    // Übernimmt eine Tabelle sofort (Editor), ohne sie zu speichern.
    void set(terrain::VegetationTable table) {
        table_ = std::move(table);
    }

private:
    [[nodiscard]] terrain::VegetationTable load() const {
        if (!path_.empty()) {
            auto table = terrain::load_vegetation_file(path_);
            if (table) {
                log::info("Vegetation from {} ({} kinds)", path_, table->kinds.size());
                return *std::move(table);
            }
            log::warn("Vegetation: {}; using the built-in table", table.error());
        }
        return terrain::standard_vegetation();
    }

    std::string path_;
    std::optional<filesystem::FileWatcher> watcher_;
    terrain::VegetationTable table_;
};

} // namespace app
