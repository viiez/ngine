#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <format>
#include <memory>
#include <span>
#include <thread>
#include <utility>
#include <vector>

import ngine.core;
import ngine.game;
import ngine.math;
import ngine.net;
import ngine.physics;
import ngine.reflect;
import ngine.replication;
import ngine.voxel;
import ngine.world;
import ngine.terrain;

// Terrain übers Netz (R5.4, NET-06): Server und Clients im selben Prozess über localhost. Der
// Server gräbt (wie für zwei Spieler zugleich) und verteilt die Deltas mit TerrainSender; die
// Clients setzen sie mit TerrainReceiver in ihr Terrain. Eine Kiste über einer Grube fällt auf dem
// Server und in den Spiegeln, ein später beitretender Client bekommt alle Gruben.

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

// Ein Client mit eigener Welt; die Physik folgt nur dem Server (Modus remote).
struct TerrainClient {
    explicit TerrainClient(u16 port) {
        game.physics().set_remote(true);
        replication::register_types(game.types());
        schema = std::make_unique<replication::Schema>(game.types());
        auto created = net::Transport::create();
        REQUIRE(created);
        transport = std::move(*created);
        client = std::make_unique<replication::Client>(*transport, game.world(), *schema);
        REQUIRE(client->connect(std::format("127.0.0.1:{}", port)));
    }

    void frame() {
        received.clear();
        REQUIRE(client->poll(received));
        for (const replication::Received& message : received) {
            if (replication::game_message(message.data) == replication::GameMessage::Terrain) {
                REQUIRE(terrain.receive(message.data));
            }
        }
        (void)terrain.apply(game.world(), client->mirror());
        client->mirror().interpolate(1.0 / 60.0);
        (void)game.update(1.0 / 60.0);
    }

    // Eigene Kennung der Entity, die auf dem Server server_id heißt (0: noch nicht da).
    [[nodiscard]] world::Entity entity(u64 server_id) {
        const u64 local = client->mirror().local_id(server_id);
        return local != 0 && game.world().alive(local) ? game.world().entity(local)
                                                       : world::Entity{};
    }

    game::GameWorld game{{.worker_count = 1}};
    std::unique_ptr<replication::Schema> schema;
    std::unique_ptr<net::Transport> transport;
    std::unique_ptr<replication::Client> client;
    replication::TerrainReceiver terrain;
    std::vector<replication::Received> received;
};

struct TerrainSession {
    // vegetation: Wiese mit Wald (R6.5) über dem Sand, Boden bei 16 m statt 10 m.
    explicit TerrainSession(bool vegetation = false) : ground{vegetation ? 16.0 : 10.0} {
        world::World& world = server.world();
        terrain = world.create("Terrain");
        terrain.set(terrain::Terrain{.size_x = 4,
                                     .size_y = 2,
                                     .size_z = 4,
                                     .shape = terrain::TerrainShape::Flat,
                                     .seed = 7,
                                     .ground = static_cast<f32>(ground)});
        if (vegetation) {
            terrain.set(terrain::Vegetation{});
        }
        box = world.create("Crate");
        box.set(world::Transform{.position = {2.0, ground + 0.6, 2.0}})
            .set(physics::RigidBody{.mass = 20.0f})
            .set(physics::Collider{.shape = physics::ShapeType::Box});
        replication::register_types(server.types());
        schema = std::make_unique<replication::Schema>(server.types());
        auto created = net::Transport::create();
        REQUIRE(created);
        transport = std::move(*created);
        const auto bound = transport->listen(0);
        REQUIRE(bound);
        port = *bound;
        replication = std::make_unique<replication::Server>(*transport, world, *schema);
        const std::array<const reflect::TypeInfo*, 1> global{
            &server.types().get<terrain::Terrain>()};
        replication->set_global(global);
        // Erst stehen lassen: Terrain, Kollision und Kiste in Ruhe.
        for (int i = 0; i < 60; ++i) {
            (void)server.update(1.0 / 60.0);
        }
    }

    TerrainClient& join() {
        clients.push_back(std::make_unique<TerrainClient>(port));
        return *clients.back();
    }

