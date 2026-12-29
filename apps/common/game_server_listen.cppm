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
#include <utility>
#include <vector>

// ListenServer besitzt die Welt und taktet die Bilder des Servers aus der Zeit des Hosts (R5.5,
// NET-03); der Host verbindet sich über eine Verbindung im Speicher wie jeder andere Client.
export module app.game_server:listen;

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
import ngine.render;
import ngine.replication;
import ngine.script;
import ngine.world;
import app.game_world;
import app.net_client;
import app.player;
import app.prediction;
import :session;

namespace app {

using namespace ngine;

// Wie ein Listen-Server seine Welt bekommt.
export struct ListenServerDesc {
    // Was das Spiel beiträgt, dasselbe wie in der Welt der Clients.
    GameContent content;
    const asset::AssetDatabase* database = nullptr;
    const asset::AssetCache* cache = nullptr;
    // Worker der Client-Welt, die die Server-Welt mitbenutzt (ein Job-System für beide); muss den
    // Server überleben. Ohne Angabe ein eigenes.
    jobs::JobSystem* jobs = nullptr;
    // .NET für die Skripte der Server-Welt; ohne keine Skripte.
    script::ScriptRuntime* runtime = nullptr;
    // Lädt die Welt und liefert den Startpunkt neuer Figuren. Ohne Angabe bleibt sie leer.
    std::function<std::expected<math::DVec3, std::string>(GameWorld&)> load;
    // UDP-Port für weitere Clients; ohne Angabe nur Verbindungen im Speicher.
    std::optional<u16> port;
    // Aktionen der Clients, wie bei ServerSession::create().
    input::ActionMap actions = input::ActionMap::standard();
};

// Server und Spielwelt im Prozess des Hosts (R5.5, NET-03): rechnet pro Bild des Hosts so viele
// Bilder des Servers, wie 1/60 s in die vergangene Zeit passen, höchstens vier. Der Host
// verbindet sich mit NetClient::connect_local(transport()).
export class ListenServer {
public:
    [[nodiscard]] static std::expected<std::unique_ptr<ListenServer>, std::string>
    create(ListenServerDesc desc) {
        auto server = std::unique_ptr<ListenServer>{new ListenServer{desc}};
        GameWorld& game = *server->game_;
        game.animation().set_rendering(false);
        game.animation().set_parameter_sync(animation::ParameterSync::Publish);
        if (desc.runtime != nullptr) {
            game.enable_scripts(*desc.runtime, nullptr,
                                {.watch = false, .wait = true, .role = script::ScriptRole::Server});
        }
        math::DVec3 spawn{};
        if (desc.load) {
            auto loaded = desc.load(game);
            if (!loaded) {
                return std::unexpected(loaded.error());
            }
            spawn = *loaded;
        }
        auto session = ServerSession::create(game, spawn, std::move(desc.actions));
        if (!session) {
            return std::unexpected(session.error());
        }
        server->session_ = std::move(*session);
        // Das erste Bild wartet auf Terrain und Kollision um die Figuren; erst danach nimmt der
        // Server Clients an (wie der dedizierte Server).
        server->session_->frame();
        if (desc.port) {
            if (auto bound = server->session_->listen(*desc.port); !bound) {
                return std::unexpected(bound.error());
            }
        }
        log::info("Listen server ready{}: {} entities, scripts {}",
                  server->session_->port() ? std::format(" on port {}", *server->session_->port())
                                           : std::string{" (only in memory)"},
                  game.world().entity_count(), game.scripts_running() ? "running" : "off");
        return server;
    }

    ListenServer(const ListenServer&) = delete;
    ListenServer& operator=(const ListenServer&) = delete;
    ~ListenServer() {
        // Erst die Sitzung (Transport, Replikation), dann die Welt.
        session_.reset();
        game_.reset();
    }

    // Nach dt Sekunden des Hosts: fällige Bilder des Servers. Liefert ihre Zahl.
    u32 advance(f64 dt) {
        NGINE_PROFILE_ZONE("ListenServer::advance");
        constexpr f64 step = 1.0 / 60.0;
        accumulator_ += dt;
        u32 frames = 0;
        while (accumulator_ >= step && frames < 4) {
            session_->frame();
            accumulator_ -= step;
            ++frames;
        }
        // Wer weiter zurückliegt (Laden, Haltepunkt), holt nicht alles nach.
        accumulator_ = std::min(accumulator_, step);
        return frames;
    }

    [[nodiscard]] GameWorld& game() noexcept {
        return *game_;
    }
    [[nodiscard]] ServerSession& session() noexcept {
        return *session_;
    }
    [[nodiscard]] net::Transport& transport() noexcept {
        return session_->transport();
    }

private:
    explicit ListenServer(const ListenServerDesc& desc)
        : game_{std::make_unique<GameWorld>(GameWorldDesc{.content = desc.content,
                                                          .database = desc.database,
                                                          .cache = desc.cache,
                                                          .jobs = desc.jobs,
                                                          .deterministic = true})} {}

    std::unique_ptr<GameWorld> game_;
    std::unique_ptr<ServerSession> session_;
    f64 accumulator_ = 0.0;
};

} // namespace app
