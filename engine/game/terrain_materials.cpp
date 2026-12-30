module;

#include <string>
#include <utility>
#include <vector>

module ngine.game;

import ngine.core;
import ngine.asset;
import ngine.filesystem;
import ngine.terrain;

namespace ngine::game {

TerrainMaterialLibrary::TerrainMaterialLibrary(const asset::AssetDatabase* database) {
    const asset::AssetInfo* info =
        database != nullptr ? database->find_path(terrain_materials_path) : nullptr;
    if (info != nullptr) {
        file_.emplace(info->file);
    }
    table_ = load();
}

bool TerrainMaterialLibrary::poll() {
    if (!file_ || !file_->poll()) {
        return false;
    }
    auto table = terrain::load_terrain_materials_file(file_->path());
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

terrain::TerrainMaterials TerrainMaterialLibrary::load() const {
    if (file_) {
        auto table = terrain::load_terrain_materials_file(file_->path());
        if (table) {
            log::info("Terrain materials from {} ({} materials)", file_->path(),
                      table->materials.size());
            return *std::move(table);
        }
        log::warn("Terrain materials: {}; using the built-in table", table.error());
    }
    return terrain::standard_terrain_materials();
}

} // namespace ngine::game
