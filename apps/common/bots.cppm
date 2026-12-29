module;

#include <expected>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

// Simulierte Spieler ohne Fenster (Sandbox --bots, R5.2; Server-Benchmark, R7.2). Ein Bot hat eine
// eigene Welt, eine eigene Verbindung und läuft die feste Spur, die auch die Spielfigur in
// --playground --headless läuft. Er spiegelt die Welt des Servers wie ein Client, sagt aber nichts
// vorher und hat kein Terrain.
export module app.bots;

import ngine.core;
import ngine.asset;
import ngine.filesystem;
import ngine.game;
import ngine.input;
import ngine.platform;
import ngine.reflect;
import ngine.replication;
import ngine.script;
import ngine.world;
import app.playground;

namespace app {

using namespace ngine;
using namespace ngine::game;

// So viele Schritte dauert die feste Spur, danach beginnt sie von vorn.
export inline constexpr u64 track_length = 600;

// Feste Spur als Ereignisse der Eingabe: W, Shift, Leertaste, Maus und Strg nach der
// Standardbelegung (laufen, rennen, springen, drehen, ducken). frame zu 1/60 s.
export std::vector<platform::Event> scripted_events(u64 frame) {
    std::vector<platform::Event> events;
    const auto edge = [&](u64 from, u64 to, platform::Key key) {
        if (frame == from) {
            events.emplace_back(platform::event::KeyPressed{key});
        } else if (frame == to) {
            events.emplace_back(platform::event::KeyReleased{key});
        }
    };
    edge(0, 540, platform::Key::W);
    edge(120, 240, platform::Key::Shift);
    edge(150, 151, platform::Key::Space);
    edge(400, 401, platform::Key::Space);
    edge(420, 480, platform::Key::Ctrl);
    if (frame >= 240 && frame < 360) {
        events.emplace_back(platform::event::MouseMoved{.x = 0.0f, .y = 0.0f, .dx = 5.5f});
    }
    return events;
}

// Skripte für einen Bot (R5.5): Seine Registry braucht dieselben
// Skript-Typen wie die des Servers, sonst passt das Schema nicht, sobald Skripte repliziert werden.
// Die Skripte laufen nicht; das System muss die Registry überleben lassen (vor ihr enden).
// nullptr ohne Laufzeit oder Projekt.
std::unique_ptr<script::ScriptSystem> make_client_scripts(script::ScriptRuntime* runtime,
                                                          reflect::TypeRegistry& types,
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

// Ein Bot. Gehört dem Thread, der frame() aufruft.
export class Bot {
public:
    // Mit runtime und database kennt der Bot die Skript-Typen des Servers (make_client_scripts()):
    // Läuft der Server mit Skripten, passt sonst das Schema nicht. offset: Versatz auf der Spur,
    // damit nicht alle Bots zugleich springen. actions: dieselben Aktionen wie auf dem Server.
    Bot(script::ScriptRuntime* runtime, const asset::AssetDatabase* database, u64 offset,
        input::ActionMap actions = input::ActionMap::standard())
        : types_{make_game_types(sandbox_content())},
          scripts_{make_client_scripts(runtime, types_, database)},
          world_{(replication::register_types(types_), std::make_unique<world::World>(types_))},
          schema_{std::make_unique<replication::Schema>(types_)}, actions_{std::move(actions)},
          track_frame_{offset % track_length} {}
    Bot(const Bot&) = delete;
    Bot& operator=(const Bot&) = delete;

    // Verbindet zu "adresse[:port]"; bereit ist der Bot erst mit ready().
    [[nodiscard]] std::expected<void, std::string> connect(std::string_view address) {
        auto connected = NetClient::connect(*world_, *schema_, address);
        if (!connected) {
            return std::unexpected(connected.error());
        }
        net_ = std::move(*connected);
        // Die Deltas des Terrains zählen nur für die Bandbreite (R5.4).
        net_->set_apply_terrain(false);
        return {};
    }

    // Ein Bild zu 1/60 s, nach connect(): Schnappschüsse anwenden und, sobald die Figur
    // feststeht, einen Befehl der Spur schicken. Ein Fehler heißt: Die Verbindung ist weg.
    [[nodiscard]] std::expected<void, std::string> frame() {
        if (auto result = net_->poll(); !result) {
            return result;
        }
        if (net_->disconnected()) {
            return std::unexpected("no connection to the server");
        }
        if (!net_->ready()) {
            return {};
        }
        actions_.begin_frame();
        if (!started_) {
            press_held_keys();
            started_ = true;
        }
        for (const platform::Event& event : scripted_events(track_frame_)) {
            actions_.handle(event);
        }
        track_frame_ = (track_frame_ + 1) % track_length;
        actions_.end_frame(1.0f / 60.0f);
        net_->send_command(actions_);
        return {};
    }

    // Verbunden und mit Figur; ab dann schickt frame() Befehle.
    [[nodiscard]] bool ready() const noexcept {
        return net_ && net_->ready();
    }
    // Erst nach connect().
    [[nodiscard]] NetClient& net() noexcept {
        return *net_;
    }

private:
    // Tasten, die an der Stelle der Spur, an der der Bot beginnt, schon gedrückt sind; sonst stünde
    // er bis zur nächsten Runde.
    void press_held_keys() {
        for (u64 frame = 0; frame < track_frame_; ++frame) {
            for (const platform::Event& event : scripted_events(frame)) {
                if (!std::holds_alternative<platform::event::MouseMoved>(event)) {
                    actions_.handle(event);
                }
            }
        }
    }

    // Die Skript-Typen kommen vor Replicated in die Registry, wie beim Server (R5.5).
    reflect::TypeRegistry types_;
    std::unique_ptr<script::ScriptSystem> scripts_;
    std::unique_ptr<world::World> world_;
    std::unique_ptr<replication::Schema> schema_;
    std::unique_ptr<NetClient> net_;
    input::ActionState actions_;
    u64 track_frame_;
    bool started_ = false;
};

} // namespace app
