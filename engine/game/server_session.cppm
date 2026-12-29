module;

#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// ServerSession setzt Transport, Replikation (ADR 0052) und GameServer über einer GameWorld
// zusammen; ein Bild des Servers ist genau ein fester Schritt zu 1/60 s. Sie bindet Net.Broadcast,
// Net.Send und Audio.Play der Skripte an die Clients (R5.5).
export module ngine.game:server_session;

import ngine.core;
import ngine.audio;
import ngine.input;
import ngine.math;
import ngine.net;
import ngine.replication;
import ngine.script;
import ngine.world;
import :players;
import :world;

export namespace ngine::game {

// Was ein Bild des Servers gekostet hat, für den Statusbericht.
struct ServerFrameStats {
    f64 total_ms = 0.0;
    f64 max_ms = 0.0;
    u64 count = 0;
    usize snapshot_bytes = 0;
};

// Ereignisse und Einmal-Klänge der Skripte (R5.5), seit dem letzten Statusbericht.
struct ServerNetStats {
    u64 events = 0;
    usize event_bytes = 0;
    u64 sounds = 0;
    usize sound_bytes = 0;
    // Net.Send an eine Figur, die keinem Spieler gehört.
    u64 unowned = 0;
};

// Hörweite eines Einmal-Klangs vom Server in Metern (Reichweite der Effekte).
inline constexpr f64 sound_range = 50.0;

// Transport, Replikation und Spieler über einer Spielwelt (R5.5). Gehört dem Thread der Welt.
class ServerSession {
public:
    // game muss die Sitzung überleben und ihre Szene schon geladen haben; Skripte sind dann schon
    // angemeldet, die Typen der Replikation kommen hier dazu (Schema wie beim Client). spawn ist
    // der Startpunkt neuer Figuren. actions sind die Aktionen der Clients (InputBindings::load()):
    // Befehle einer Belegung mit anderen Aktionen lehnt der Server ab.
    [[nodiscard]] static std::expected<std::unique_ptr<ServerSession>, std::string>
    create(GameWorld& game, math::DVec3 spawn,
           input::ActionMap actions = input::ActionMap::standard());

    ServerSession(const ServerSession&) = delete;
    ServerSession& operator=(const ServerSession&) = delete;
    ~ServerSession();

    // Nimmt Clients über UDP an (0 wählt einen freien Port). Verbindungen im Speicher
    // (Transport::connect_local) gehen auch ohne.
    [[nodiscard]] std::expected<u16, std::string>
    listen(u16 port, net::ListenOn on = net::ListenOn::AllAddresses);
    [[nodiscard]] std::optional<u16> port() const noexcept {
        return port_;
    }

    // Ein Bild des Servers, genau ein fester Schritt: Nachrichten und Spieler, Befehle,
    // before_step (z. B. die feste Spur der Figur der Szene), Steuerung, Schritt, mit 30 Hz
    // Schnappschüsse, Stand der Figuren und Terrain. Danach, wenn fällig, ein Statusbericht.
    void frame(const std::function<void(u64)>& before_step = {});

    // Bilder zwischen zwei Statusberichten (Vorgabe 300, also 5 s), 0: keine.
    void set_report_interval(u64 frames) noexcept {
        report_interval_ = frames;
    }

    // Statusbericht ins Log; setzt die Zeiten zurück.
    void report();

    // Was die Skripte seit dem letzten Statusbericht an Clients geschickt haben.
    [[nodiscard]] const ServerNetStats& net_stats() const noexcept {
        return net_stats_;
    }

    // Net.Broadcast (player 0) und Net.Send der Skripte: an Clients, die die Entity kennen, bzw.
    // an den Spieler der Figur player. Zugestellt im Takt des nächsten Schnappschusses.
    void send_event(u64 entity, u64 player, std::string_view name, f32 value);

    // Audio.Play der Skripte ohne Audio-Gerät: an Clients in Hörweite, ohne Ort an alle.
    void send_sound(u64 sound, std::optional<math::DVec3> position, audio::AudioBus bus, f32 volume,
                    f32 pitch);

    [[nodiscard]] u64 frames() const noexcept {
        return frame_;
    }
    [[nodiscard]] GameServer& players() noexcept {
        return players_;
    }
    [[nodiscard]] const GameServer& players() const noexcept {
        return players_;
    }
    [[nodiscard]] replication::Server& server() noexcept {
        return server_;
    }
    [[nodiscard]] const replication::Schema& schema() const noexcept {
        return *schema_;
    }
    [[nodiscard]] net::Transport& transport() noexcept {
        return *transport_;
    }
    [[nodiscard]] GameWorld& game() noexcept {
        return *game_;
    }
    [[nodiscard]] world::Entity scene_figure() const noexcept {
        return scene_figure_;
    }

private:
    ServerSession(GameWorld& game, std::unique_ptr<net::Transport> transport, math::DVec3 spawn,
                  input::ActionMap actions);

    GameWorld* game_;
    std::unique_ptr<net::Transport> transport_;
    std::unique_ptr<replication::Schema> schema_;
    replication::Server server_;
    world::Entity scene_figure_;
    GameServer players_;
    std::optional<u16> port_;
    std::vector<replication::Received> received_;
    u64 frame_ = 0;
    u64 report_interval_ = 300;
    ServerFrameStats stats_;
    ServerNetStats net_stats_;
    script::ScriptNet net_;
};

} // namespace ngine::game
