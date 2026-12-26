#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/benchmark/catch_chronometer.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <expected>
#include <format>
#include <span>
#include <vector>

import ngine.core;
import ngine.math;
import ngine.reflect;
import ngine.replication;
import ngine.world;

// Schnappschüsse als Delta (NET-04, ADR 0052) ohne Netzwerk: 64 bewegte Figuren unter 500 Entities
// für 64 Spieler, das Ziel von R7 für einen Server. Den ganzen Server misst
// ngine_benchmark --server.

using namespace ngine;

namespace {

constexpr u32 entity_count = 500;
constexpr u32 player_count = 64;

struct Server {
    Server() : world{types()}, schema{types()}, encoder{world, schema} {
        for (u32 i = 0; i < entity_count; ++i) {
            // Raster von 25 mal 20 Entities im Abstand von 2 m: alle nah genug für jeden Tick.
            const u32 row = i / 25;
            entities.push_back(
                world.create(std::format("Entity {}", i))
                    .set(world::Transform{.position = {static_cast<f64>(i % 25) * 2.0, 0.0,
                                                       static_cast<f64>(row) * 2.0}}));
        }
    }

    static const reflect::TypeRegistry& types() {
        static const reflect::TypeRegistry registry = [] {
            reflect::TypeRegistry result;
            world::register_types(result);
            replication::register_types(result);
            return result;
        }();
        return registry;
    }

    // Bewegt die Figuren um einen Schritt und liest die Welt.
    void capture() {
        for (u32 i = 0; i < player_count; ++i) {
            entities[i].get_mut<world::Transform>()->position.x += 0.1;
            entities[i].modified<world::Transform>();
        }
        encoder.capture(++tick);
    }

    // Kodiert für client, der den Schnappschuss sofort bestätigt.
    std::vector<std::byte> encode(u32 client) {
        std::vector<std::byte> message = encoder.encode(client);
        encoder.acknowledge(client, tick);
        return message;
    }

    world::World world;
    replication::Schema schema;
    replication::SnapshotEncoder encoder;
    std::vector<world::Entity> entities;
    u32 tick = 0;
};

// So viele Ticks, bis das Budget alle Entities einmal übertragen hat.
constexpr u32 settle_ticks = 90;

} // namespace

TEST_CASE("Snapshot encoding", "[replication]") {
    Server server;
    for (u32 client = 1; client <= player_count; ++client) {
        server.encoder.add_client(client);
    }
    const auto tick = [&server] {
        server.capture();
        usize bytes = 0;
        for (u32 client = 1; client <= player_count; ++client) {
            bytes += server.encode(client).size();
        }
        return bytes;
    };
    for (u32 i = 0; i < settle_ticks; ++i) {
        (void)tick();
    }
    REQUIRE(server.encoder.stats(1).entities == entity_count);
    REQUIRE(server.encoder.stats(1).waiting == 0);

    BENCHMARK("Tick: read the world and encode 64 deltas") {
        return tick();
    };
    BENCHMARK("Read the world, 500 entities, 64 moved") {
        server.capture();
    };
}

TEST_CASE("Snapshot decoding", "[replication]") {
    Server server;
    world::World world{Server::types()};
    replication::Mirror mirror{world, server.schema};
    server.encoder.add_client(1);
    // Ohne das Byte MessageKind, wie es die Sitzung übergibt.
    const auto apply = [&mirror](const std::vector<std::byte>& message) {
        return mirror.apply(std::span{message}.subspan(1));
    };
    for (u32 i = 0; i < settle_ticks; ++i) {
        server.capture();
        REQUIRE(apply(server.encode(1)).value_or(false));
    }
    REQUIRE(mirror.entity_count() == entity_count);

    // Jedes Delta gilt nur einmal, deshalb entstehen alle vor der Messung.
    BENCHMARK_ADVANCED("Apply a delta on the client, 500 entities, 64 moved")
    (Catch::Benchmark::Chronometer meter) {
        std::vector<std::vector<std::byte>> messages;
        messages.reserve(static_cast<usize>(meter.runs()));
        for (int i = 0; i < meter.runs(); ++i) {
            server.capture();
            messages.push_back(server.encode(1));
        }
        meter.measure([&](int i) { return apply(messages[static_cast<usize>(i)]); });
    };
    REQUIRE(mirror.stats().missing_base == 0);
    REQUIRE(mirror.last_tick() == server.tick);
}
