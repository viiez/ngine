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

VegetationLibrary::VegetationLibrary(const asset::AssetDatabase* database) {
    const asset::AssetInfo* info =
        database != nullptr ? database->find_path(vegetation_path) : nullptr;
    if (info != nullptr) {
        file_.emplace(info->file);
    }
    table_ = load();
}

bool VegetationLibrary::poll() {
    if (!file_ || !file_->poll()) {
        return false;
    }
    auto table = terrain::load_vegetation_file(file_->path());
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

terrain::VegetationTable VegetationLibrary::load() const {
    if (file_) {
        auto table = terrain::load_vegetation_file(file_->path());
        if (table) {
            log::info("Vegetation from {} ({} kinds)", file_->path(), table->kinds.size());
            return *std::move(table);
        }
        log::warn("Vegetation: {}; using the built-in table", table.error());
    }
    return terrain::standard_vegetation();
}

} // namespace ngine::game
