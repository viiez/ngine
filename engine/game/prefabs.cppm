module;

#include <memory>
#include <unordered_map>

// Prefabs aus dem Asset-Ordner für Sandbox und Editor (WORLD-04, R2.5): Der Ressourcen-Manager lädt
// .prefab-Dateien wie andere Assets (auch neu nach Änderungen); die Bibliothek merkt sich, auf
// welchem Stand die Instanzen in der Welt sind, und zieht sie nach, wenn sich eine Vorlage ändert.
export module ngine.game:prefabs;

import ngine.core;
import ngine.asset;
import ngine.scene;
import ngine.world;

export namespace ngine::game {

class PrefabLibrary {
public:
    // Meldet den Lader für scene::Prefab an; resources muss die Bibliothek überleben.
    explicit PrefabLibrary(asset::ResourceManager& resources);

    // Vorlage zu einer Kennung; lädt sie bei Bedarf sofort (wartet auf den Ressourcen-Manager).
    // nullptr, wenn es sie nicht gibt oder sie nicht lesbar ist.
    [[nodiscard]] const scene::Prefab* get(u64 id);

    // Für Szenen und Dokument: Vorlagen über diese Bibliothek.
    [[nodiscard]] scene::PrefabLookup lookup() {
        return [this](u64 id) { return get(id); };
    }

    // Vorlagen, die sich geändert haben (Hot Reload), auf ihre Instanzen in world übertragen.
    // Liefert, wie viele Instanzen nachgezogen wurden.
    usize update(world::World& world);

    // Vergisst alle Stände (z. B. nach dem Öffnen einer anderen Szene); Handles bleiben bis dahin.
    void clear() {
        entries_.clear();
    }

private:
    struct Entry {
        asset::Handle<scene::Prefab> handle;
        u32 version = 0;
        // Stand, auf dem die Instanzen in der Welt sind.
        std::shared_ptr<scene::Prefab> applied;
    };

    asset::ResourceManager* resources_;
    std::unordered_map<u64, Entry> entries_;
};

} // namespace ngine::game
