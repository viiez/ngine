module;

#include <expected>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

// ClientSession setzt Schema, Verbindung, Spiegel und Vorhersage über einer GameWorld zusammen, das
// Gegenstück zu ServerSession (R7.3, E1). Client mit und ohne Fenster und der Host eines
// Listen-Servers in Sandbox und Editor nutzen sie; bis dahin stand der Ablauf dreimal da.
export module ngine.game:client_session;

import ngine.core;
import ngine.audio;
import ngine.input;
import ngine.net;
import ngine.replication;
import :net_client;
import :prediction;
import :world;

export namespace ngine::game {

// Gehört dem Thread der Welt. Ein Bild: receive(), dann die Eingaben, dann simulate().
class ClientSession {
public:
    // Verbindet über UDP mit address ("host" oder "host:port"). game und actions müssen die Sitzung
    // überleben; Skripte (Rolle Client) sind schon angemeldet, die Typen der Replikation kommen
    // hier dazu. Solange die Sitzung lebt, folgen Uhr, Physik und Automaten von game dem Server.
    [[nodiscard]] static std::expected<std::unique_ptr<ClientSession>, std::string>
    connect(GameWorld& game, input::ActionState& actions, std::string_view address);
    // Im Speicher mit dem Server desselben Prozesses (ListenServer::transport()), der die Sitzung
    // überlebt.
    [[nodiscard]] static std::expected<std::unique_ptr<ClientSession>, std::string>
    connect_local(GameWorld& game, input::ActionState& actions, net::Transport& server);

    // Trennt; danach rechnet game wieder selbst.
    ~ClientSession();
    ClientSession(const ClientSession&) = delete;
    ClientSession& operator=(const ClientSession&) = delete;

    // Nach dt Sekunden: Nachrichten des Servers, eigene Figur, Spiegel, Ereignisse und Klänge. Ein
    // Fehler heißt: Die Verbindung ist weg.
    [[nodiscard]] std::expected<void, std::string> receive(f64 dt);
    // Blick der eigenen Figur aus den Aktionen, dann die Welt (world rechnet ihre festen Schritte,
    // z. B. mit GameWorld::update()), dann Darstellung und Animation der eigenen Figur.
    void simulate(f32 dt, const std::function<void()>& world);

    // Eigene Figur in der Welt des Clients (0, solange unbekannt).
    [[nodiscard]] u64 figure() const noexcept {
        return prediction_->figure();
    }
    // Gezeichnete Zeit des Servers in Sekunden.
    [[nodiscard]] f64 server_time() const noexcept;
    [[nodiscard]] PredictionReport prediction() {
        return prediction_->report();
    }
    [[nodiscard]] NetClient& net() noexcept {
        return *net_;
    }
    // Spielt Einmal-Klänge des Servers ab; nullptr (ohne Audio) verwirft sie.
    void set_audio(audio::AudioSystem* audio) noexcept {
        net_->set_audio(audio);
    }

private:
    ClientSession(GameWorld& game, input::ActionState& actions);
    void adopt(std::unique_ptr<NetClient> net);

    GameWorld* game_;
    input::ActionState* actions_;
    std::unique_ptr<replication::Schema> schema_;
    std::unique_ptr<NetClient> net_;
    // Vor der Verbindung zerstört, über die sie sendet.
    std::unique_ptr<PlayerPrediction> prediction_;
};

} // namespace ngine::game
