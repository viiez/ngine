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
        path_ = filesystem::normalize(info->file);
        watcher_.emplace(filesystem::parent_path(path_));
        (void)watcher_->scan();
    }
    table_ = load();
}

bool VegetationLibrary::poll() {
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

terrain::VegetationTable VegetationLibrary::load() const {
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

} // namespace ngine::game
