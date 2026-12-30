module;

#include <ngine/profile.hpp>

#include <algorithm>
#include <expected>
#include <format>
#include <memory>
#include <string>
#include <utility>

module ngine.game;

import ngine.core;
import ngine.animation;
import ngine.math;
import ngine.script;
import ngine.profile;

namespace ngine::game {

std::expected<std::unique_ptr<ListenServer>, std::string>
ListenServer::create(ListenServerDesc desc) {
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
    game.set_wait_for_terrain(false);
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

ListenServer::~ListenServer() {
    // Erst die Sitzung (Transport, Replikation), dann die Welt.
    session_.reset();
    game_.reset();
}

u32 ListenServer::advance(f64 dt) {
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

} // namespace ngine::game