    void frame() {
        received.clear();
        replication->poll(received);
        for (const net::ConnectionId id : replication->clients()) {
            if (std::ranges::find(known, id) == known.end()) {
                known.push_back(id);
                sender.add_client(id);
                // Mittelpunkt der Relevanz: wo eine Figur stünde.
                sender.set_focus(id, math::DVec3{0.0, ground, 0.0});
            }
        }
        (void)server.update(1.0 / 60.0);
        if (frame_++ % 2 == 0) {
            replication->send_snapshot();
            sender.update_terrain(terrain.id(), terrain::terrain_deltas(terrain),
                                  terrain::terrain_world(terrain, math::DVec3{0.0, 0.0, 0.0}));
            for (const net::ConnectionId id : known) {
                sender.send(id, 0, false, [&](std::span<const std::byte> message) {
                    return replication->send(id, message, net::Delivery::Reliable);
                });
            }
        }
        for (const auto& client : clients) {
            client->frame();
        }
        next += std::chrono::microseconds{16'667};
        std::this_thread::sleep_until(next);
    }

    template <typename Done>
    bool run(u32 frames, Done&& done) {
        for (u32 i = 0; i < frames; ++i) {
            frame();
            if (done()) {
                return true;
            }
        }
        return false;
    }

    // Pinsel an einem Punkt der Welt, wie ein Spieler auf dem Server.
    void dig(math::DVec3 at, f32 radius) {
        const math::DVec3 center = terrain::terrain_voxels(terrain, at);
        const voxel::TerrainEdit edit = terrain::edit_terrain(
            terrain, {.mode = voxel::BrushMode::Remove,
                      .center = {static_cast<f32>(center.x), static_cast<f32>(center.y),
                                 static_cast<f32>(center.z)},
                      .radius = static_cast<f32>(radius / voxel::voxel_size)});
        REQUIRE_FALSE(edit.empty());
    }

    // Der Client hat dieselben Deltas wie der Server.
    [[nodiscard]] bool same_terrain(TerrainClient& client) {
        const world::Entity mirrored = client.entity(terrain.id());
        if (!mirrored) {
            return false;
        }
        const auto mine = terrain::terrain_deltas(mirrored);
        const auto truth = terrain::terrain_deltas(terrain);
        if (!mine || !truth || mine->size() != truth->size()) {
            return false;
        }
        for (const auto& [coord, delta] : *truth) {
            const auto it = mine->find(coord);
            if (it == mine->end() || !(*it->second == *delta)) {
                return false;
            }
        }
        return true;
    }

    [[nodiscard]] f64 box_height(TerrainClient& client) {
        const world::Entity mirrored = client.entity(box.id());
        const auto* transform = mirrored ? mirrored.get<world::Transform>() : nullptr;
        return transform != nullptr ? transform->position.y : 1e9;
    }

    f64 ground = 10.0;
    game::GameWorld server{{.worker_count = 2, .deterministic = true}};
    world::Entity terrain;
    world::Entity box;
    std::unique_ptr<replication::Schema> schema;
    std::unique_ptr<net::Transport> transport;
    std::unique_ptr<replication::Server> replication;
    replication::TerrainSender sender;
    std::vector<net::ConnectionId> known;
    std::vector<replication::Received> received;
    std::vector<std::unique_ptr<TerrainClient>> clients;
    u16 port = 0;
    u64 frame_ = 0;
    std::chrono::steady_clock::time_point next = std::chrono::steady_clock::now();
};

void two_pits_and_a_late_joiner() {
    TerrainSession session;
    TerrainClient& a = session.join();
    TerrainClient& b = session.join();
    // Beide Clients kennen das Terrain und die Kiste, und die Umgebung ist vollständig.
    REQUIRE(session.run(600, [&] {
        return a.terrain.complete() && b.terrain.complete() && session.box_height(a) < 100.0 &&
               session.box_height(b) < 100.0;
    }));
    const f64 resting = session.box.get<world::Transform>()->position.y;

    // Zwei Spieler graben gleichzeitig: einer unter der Kiste, einer weiter weg.
    const u64 before = session.sender.stats(session.known.front()).bytes;
    session.dig({2.0, 10.0, 2.0}, 1.6f);
    session.dig({-12.0, 10.0, -10.0}, 1.2f);
    REQUIRE(session.run(300, [&] { return session.same_terrain(a) && session.same_terrain(b); }));
    // Messung: Bytes für zwei Gruben an einen Client.
    WARN("Two pits: " << session.sender.stats(session.known.front()).bytes - before << " B");

    // Die Kiste fällt auf dem Server in die Grube und bei beiden Clients mit.
    REQUIRE(session.run(300, [&] {
        const f64 server_y = session.box.get<world::Transform>()->position.y;
        return server_y < resting - 0.5 && session.box_height(a) < resting - 0.5 &&
               session.box_height(b) < resting - 0.5;
    }));

    // Ein dritter tritt später bei und sieht beide Gruben.
    TerrainClient& c = session.join();
    REQUIRE(session.run(600, [&] { return c.terrain.complete() && session.same_terrain(c); }));
    CHECK(session.same_terrain(a));
    CHECK(session.same_terrain(b));
    // Messung: Bytes für den Beitritt mit zwei Gruben.
    const replication::TerrainClientStats late = session.sender.stats(session.known.back());
    WARN("Join with two pits: " << late.join_bytes << " B in " << late.chunks << " Chunks");
    CHECK(late.complete);
}

// Pflanzen eines Terrains (R6.5): Server und Client rechnen sie selbst aus denselben Samples.
const terrain::TerrainData* terrain_data(world::Entity terrain) {
    const auto* state = terrain ? terrain.get<terrain::TerrainState>() : nullptr;
    return state != nullptr ? state->data.get() : nullptr;
}

bool same_plants(world::Entity server, world::Entity client) {
    const terrain::TerrainData* truth = terrain_data(server);
    const terrain::TerrainData* mine = terrain_data(client);
    if (truth == nullptr || mine == nullptr || !mine->plant_source ||
        truth->plants.size() != mine->plants.size()) {
        return false;
    }
    for (const auto& [coord, plants] : truth->plants) {
        const auto it = mine->plants.find(coord);
        if (it == mine->plants.end() || it->second.plants != plants.plants) {
            return false;
        }
    }
    return true;
}

u32 plants_near(world::Entity terrain, math::DVec3 voxels, f64 radius) {
    const terrain::TerrainData* data = terrain_data(terrain);
    u32 count = 0;
    if (data == nullptr) {
        return count;
    }
    for (const auto& [coord, plants] : data->plants) {
        for (const voxel::Plant& plant : plants.plants) {
            const f64 dx = plant.x - voxels.x;
            const f64 dz = plant.z - voxels.z;
            count += dx * dx + dz * dz < radius * radius ? 1u : 0u;
        }
    }
    return count;
}

} // namespace

