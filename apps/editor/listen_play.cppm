module;

#include <cstddef>
#include <expected>
#include <format>
#include <memory>
#include <span>
#include <string>

// Spielen als Listen-Server im Editor (R5.5, NET-03, ADR 0055). Wie beim Spielen sichert das
// Dokument die Welt (ADR 0032). Aus der Sicherung entsteht die Welt des Servers in einem eigenen
// game::ListenServer (mit den Deltas der Terrains); die Welt des Dokuments wird leer und zum
// Spiegel des Clients: Viewport, Audio, Vorhersage der eigenen Figur und Client-Skripte arbeiten
// wie in der Sandbox mit --host. Ein zweites Dokument über der Welt des Servers (nur lesbar) zeigt
// Szenenbaum und Inspector dort, wo Skriptfelder rechnen. Beim Stoppen endet der Server, und
// end_play() stellt die Welt des Dokuments bitgenau wieder her.
export module editor.listen_play;

import ngine.core;
import ngine.asset;
import ngine.edit;
import ngine.editor_ui;
import ngine.game;
import ngine.input;
import ngine.math;
import ngine.net;
import ngine.animation;
import ngine.replication;
import ngine.script;
import ngine.world;
import app.model_scene;
import app.playground;

namespace editor {

using namespace ngine;

export struct ListenPlayDesc {
    const asset::AssetDatabase* database = nullptr;
    const asset::AssetCache* cache = nullptr;
    script::ScriptRuntime* runtime = nullptr;
    u16 port = game::default_game_port;
};

export class ListenPlay {
public:
    // Nach document.begin_play(): Server aus der Sicherung, Welt des Dokuments leeren, verbinden.
    // scene, document und actions müssen das Spielen überleben.
    [[nodiscard]] static std::expected<std::unique_ptr<ListenPlay>, std::string>
    start(app::ModelScene& scene, edit::SceneDocument& document, input::ActionState& actions,
          const ListenPlayDesc& desc) {
        auto play = std::unique_ptr<ListenPlay>{new ListenPlay{scene}};
        // Client-Skripte in der Szene, wie beim Server.
        if (script::ScriptSystem* scripts = scene.scripts()) {
            scripts->set_role(script::ScriptRole::Client);
        }

        auto hosted = game::ListenServer::create(
            {.content = app::sandbox_content(),
             .database = desc.database,
             .cache = desc.cache,
             .jobs = &scene.game().jobs(),
             .runtime = desc.runtime,
             .load = [&document](game::GameWorld& game) -> std::expected<math::DVec3, std::string> {
                 auto copied = document.copy_play_backup(game.world());
                 if (!copied) {
                     return std::unexpected(copied.error());
                 }
                 const world::Entity player = game::find_player(game.world());
                 const auto* transform = player ? player.get<world::Transform>() : nullptr;
                 return transform != nullptr ? transform->position : math::DVec3{};
             },
             .port = desc.port,
             .actions = actions.map()});
        if (!hosted) {
            play->restore_scene();
            return std::unexpected(hosted.error());
        }
        play->server_ = std::move(*hosted);

        if (auto cleared = document.clear_while_playing(); !cleared) {
            play->restore_scene();
            return std::unexpected(cleared.error());
        }
        auto connected =
            game::ClientSession::connect_local(scene.game(), actions, play->server_->transport());
        if (!connected) {
            play->restore_scene();
            return std::unexpected(connected.error());
        }
        play->session_ = std::move(*connected);
        play->session_->set_audio(scene.audio());
        play->server_document_ =
            std::make_unique<edit::SceneDocument>(play->server_->game().world(), nullptr);
        play->server_document_->set_locked(true);
        return play;
    }

    ListenPlay(const ListenPlay&) = delete;
    ListenPlay& operator=(const ListenPlay&) = delete;
    ~ListenPlay() {
        // Erst der Client, dann der Server, dann die Szene wie vorher.
        session_.reset();
        server_document_.reset();
        server_.reset();
        restore_scene();
    }

    // Ein Bild: Server-Bilder, Schnappschüsse, Vorhersage, Szene. paused hält den Server an;
    // false, wenn die Verbindung verloren ist.
    [[nodiscard]] bool frame(f32 dt, bool paused) {
        if (!paused) {
            (void)server_->advance(dt);
        }
        if (auto received = session_->receive(dt); !received) {
            log::error("Play as listen server: {}", received.error());
            return false;
        }
        session_->simulate(
            dt, [&] { scene_->update_predicted(dt, session_->figure(), session_->server_time()); });
        return true;
    }

    // Dokument über der Welt des Servers (nur lesbar).
    [[nodiscard]] edit::SceneDocument& server_document() noexcept {
        return *server_document_;
    }
    [[nodiscard]] game::ListenServer& server() noexcept {
        return *server_;
    }
    [[nodiscard]] game::NetClient& net() noexcept {
        return session_->net();
    }
    // Eigene Figur in der Welt des Dokuments (0, solange unbekannt).
    [[nodiscard]] u64 figure() const noexcept {
        return session_->figure();
    }

    // Fenster „Netzwerk“: Verbindung des Hosts und Spieler des Servers.
    void draw_window(bool* open) {
        namespace ui = editor_ui;
        if (!ui::begin_window("Network", open)) {
            ui::end_window();
            return;
        }
        game::ServerSession& session = server_->session();
        ui::text(std::format("Listen-Server{}, Tick {}",
                             session.port() ? std::format(" on port {}", *session.port())
                                            : std::string{" (only in memory)"},
                             session.server().tick()));
        ui::text(std::format("Server: {} entities, {} replicated",
                             server_->game().world().entity_count(),
                             session.server().entity_count()));
        ui::text(std::format("More clients: ngine_sandbox --client <address>{}",
                             session.port() ? std::format(":{}", *session.port()) : std::string{}));
        ui::separator();
        for (const net::ConnectionId client : session.server().clients()) {
            const replication::EncoderClientStats stats = session.server().stats(client);
            ui::text(std::format("Client {}: character {}, {:.1f} KB/s, {} entities", client,
                                 session.players().figure_of(client),
                                 static_cast<double>(stats.bytes_per_second) / 1024.0,
                                 stats.entities));
        }
        ui::separator();
        const game::NetClient& net = session_->net();
        const game::NetClient::EventStats& events = net.event_stats();
        const game::PredictionReport prediction = session_->prediction();
        ui::text(std::format("Host: {} entities mirrored, buffer {:.1f} ticks",
                             net.client().mirror().entity_count(),
                             net.client().stats().mirror.buffer_ticks));
        ui::text(std::format("Corrections {} ({} per minute)", prediction.predictor.corrections,
                             prediction.corrections_per_minute));
        ui::text(std::format("Events {} ({} delivered, {} discarded), sounds {}", events.received,
                             events.delivered, events.dropped, events.sounds));
        ui::end_window();
    }

private:
    explicit ListenPlay(app::ModelScene& scene) : scene_{&scene} {}

    // Skripte wieder wie beim Spielen ohne Netz; den Rest der Welt stellt die Sitzung zurück.
    void restore_scene() {
        if (restored_) {
            return;
        }
        restored_ = true;
        if (script::ScriptSystem* scripts = scene_->scripts(); scripts != nullptr) {
            scripts->set_active(false);
            scripts->set_role(script::ScriptRole::Local);
        }
    }

    app::ModelScene* scene_;
    std::unique_ptr<game::ListenServer> server_;
    std::unique_ptr<game::ClientSession> session_;
    std::unique_ptr<edit::SceneDocument> server_document_;
    bool restored_ = false;
};

} // namespace editor
