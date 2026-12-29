module;

#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <string>

// ListenServer besitzt die Welt und taktet die Bilder des Servers aus der Zeit des Hosts (R5.5,
// NET-03); der Host verbindet sich über eine Verbindung im Speicher wie jeder andere Client.
export module ngine.game:listen_server;

import ngine.core;
import ngine.asset;
import ngine.input;
import ngine.jobs;
import ngine.math;
import ngine.net;
import ngine.script;
import :server_session;
import :world;

export namespace ngine::game {

// Wie ein Listen-Server seine Welt bekommt.
struct ListenServerDesc {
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
class ListenServer {
public:
    [[nodiscard]] static std::expected<std::unique_ptr<ListenServer>, std::string>
    create(ListenServerDesc desc);

    ListenServer(const ListenServer&) = delete;
    ListenServer& operator=(const ListenServer&) = delete;
    ~ListenServer();

    // Nach dt Sekunden des Hosts: fällige Bilder des Servers. Liefert ihre Zahl.
    u32 advance(f64 dt);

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

} // namespace ngine::game
