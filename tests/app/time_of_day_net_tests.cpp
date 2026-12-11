#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <format>
#include <memory>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

import ngine.core;
import ngine.math;
import ngine.net;
import ngine.reflect;
import ngine.render;
import ngine.replication;
import ngine.world;
import app.game_world;

// Tageszeit im Netz (R6.4, NAT-03): Der Server zählt die Uhr im festen Schritt und repliziert sie
// als globale Komponente; zwei Clients glätten sie mit render::TimeOfDayFollower zwischen den
// Schnappschüssen. Alle drei zeigen dieselbe Zeit (bis auf die Verzögerung der Interpolation),
// und die Uhr der Clients läuft ohne Sprünge.

using namespace ngine;

namespace {

// Zeitraffer: zehn Spielminuten je Sekunde.
constexpr f32 speed = 600.0f;

f64 hours_of(world::World& world) {
    const std::optional<render::SkySetup> sky = render::find_sky(world);
    return sky ? sky->time.hours : -1.0;
}

struct SkyClient {
    explicit SkyClient(u16 port) {
        game.set_clock(false);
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
        client->mirror().interpolate(1.0 / 60.0);
        follower.follow(game.world(), client->mirror().last_tick(), client->mirror().render_tick(),
                        replication::snapshot_rate);
        (void)game.update(1.0 / 60.0);
        const f64 hours = hours_of(game.world());
        if (hours >= 0.0) {
            shown.push_back(hours);
        }
    }

    app::GameWorld game{{.worker_count = 1}};
    std::unique_ptr<replication::Schema> schema;
    std::unique_ptr<net::Transport> transport;
    std::unique_ptr<replication::Client> client;
    render::TimeOfDayFollower follower;
    std::vector<replication::Received> received;
    std::vector<f64> shown;
};

} // namespace

TEST_CASE("Server and two clients share the time of day", "[app][net]") {
    app::GameWorld server{{.worker_count = 1}};
    world::World& world = server.world();
    render::create_sky(world, render::TimeOfDay{.hours = 17.0, .speed = speed});
    replication::register_types(server.types());
    const replication::Schema schema{server.types()};
    auto created = net::Transport::create();
    REQUIRE(created);
    std::unique_ptr<net::Transport> transport = std::move(*created);
    const auto bound = transport->listen(0);
    REQUIRE(bound);
    replication::Server replication{*transport, world, schema};
    const reflect::TypeRegistry& types = server.types();
    const std::array<const reflect::TypeInfo*, 3> global{&types.get<render::TimeOfDay>(),
                                                         &types.get<render::Atmosphere>(),
                                                         &types.get<render::DirectionalLight>()};
    replication.set_global(global);

    SkyClient a{*bound};
    SkyClient b{*bound};
    std::vector<replication::Received> received;
    auto next = std::chrono::steady_clock::now();
    const auto frame = [&](u32 index) {
        received.clear();
        replication.poll(received);
        (void)server.update(1.0 / 60.0);
        if (index % 2 == 0) {
            replication.send_snapshot();
        }
        a.frame();
        b.frame();
        next += std::chrono::microseconds{16'667};
        std::this_thread::sleep_until(next);
    };
    u32 index = 0;
    for (; index < 600 && (a.shown.size() < 30 || b.shown.size() < 30); ++index) {
        frame(index);
    }
    REQUIRE(a.shown.size() >= 30);
    REQUIRE(b.shown.size() >= 30);
    const usize start_a = a.shown.size();
    const usize start_b = b.shown.size();
    for (u32 i = 0; i < 120; ++i) {
        frame(index++);
    }

    // Dieselbe Zeit: Die Clients zeichnen wenige Ticks hinter dem Server, bei zehn Spielminuten je
    // Sekunde also höchstens etwa eine Spielminute.
    const f64 truth = hours_of(world);
    const f64 tolerance = static_cast<f64>(speed) * 0.25 / 3600.0;
    INFO("Server " << truth << ", A " << a.shown.back() << ", B " << b.shown.back());
    CHECK(std::abs(a.shown.back() - truth) < tolerance);
    CHECK(std::abs(b.shown.back() - truth) < tolerance);
    CHECK(std::abs(a.shown.back() - b.shown.back()) < tolerance);

    // Ohne Sprünge: Jedes Bild rückt die Uhr um etwa eine Sechzigstel Sekunde mal Tempo vor, nie
    // rückwärts und nie um ein Vielfaches.
    const f64 step = static_cast<f64>(speed) / 60.0 / 3600.0;
    for (const auto& [shown, from] :
         std::array{std::pair{&a.shown, start_a}, std::pair{&b.shown, start_b}}) {
        f64 largest = 0.0;
        f64 smallest = 1.0;
        for (usize i = from + 1; i < shown->size(); ++i) {
            const f64 delta = (*shown)[i] - (*shown)[i - 1];
            largest = std::max(largest, delta);
            smallest = std::min(smallest, delta);
        }
        INFO("Schritte " << smallest / step << " bis " << largest / step << " Bilder");
        CHECK(smallest > 0.0);
        CHECK(largest < step * 3.0);
    }

    // Die Sonne der Clients folgt ihrer eigenen, geglätteten Uhr.
    const std::optional<render::SkySetup> sky = render::find_sky(a.game.world());
    REQUIRE(sky);
    const render::SkyLights lights = render::sky_lights(sky->time, sky->atmosphere);
    bool checked = false;
    a.game.world()
        .each<const render::Celestial, const world::Transform, const render::DirectionalLight>(
            [&](const render::Celestial& celestial, const world::Transform& transform,
                const render::DirectionalLight& light) {
                if (celestial.body != render::CelestialBody::Sun) {
                    return;
                }
                checked = true;
                CHECK(light.active == lights.sun_active);
                const math::Vec3 shine = transform.rotation * math::Vec3{0.0f, 0.0f, -1.0f};
                CHECK(math::near(shine, -lights.to_sun, 1e-3f));
            });
    CHECK(checked);
}
