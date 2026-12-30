#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <expected>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <thread>

import ngine.core;
import ngine.audio;
import ngine.game;
import ngine.input;
import ngine.jobs;
import ngine.math;
import ngine.net;
import ngine.physics;
import ngine.platform;
import ngine.replication;
import ngine.scene;
import ngine.world;
import ngine.terrain;

// Listen-Server (R5.5, NET-03): Server und Host-Client im selben Prozess über eine Verbindung im
// Speicher, dazu ein Client über UDP auf localhost. Beide bekommen eine Figur, spiegeln die Welt
// und erhalten Ereignisse und Einmal-Klänge der Skripte im Takt der Interpolation; mit Verzögerung
// und Verlust kommen die zuverlässigen Ereignisse trotzdem an.

using namespace ngine;

namespace {

class SimulatedNetwork {
public:
    explicit SimulatedNetwork(net::NetworkConditions conditions) {
        net::Transport::simulate(conditions);
    }
    ~SimulatedNetwork() {
        net::Transport::simulate({});
    }
    SimulatedNetwork(const SimulatedNetwork&) = delete;
    SimulatedNetwork& operator=(const SimulatedNetwork&) = delete;
};

// Kleine Welt statt des Spielplatzes: flaches Terrain um den Ursprung (32 m breit, Boden auf 10 m),
// die Figuren kommen neben den Startpunkt in der Mitte.
std::expected<math::DVec3, std::string> small_world(game::GameWorld& game) {
    game.world().create("Terrain").set(terrain::Terrain{.size_x = 2,
                                                        .size_y = 2,
                                                        .size_z = 2,
                                                        .shape = terrain::TerrainShape::Flat,
                                                        .seed = 3,
                                                        .ground = 10.0f});
    return math::DVec3{0.0, 11.0, 0.0};
}

struct Player {
    explicit Player(jobs::JobSystem* jobs) : game{{.worker_count = 1, .jobs = jobs}} {
        game.physics().set_remote(true);
        replication::register_types(game.types());
        schema = std::make_unique<replication::Schema>(game.types());
    }

    void frame() {
        REQUIRE(net->poll());
        net->client().mirror().interpolate(1.0 / 60.0);
        net->deliver();
        (void)game.update(1.0 / 60.0);
    }

