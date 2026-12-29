module;

#include <ngine/profile.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <expected>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

// Was Server und Clients gleich brauchen (R5.5): Registry und Skripte eines Clients ohne
// Spielwelt, Komponenten, die jeder Client sieht, und der Takt der Bilder ohne Fenster.
export module app.game_server:shared;

import ngine.core;
import ngine.animation;
import ngine.asset;
import ngine.audio;
import ngine.filesystem;
import ngine.input;
import ngine.jobs;
import ngine.math;
import ngine.net;
import ngine.physics;
import ngine.profile;
import ngine.reflect;
import ngine.scene;
import ngine.replication;
import ngine.script;
import ngine.world;
import ngine.terrain;
import app.game_world;
import app.net_client;
import app.physics;
import app.player;
import app.prediction;

namespace app {

using namespace ngine;

// Taktet Bilder mit 60 Hz. Wer mehr als eine Viertelsekunde zurückliegt (Laden, Haltepunkt),
// fängt neu an, statt hunderte Bilder nachzuholen.
export class TickClock {
public:
    // Wartet bis zum nächsten Bild; false, wenn dessen Zeit schon vorbei ist.
    bool wait() {
        next_ += std::chrono::microseconds{16'667};
        const auto now = std::chrono::steady_clock::now();
        const bool on_time = now <= next_;
        if (now > next_ + std::chrono::milliseconds{250}) {
            next_ = now;
            ++resets_;
        } else if (now < next_) {
            std::this_thread::sleep_until(next_);
        }
        profile::frame_mark();
        return on_time;
    }
    [[nodiscard]] u64 resets() const noexcept {
        return resets_;
    }

private:
    std::chrono::steady_clock::time_point next_ = std::chrono::steady_clock::now();
    u64 resets_ = 0;
};

// Registry, wie Clients sie brauchen: dieselben Typen wie die Spielwelt (gleiche Reihenfolge,
// gleiches Schema) und Replicated.
export reflect::TypeRegistry make_client_types() {
    reflect::TypeRegistry types = make_game_types();
    replication::register_types(types);
    return types;
}

// Skripte für einen Client ohne Spielwelt (Bots, R5.5): Seine Registry braucht dieselben
// Skript-Typen wie die des Servers, sonst passt das Schema nicht, sobald Skripte repliziert werden.
// Die Skripte laufen nicht; das System muss die Registry überleben lassen (vor ihr enden).
// nullptr ohne Laufzeit oder Projekt.
export std::unique_ptr<script::ScriptSystem>
make_client_scripts(script::ScriptRuntime* runtime, reflect::TypeRegistry& types,
                    const asset::AssetDatabase* database) {
    if (runtime == nullptr || database == nullptr) {
        return nullptr;
    }
    const std::string project = filesystem::join(database->root(), "scripts/Scripts.csproj");
    if (!filesystem::exists(project)) {
        return nullptr;
    }
    auto scripts = std::make_unique<script::ScriptSystem>(
        *runtime, types,
        script::ScriptSystemDesc{.project = project,
                                 .cache_dir = filesystem::join(database->root(), ".cache/scripts"),
                                 .build = false,
                                 .watch = false,
                                 .role = script::ScriptRole::Client});
    scripts->start(true);
    return scripts;
}

// Komponenten, deren Entities jeder Client sieht, egal wie weit weg: Terrain, Sonne und Mond,
// seit R6.4 Tageszeit und Atmosphäre, seit R6.5 der Wind.
export std::vector<const reflect::TypeInfo*> global_components(const reflect::TypeRegistry& types) {
    return {&types.get<terrain::Terrain>(), &types.get<scene::DirectionalLight>(),
            &types.get<scene::TimeOfDay>(), &types.get<scene::Atmosphere>(),
            &types.get<scene::Wind>()};
}

} // namespace app
