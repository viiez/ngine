module;

#include <optional>
#include <string>
#include <vector>

// Belegung der Eingabe für Sandbox und Editor (R4.1): input/default.input aus dem Asset-Ordner,
// im laufenden Betrieb neu geladen, wenn sich die Datei ändert. Ohne Datei gilt die eingebaute
// Belegung (input::ActionMap::standard()).
export module app.input_bindings;

import ngine.core;
import ngine.filesystem;
import ngine.input;
import app.paths;

namespace app {

using namespace ngine;

export class InputBindings {
public:
    // assets_root: Asset-Ordner, sonst wird er gesucht wie von Sandbox und Editor.
    explicit InputBindings(std::optional<std::string> assets_root = std::nullopt) {
        if (!assets_root) {
            assets_root = find_upwards("assets");
        }
        if (assets_root) {
            file_.emplace(filesystem::join(*assets_root, "input/default.input"));
        }
    }

    // Die aktuelle Belegung: aus der Datei, sonst die eingebaute.
    [[nodiscard]] input::ActionMap load() const {
        if (file_ && filesystem::exists(file_->path())) {
            auto map = input::ActionMap::load_file(file_->path());
            if (map) {
                log::info("Input: bindings from {} ({} actions)", file_->path(),
                          map->actions().size());
                return *std::move(map);
            }
            log::warn("Input: {}; using the built-in bindings", map.error());
        }
        return input::ActionMap::standard();
    }

    // Lädt die Belegung neu, wenn sich die Datei geändert hat. Eine fehlerhafte Datei lässt die
    // alte Belegung stehen.
    void poll(input::ActionState& state) {
        if (!file_ || !file_->poll()) {
            return;
        }
        auto map = input::ActionMap::load_file(file_->path());
        if (!map) {
            log::warn("Input: {}", map.error());
            return;
        }
        log::info("Input: bindings reloaded ({} actions)", map->actions().size());
        state.set_map(*std::move(map));
    }

private:
    std::optional<filesystem::WatchedFile> file_;
};

} // namespace app
