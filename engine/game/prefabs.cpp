module;

#include <memory>
#include <utility>

module ngine.game;

import ngine.core;
import ngine.asset;
import ngine.scene;
import ngine.world;

namespace ngine::game {

PrefabLibrary::PrefabLibrary(asset::ResourceManager& resources) : resources_{&resources} {
    resources.add_loader<scene::Prefab, scene::Prefab>(
        [](const asset::LoadContext& context) -> Result<scene::Prefab> {
            return scene::load_prefab_file(context.path);
        },
        [](scene::Prefab& prefab) -> Result<scene::Prefab> { return std::move(prefab); });
}

const scene::Prefab* PrefabLibrary::get(u64 id) {
    auto it = entries_.find(id);
    if (it == entries_.end()) {
        Entry entry{.handle = resources_->load<scene::Prefab>(id), .version = 0, .applied = {}};
        if (entry.handle.get() == nullptr &&
            entry.handle.state() == asset::ResourceState::Loading) {
            resources_->wait();
        }
        if (entry.handle.get() == nullptr) {
            return nullptr;
        }
        entry.version = entry.handle.version();
        entry.applied = std::make_shared<scene::Prefab>(*entry.handle.get());
        it = entries_.emplace(id, std::move(entry)).first;
    }
    return it->second.applied.get();
}

usize PrefabLibrary::update(world::World& world) {
    usize updated = 0;
    for (auto& [id, entry] : entries_) {
        const scene::Prefab* current = entry.handle.get();
        if (current == nullptr || entry.handle.version() == entry.version) {
            continue;
        }
        const usize count = scene::update_instances(world, id, *entry.applied, *current, lookup());
        log::info("Prefab {}: {} instances updated", id, count);
        updated += count;
        entry.version = entry.handle.version();
        entry.applied = std::make_shared<scene::Prefab>(*current);
    }
    return updated;
}

} // namespace ngine::game
