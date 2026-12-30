module;

#include <cstddef>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

// Netzwerk-Transport (NET-01, ADR 0024): verbindungsorientierte Nachrichten über UDP mit
// Zuverlässigkeit, Fragmentierung und Verschlüsselung. Dahinter steckt GameNetworkingSockets;
// außerhalb von transport_gns.cpp kennt niemand die Bibliothek. Läuft ohne Fenster und GPU.
export module ngine.net;

import ngine.core;

export namespace ngine::net {

using ConnectionId = u32;

enum class Delivery : u8 {
    // Darf verloren gehen oder überholt werden (Zustände, die ohnehin bald neu kommen).
    Unreliable,
    // Kommt sicher und in Reihenfolge an (Ereignisse, Befehle).
    Reliable,
};

namespace event {
// Eine Verbindung steht, auf dem Server wie beim Client.
struct Connected {
    ConnectionId connection;
};
struct Disconnected {
    ConnectionId connection;
    std::string reason;
};
struct Message {
    ConnectionId connection;
    std::vector<std::byte> data;
};
} // namespace event

using Event = std::variant<event::Connected, event::Disconnected, event::Message>;

struct ConnectionStats {
    // Rundlaufzeit in Millisekunden, -1 wenn unbekannt.
    i32 ping_ms = -1;
    // Anteil der Pakete, die ankommen (0 bis 1), -1 wenn unbekannt.
    f32 quality = -1.0f;
    f32 send_rate_bytes = 0.0f;
    f32 receive_rate_bytes = 0.0f;
};

// Simulierte Netzbedingungen (R5.2, TD-14): GameNetworkingSockets verzögert und verwirft Pakete
// selbst. Gilt für alle Verbindungen des Prozesses.
struct NetworkConditions {
    // Zusätzliche Rundlaufzeit in Millisekunden, je zur Hälfte beim Senden und Empfangen. Laufen
    // beide Seiten im selben Prozess, zählt sie hin und zurück je einmal (doppelt).
    u32 lag_ms = 0;
    // Anteil verworfener Pakete in Prozent, je Richtung.
    f32 loss_percent = 0.0f;
};

// Wo ein Server Verbindungen annimmt.
enum class ListenOn : u8 {
    AllAddresses,
    // Nur vom selben Rechner (127.0.0.1): nichts ist im Netz offen, und die Firewall fragt nicht.
    Localhost,
};

// Größte Nachricht in Bytes.
inline constexpr usize max_message_size = usize{512} << 10;

// Ein Endpunkt: Server (listen) oder Client (connect), auch beides. Mehrere Transporte im selben
// Prozess sind erlaubt (Listen-Server, Tests). Alle zusammen gehören einem Thread, dem des ersten:
// poll() arbeitet auch die Ereignisse der anderen ab. Der Debug-Build prüft es.
class Transport {
public:
    [[nodiscard]] static Result<std::unique_ptr<Transport>> create();

    // Schaltet die Simulation für den ganzen Prozess ein ({} schaltet sie ab). Darf vor dem
    // ersten Transport aufgerufen werden.
    static void simulate(const NetworkConditions& conditions);
    [[nodiscard]] static NetworkConditions simulated();

    Transport(const Transport&) = delete;
    Transport& operator=(const Transport&) = delete;
    ~Transport();

    // Nimmt Verbindungen an. Port 0 wählt einen freien Port; geliefert wird der tatsächliche Port.
    [[nodiscard]] Result<u16> listen(u16 port, ListenOn on = ListenOn::AllAddresses);
    // Verbindet zu "adresse:port", z. B. "127.0.0.1:27020". Fertig ist die Verbindung erst mit
    // event::Connected.
    [[nodiscard]] Result<ConnectionId> connect(std::string_view address);
    // Verbindung im Speicher zu einem anderen Transport im selben Prozess (R5.5, Listen-Server):
    // server bekommt sie wie einen neuen Client, dieser Transport wie ein connect(). Beide melden
    // beim nächsten poll() event::Connected. Ohne loopback geht nichts durch das Netz, und die
    // Simulation von Latenz und Verlust gilt nicht; mit loopback läuft das Paar über die
    // Loopback-Schicht der Bibliothek, die simulate() kennt (Tests). Liefert die Verbindung dieses
    // Transports.
    [[nodiscard]] Result<ConnectionId> connect_local(Transport& server, bool loopback = false);

    // Höchstens max_message_size Bytes pro Nachricht. false, wenn die Verbindung nicht (mehr)
    // besteht, die Nachricht zu groß ist (steht im Log) oder zu viel auf das Senden wartet: Dann
    // später wieder versuchen, auch eine zuverlässige Nachricht ist sonst verloren.
    bool send(ConnectionId connection, std::span<const std::byte> data, Delivery delivery);
    void disconnect(ConnectionId connection);

    // Arbeitet Netzwerkereignisse ab und hängt sie an events an. Einmal pro Frame aufrufen.
    void poll(std::vector<Event>& events);

    [[nodiscard]] std::vector<ConnectionId> connections() const;
    [[nodiscard]] ConnectionStats stats(ConnectionId connection) const;

    // Nur für create(); Impl ist außerhalb des Moduls nicht bekannt.
    struct Impl;
    explicit Transport(std::unique_ptr<Impl> impl);

private:
    std::unique_ptr<Impl> impl_;
};

} // namespace ngine::net