    game::GameWorld game;
    std::unique_ptr<replication::Schema> schema;
    std::unique_ptr<game::NetClient> net;
};

void serve_two_players() {
    auto created = game::ListenServer::create({.load = small_world, .port = u16{0}});
    REQUIRE(created);
    game::ListenServer& host = **created;
    REQUIRE(host.session().port().has_value());

    // Der Host teilt sein Job-System nicht mit, damit der Test unabhängig bleibt.
    Player local{nullptr};
    auto in_memory =
        game::NetClient::connect_local(local.game.world(), *local.schema, host.transport());
    REQUIRE(in_memory);
    local.net = std::move(*in_memory);
    Player remote{nullptr};
    auto over_udp = game::NetClient::connect(remote.game.world(), *remote.schema,
                                             std::format("127.0.0.1:{}", *host.session().port()));
    REQUIRE(over_udp);
    remote.net = std::move(*over_udp);

    // Im Takt der Uhr, damit Verzögerung, Verlust und Wiederholungen von UDP wie im Spiel wirken.
    std::chrono::steady_clock::time_point next = std::chrono::steady_clock::now();
    const auto frame = [&] {
        CHECK(host.advance(1.0 / 60.0) == 1);
        local.frame();
        remote.frame();
        next += std::chrono::microseconds{16'667};
        std::this_thread::sleep_until(next);
    };
    for (int i = 0; i < 600 && !(local.net->ready() && remote.net->ready() &&
                                 local.net->figure() != 0 && remote.net->figure() != 0);
         ++i) {
        frame();
    }
    REQUIRE(local.net->ready());
    REQUIRE(remote.net->ready());
    REQUIRE(local.net->figure() != 0);
    REQUIRE(remote.net->figure() != 0);
    CHECK(host.session().players().player_count() == 2);
    CHECK(local.net->address() == "memory");

    // Jeder sieht beide Figuren.
    const u64 local_figure = local.net->figure_on_server();
    const u64 remote_figure = remote.net->figure_on_server();
    CHECK(local_figure != remote_figure);
    CHECK(local.net->client().mirror().local_id(remote_figure) != 0);
    CHECK(remote.net->client().mirror().local_id(local_figure) != 0);

    // Wie Net.Broadcast, Net.Send und Audio.Play eines Skripts auf dem Server.
    game::ServerSession& session = host.session();
    session.send_event(local_figure, 0, "everyone", 1.0f);
    session.send_event(remote_figure, remote_figure, "private", 2.0f);
    session.send_sound(42, math::DVec3{0.0, 11.0, 0.0}, audio::AudioBus::Effects, 1.0f, 1.0f);
    session.send_sound(43, math::DVec3{5000.0, 11.0, 0.0}, audio::AudioBus::Effects, 1.0f, 1.0f);
    CHECK(session.net_stats().events == 3);
    // Nur in Hörweite: der zweite Klang ist für niemanden.
    CHECK(session.net_stats().sounds == 2);
    for (int i = 0; i < 120; ++i) {
        frame();
    }
    CHECK(local.net->event_stats().received == 1);
    CHECK(remote.net->event_stats().received == 2);
    CHECK(local.net->event_stats().dropped == 0);
    CHECK(remote.net->event_stats().dropped == 0);
    // Beide Figuren stehen auf dem Terrain des Servers.
    for (const u64 figure : {local_figure, remote_figure}) {
        const auto* transform = host.game().world().entity(figure).get<world::Transform>();
        REQUIRE(transform != nullptr);
        CHECK(transform->position.y > 9.5);
    }

    // Ein Spieler geht, der andere bleibt.
    remote.net->disconnect();
    for (int i = 0; i < 120 && host.session().players().player_count() > 1; ++i) {
        frame();
    }
    CHECK(host.session().players().player_count() == 1);
    CHECK(local.net->ready());
}

} // namespace

TEST_CASE("Listen server serves an in-memory host and a UDP client", "[game][net]") {
    serve_two_players();
}

TEST_CASE("Listen server events arrive despite lag and loss", "[game][net]") {
    const SimulatedNetwork network{{.lag_ms = 40, .loss_percent = 5.0f}};
    serve_two_players();
}

TEST_CASE("Server hands the commands of players to the game content", "[game][net]") {
    // Werfen und andere eigene Aktionen wertet das Spiel aus, nicht der Server (R7.3, E2).
    game::GameContent content;
    u32 throws = 0;
    u64 thrower = 0;
    content.on_command = [&](game::GameWorld&, world::Entity figure,
                             const input::ActionState& actions) {
        if (actions.pressed("throw")) {
            ++throws;
            thrower = figure.id();
        }
    };
    auto created = game::ListenServer::create({.content = content, .load = small_world});
    REQUIRE(created);
    game::ListenServer& host = **created;
    Player player{nullptr};
    auto connected =
        game::NetClient::connect_local(player.game.world(), *player.schema, host.transport());
    REQUIRE(connected);
    player.net = std::move(*connected);
    for (int i = 0; i < 600 && !player.net->ready(); ++i) {
        CHECK(host.advance(1.0 / 60.0) == 1);
        player.frame();
    }
    REQUIRE(player.net->ready());

    // Drei Befehle, nur im mittleren wird geworfen.
    input::ActionState actions{input::ActionMap::standard()};
    for (int command = 0; command < 3; ++command) {
        actions.begin_frame();
        if (command == 1) {
            actions.handle(platform::event::MouseButtonPressed{
                .button = platform::MouseButton::Left, .x = 0.0f, .y = 0.0f});
        }
        actions.end_frame(1.0f / 60.0f);
        player.net->send_command(actions);
        player.frame();
        CHECK(host.advance(1.0 / 60.0) == 1);
    }
    for (int i = 0; i < 60; ++i) {
        CHECK(host.advance(1.0 / 60.0) == 1);
        player.frame();
    }
    CHECK(throws == 1);
    CHECK(thrower == player.net->figure_on_server());
}

TEST_CASE("Client session predicts its figure and gives the world back", "[game][net]") {
    auto created = game::ListenServer::create({.load = small_world});
    REQUIRE(created);
    game::ListenServer& host = **created;

    game::GameWorld client{{.worker_count = 1}};
    input::ActionState actions{input::ActionMap::standard()};
    auto connected = game::ClientSession::connect_local(client, actions, host.transport());
    REQUIRE(connected);
    std::unique_ptr<game::ClientSession> session = std::move(*connected);
    CHECK(client.physics().remote());
    const auto frame = [&](bool walk) {
        CHECK(host.advance(1.0 / 60.0) == 1);
        REQUIRE(session->receive(1.0 / 60.0));
        actions.begin_frame();
        if (walk) {
            actions.handle(platform::event::KeyPressed{platform::Key::W});
        }
        actions.end_frame(1.0f / 60.0f);
        session->simulate(1.0f / 60.0f, [&] { (void)client.update(1.0 / 60.0); });
    };
    for (int i = 0; i < 600 && session->figure() == 0; ++i) {
        frame(false);
    }
    REQUIRE(session->figure() != 0);
    // Eine Sekunde ankommen, dann zwei Sekunden vorwärts: Client und Server gehen gleich weit.
    for (int i = 0; i < 60; ++i) {
        frame(false);
    }
    CHECK(session->server_time() > 0.0);
    const auto own = [&] {
        return client.world().entity(session->figure()).get<world::Transform>()->position;
    };
    const math::DVec3 start = own();
    for (int i = 0; i < 120; ++i) {
        frame(i == 0);
    }
    CHECK(math::length(own() - start) > 4.0);
    const u64 on_server = session->net().figure_on_server();
    const auto* served = host.game().world().entity(on_server).get<world::Transform>();
    REQUIRE(served != nullptr);
    CHECK(math::length(own() - served->position) < 1.0);

    // Danach rechnet die Welt wieder selbst: Körper und Uhr. Was der Server schickte, ist weg.
    session.reset();
    CHECK_FALSE(client.physics().remote());
    const world::Entity sky =
        client.world().create("Sky").set(scene::TimeOfDay{.hours = 6.0, .speed = 60.0f});
    for (int i = 0; i < 60; ++i) {
        (void)client.update(1.0 / 60.0);
    }
    CHECK(sky.get<scene::TimeOfDay>()->hours > 6.01);
}

TEST_CASE("Listen server waits for terrain only in its first frame", "[game][net]") {
    // Endloses Terrain um eine Entity, die weit springt: Das Bild des Hosts darf nicht warten, bis
    // alles um den neuen Ort steht (TD-117). Auf dem Notebook hielt es bis zu 0,4 s an.
    world::Entity terrain;
    world::Entity observer;
    const auto load = [&](game::GameWorld& game) -> std::expected<math::DVec3, std::string> {
        terrain = game.world().create("Terrain");
        terrain.set(terrain::Terrain{.size_y = 2,
                                     .shape = terrain::TerrainShape::Flat,
                                     .seed = 3,
                                     .ground = 10.0f,
                                     .streaming = true,
                                     .view_distance = 200.0f});
        observer = game.world().create("Observer");
        observer.set(world::Transform{.position = {0.0, 11.0, 0.0}})
            .set(terrain::TerrainObserver{});
        return math::DVec3{0.0, 11.0, 0.0};
    };
    auto created = game::ListenServer::create({.load = load});
    REQUIRE(created);
    game::ListenServer& host = **created;
    // Abstand der Beobachter zum Ort, um den das Terrain steht.
    const auto lag = [&] { return terrain.get<terrain::TerrainState>()->data->stats.stream.lag; };
    CHECK(lag() == 0.0);

    observer.get_mut<world::Transform>()->position.x = 1000.0;
    observer.modified<world::Transform>();
    CHECK(host.advance(1.0 / 60.0) == 1);
    CHECK(lag() > 0.0);
    // Im Hintergrund kommt es nach.
    for (int i = 0; i < 2000 && lag() > 0.0; ++i) {
        (void)host.advance(1.0 / 60.0);
        std::this_thread::sleep_for(std::chrono::milliseconds{5});
    }
    CHECK(lag() == 0.0);
}

TEST_CASE("Client session reports a server that is gone", "[game][net]") {
    auto created = game::ListenServer::create({.load = small_world});
    REQUIRE(created);
    game::GameWorld client{{.worker_count = 1}};
    input::ActionState actions{input::ActionMap::standard()};
    auto session = game::ClientSession::connect_local(client, actions, (*created)->transport());
    REQUIRE(session);
    CHECK((*created)->advance(1.0 / 60.0) == 1);
    CHECK((*session)->receive(1.0 / 60.0));
    created->reset();
    bool lost = false;
    for (int i = 0; i < 600 && !lost; ++i) {
        lost = !(*session)->receive(1.0 / 60.0);
    }
    CHECK(lost);
}
