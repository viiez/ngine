#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <expected>
#include <format>
#include <memory>
#include <string>
#include <vector>

import ngine.core;
import ngine.input;
import ngine.math;
import ngine.world;
import ngine.terrain;
import app.bots;
import app.game_server;
import app.game_world;
import app.playground;

using namespace ngine;

// Bots (R5.2, R7.2) gegen einen echten Server über UDP auf localhost: Sandbox --bots und der
// Server-Benchmark bauen darauf.
TEST_CASE("Bots join a server over UDP, walk and receive the world", "[app][net]") {
    app::GameWorld game{
        {.content = app::sandbox_content(), .worker_count = 1, .deterministic = true}};
    game.world().create("Terrain").set(terrain::Terrain{.size_x = 4,
                                                        .size_y = 2,
                                                        .size_z = 4,
                                                        .shape = terrain::TerrainShape::Flat,
                                                        .seed = 3,
                                                        .ground = 10.0f});
    auto session = app::ServerSession::create(game, math::DVec3{0.0, 11.0, 0.0});
    REQUIRE(session);
    app::ServerSession& server = **session;
    server.set_report_interval(0);
    server.frame();
    const auto port = server.listen(0);
    REQUIRE(port);

    // Versatz wie bei --bots: Der zweite und dritte beginnen mitten in der Spur und müssen
    // trotzdem sofort laufen.
    std::vector<std::unique_ptr<app::Bot>> bots;
    for (u64 i = 0; i < 3; ++i) {
        bots.push_back(std::make_unique<app::Bot>(nullptr, nullptr, i * 97));
        REQUIRE(bots.back()->connect(std::format("127.0.0.1:{}", *port)));
        CHECK_FALSE(bots.back()->ready());
    }
    app::TickClock clock;
    const auto tick = [&] {
        for (const auto& bot : bots) {
            REQUIRE(bot->frame());
        }
        server.frame();
        clock.wait();
    };
    const auto all_ready = [&] {
        return std::ranges::all_of(bots, [](const auto& bot) { return bot->ready(); });
    };
    for (int i = 0; i < 600 && !all_ready(); ++i) {
        tick();
    }
    REQUIRE(all_ready());
    REQUIRE(server.players().player_count() == 3);

    const auto position_of = [&](app::Bot& bot) {
        const auto* transform =
            game.world().entity(bot.net().figure_on_server()).get<world::Transform>();
        REQUIRE(transform != nullptr);
        return transform->position;
    };
    std::vector<math::DVec3> start;
    for (const auto& bot : bots) {
        start.push_back(position_of(*bot));
    }
    for (int i = 0; i < 120; ++i) {
        tick();
    }
    for (usize i = 0; i < bots.size(); ++i) {
        INFO("Bot " << i);
        CHECK(math::length(position_of(*bots[i]) - start[i]) > 1.0);
        CHECK(bots[i]->net().client().snapshots_applied() > 0);
        CHECK(bots[i]->net().client().mirror().entity_count() >= 3);
    }
}

// Eine neue Aktion in assets/input/default.input darf den Server nicht aussperren: Er bekommt
// dieselbe Belegung. Wer andere Aktionen schickt, bleibt stehen, weil sich seine Werte nicht
// zuordnen lassen.
TEST_CASE("The server takes commands with the actions it was given", "[app][net]") {
    app::GameWorld game{
        {.content = app::sandbox_content(), .worker_count = 1, .deterministic = true}};
    game.world().create("Terrain").set(terrain::Terrain{.size_x = 4,
                                                        .size_y = 2,
                                                        .size_z = 4,
                                                        .shape = terrain::TerrainShape::Flat,
                                                        .seed = 3,
                                                        .ground = 10.0f});
    input::ActionMap actions = input::ActionMap::standard();
    REQUIRE(actions.add(
        {.name = "use", .kind = input::ActionKind::Button, .bindings = {{.source = "Key.E"}}}));
    auto session = app::ServerSession::create(game, math::DVec3{0.0, 11.0, 0.0}, actions);
    REQUIRE(session);
    app::ServerSession& server = **session;
    server.set_report_interval(0);
    server.frame();
    const auto port = server.listen(0);
    REQUIRE(port);

    app::Bot same{nullptr, nullptr, 0, actions};
    app::Bot different{nullptr, nullptr, 0};
    const std::string address = std::format("127.0.0.1:{}", *port);
    REQUIRE(same.connect(address));
    REQUIRE(different.connect(address));
    app::TickClock clock;
    const auto tick = [&] {
        REQUIRE(same.frame());
        REQUIRE(different.frame());
        server.frame();
        clock.wait();
    };
    for (int i = 0; i < 600 && !(same.ready() && different.ready()); ++i) {
        tick();
    }
    REQUIRE(same.ready());
    REQUIRE(different.ready());

    const auto position_of = [&](app::Bot& bot) {
        const auto* transform =
            game.world().entity(bot.net().figure_on_server()).get<world::Transform>();
        REQUIRE(transform != nullptr);
        return math::DVec3{transform->position.x, 0.0, transform->position.z};
    };
    const math::DVec3 same_start = position_of(same);
    const math::DVec3 different_start = position_of(different);
    for (int i = 0; i < 120; ++i) {
        tick();
    }
    CHECK(math::length(position_of(same) - same_start) > 1.0);
    CHECK(math::length(position_of(different) - different_start) < 0.1);
}