TEST_CASE("Server and two clients grow the same plants and a pit takes them for all",
          "[game][net]") {
    TerrainSession session{true};
    TerrainClient& a = session.join();
    TerrainClient& b = session.join();
    REQUIRE(session.run(600, [&] {
        return a.terrain.complete() && b.terrain.complete() &&
               same_plants(session.terrain, a.entity(session.terrain.id())) &&
               same_plants(session.terrain, b.entity(session.terrain.id()));
    }));
    const terrain::TerrainData& truth = *terrain_data(session.terrain);
    REQUIRE(truth.stats.plants > 10);

    // Grube an einem Baum oder Busch: Er verschwindet auf dem Server und bei beiden Clients.
    const voxel::Plant plant = truth.plants.begin()->second.plants.front();
    const math::DVec3 at = terrain::terrain_world(session.terrain, {plant.x, plant.y, plant.z});
    const math::DVec3 voxels{plant.x, plant.y, plant.z};
    REQUIRE(plants_near(session.terrain, voxels, 1.0) > 0);
    session.dig(at, 2.0f);
    REQUIRE(session.run(300, [&] {
        return session.same_terrain(a) && session.same_terrain(b) &&
               plants_near(session.terrain, voxels, 1.0) == 0 &&
               same_plants(session.terrain, a.entity(session.terrain.id())) &&
               same_plants(session.terrain, b.entity(session.terrain.id()));
    }));
    CHECK(plants_near(a.entity(session.terrain.id()), voxels, 1.0) == 0);
    CHECK(plants_near(b.entity(session.terrain.id()), voxels, 1.0) == 0);
}

TEST_CASE("Two clients see both pits, a box falls for both and a late joiner sees all",
          "[game][net]") {
    two_pits_and_a_late_joiner();
}

TEST_CASE("Terrain deltas arrive despite lag and loss", "[game][net]") {
    // 40 ms und 5 % je Senden und Empfangen: rund 80 ms pro Richtung und 10 % Verlust.
    const SimulatedNetwork network{{.lag_ms = 40, .loss_percent = 5.0f}};
    two_pits_and_a_late_joiner();
}
