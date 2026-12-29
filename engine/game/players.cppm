module;

#include <map>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

// GameServer verwaltet die Spieler: Der erste Client übernimmt die Figur aus der Szene, jeder
// weitere bekommt eine neue (GameContent::spawn_figure) neben dem Startpunkt; geht er, endet
// seine Figur (die aus der Szene bleibt stehen). Jeder Client schickt pro festem Schritt einen
// nummerierten Befehl mit Aktionen und Blick (R5.3); der Server prüft ihn und arbeitet pro Bild
// genau einen aus der Warteschlange ab. Mit jedem Schnappschuss bekommt jeder Client den Stand
// seiner Figur nach seinem letzten Befehl (R5.3) und die geänderten Deltas des Terrains (R5.4).
export module ngine.game:players;

import ngine.core;
import ngine.input;
import ngine.math;
import ngine.net;
import ngine.replication;
import ngine.world;
import :player;
import :world;

export namespace ngine::game {

class GameServer {
public:
    // actions: die Aktionen, die Clients schicken; ihre Belegung muss dieselben enthalten.
    GameServer(GameWorld& game, replication::Server& server, world::Entity scene_figure,
               math::DVec3 spawn, input::ActionMap actions)
        : game_{&game}, server_{&server}, scene_figure_{scene_figure}, spawn_{spawn},
          map_{std::move(actions)}, map_hash_{map_.hash()}, look_{map_.find("look")},
          dig_{map_.find("dig")} {}

    // Die Figur der Szene gehört der Spur (--track) und keinem Client.
    void reserve_scene_figure() {
        scene_figure_reserved_ = true;
    }

    // Neue Clients bekommen eine Figur, getrennte geben sie ab.
    void sync_players(std::span<const net::ConnectionId> clients);

    void handle(const replication::Received& message);

    // Vor dem Schritt: der nächste Befehl jedes Spielers. Vor dem ersten Befehl gilt keine
    // Eingabe; fehlt einer, wiederholt die Warteschlange den letzten ohne Flanken.
    void apply_inputs();

    // Nach jedem Schritt: ob die Figuren gerade bewegliche Körper berühren.
    void track_contacts();

    // Nach dem Schritt: jedem Spieler der Stand seiner Figur nach seinem letzten Befehl (R5.3).
    void send_owner_states();

    // Mit jedem Schnappschuss (R5.4): Stand aller Terrains an den Sender, dann jedem Client die
    // geänderten Deltas mit der Bestätigung seines letzten Befehls.
    void send_terrain();

    [[nodiscard]] const replication::TerrainSender& terrain() const noexcept {
        return terrain_;
    }

    // Mittelpunkt der Relevanz jedes Clients: seine Figur.
    void update_focus();

    [[nodiscard]] usize player_count() const noexcept {
        return players_.size();
    }
    [[nodiscard]] u64 figure_of(net::ConnectionId client) const;
    // Client, dem die Figur gehört; nullopt, wenn sie keinem gehört.
    [[nodiscard]] std::optional<net::ConnectionId> client_of(u64 figure) const;

    // Eine Zeile pro Spieler für den Statusbericht.
    void report() const;

private:
    struct Player {
        u64 figure = 0;
        // Figur neu angelegt (endet mit ihm) oder aus der Szene übernommen (bleibt).
        bool spawned = false;
        std::unique_ptr<input::ActionState> actions;
        // Befehle pro festem Schritt, einer pro Bild.
        replication::CommandQueue commands;
        // Werte des Befehls dieses Bildes.
        std::vector<input::ActionValue> latest;
        // Ob in diesem Bild ein Befehl galt (dann geht der Stand der Figur an den Client).
        bool processed = false;
        // Seit der letzten Nachricht des Terrains galt ein Befehl mit dig: Der Client wartet auf
        // die Bestätigung seiner vorhergesagten Pinsel (R5.4).
        bool dug = false;
        // Schritte, seit die Figur zuletzt einen beweglichen Körper berührte, rückwärts gezählt
        // (Einordnen von Korrekturen beim Client: Berührung in den letzten 15 Schritten).
        u32 touch_steps = 0;
        u64 messages = 0;
        // Nachrichten, die nicht zu lesen waren, und Befehle mit Werten außerhalb der Grenzen.
        u64 rejected = 0;
        u64 limited = 0;
    };

    void join(net::ConnectionId client);

    void leave(net::ConnectionId client, Player& player);

    GameWorld* game_;
    replication::Server* server_;
    world::Entity scene_figure_;
    bool scene_figure_reserved_ = false;
    bool scene_figure_taken_ = false;
    math::DVec3 spawn_;
    input::ActionMap map_;
    u32 map_hash_;
    std::optional<usize> look_;
    std::optional<usize> dig_;
    u32 spawned_ = 0;
    std::map<net::ConnectionId, Player> players_;
    replication::TerrainSender terrain_;
};

} // namespace ngine::game
