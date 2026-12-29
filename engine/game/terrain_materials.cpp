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
        path_ = filesystem::normalize(info->file);
        watcher_.emplace(filesystem::parent_path(path_));
        (void)watcher_->scan();
    }
    table_ = load();
}

bool TerrainMaterialLibrary::poll() {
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

terrain::TerrainMaterials TerrainMaterialLibrary::load() const {
    if (!path_.empty()) {
        auto table = terrain::load_terrain_materials_file(path_);
        if (table) {
            log::info("Terrain materials from {} ({} materials)", path_, table->materials.size());
            return *std::move(table);
        }
        log::warn("Terrain materials: {}; using the built-in table", table.error());
    }
    return terrain::standard_terrain_materials();
}

} // namespace ngine::game
