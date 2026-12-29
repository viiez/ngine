#include <catch2/catch_test_macros.hpp>

#include <vector>

import ngine.asset;
import ngine.core;
import ngine.input;
import ngine.math;
import ngine.physics;
import ngine.platform;
import ngine.reflect;
import ngine.render;
import ngine.scene;
import ngine.world;
import app.game_world;
import app.player;
import app.playground;

using namespace ngine;

namespace {

// Boden als unbewegte Box, damit die Figuren ohne Terrain stehen.
void add_ground(world::World& world) {
    world.create("Ground")
        .set(world::Transform{.position = {0.0, -0.5, 0.0}})
        .set(physics::RigidBody{.motion = physics::MotionType::Static})
        .set(physics::Collider{.shape = physics::ShapeType::Box,
                               .half_extents = {30.0f, 0.5f, 30.0f}});
}

struct Run {
    f64 walked = 0.0;
    f64 stood = 0.0;
    u64 checksum = 0;
};

// Zwei Figuren mit eigenen Aktionen (wie zwei Spieler auf dem Server): Eine hält W, die andere
// nichts. Ohne Skripte steuert GameWorld::steer_players() sie in C++.
Run run_two_players(u32 frames) {
    app::GameWorld game{
        {.content = app::sandbox_content(), .worker_count = 2, .deterministic = true}};
    add_ground(game.world());
    world::Entity walker = game.spawn_figure({-2.0, 0.0, 0.0}, "Runner");
    world::Entity stander = game.spawn_figure({2.0, 0.0, 0.0}, "Stander");
    input::ActionState walk{input::ActionMap::standard()};
    input::ActionState idle{input::ActionMap::standard()};
    game.bind_player(walker, walk);
    game.bind_player(stander, idle);
    for (u32 frame = 0; frame < frames; ++frame) {
        walk.begin_frame();
        if (frame == 0) {
            walk.handle(platform::event::KeyPressed{platform::Key::W});
        }
        walk.end_frame(1.0f / 60.0f);
        idle.begin_frame();
        idle.end_frame(1.0f / 60.0f);
        game.steer_players();
        (void)game.update(1.0 / 60.0);
    }
    Run run;
    run.walked =
        math::length(walker.get<world::Transform>()->position - math::DVec3{-2.0, 0.0, 0.0});
    run.stood =
        math::length(stander.get<world::Transform>()->position - math::DVec3{2.0, 0.0, 0.0});
    run.checksum = physics::checksum(game.world());
    game.unbind_player(walker);
    game.unbind_player(stander);
    return run;
}

// Wo auf dem Spielplatz alles liegt, wenn er um origin verschoben ist.
struct Places {
    std::vector<math::DVec3> transforms;
    std::vector<math::DVec3> orbits;
};

Places playground_places(const asset::AssetDatabase& database, math::DVec3 origin) {
    app::GameWorld game{
        {.content = app::sandbox_content(), .database = &database, .worker_count = 1}};
    REQUIRE(app::load_playground(game, origin).from_scene);
    Places places;
    game.world().each<const world::WorldTransform>([&](const world::WorldTransform& transform) {
        places.transforms.push_back(transform.position());
    });
    game.world().each<const app::Orbit>(
        [&](const app::Orbit& orbit) { places.orbits.push_back(orbit.center); });
    return places;
}

} // namespace

TEST_CASE("Game world steers each figure with its own actions", "[game]") {
    const Run run = run_two_players(90);
    // 1,5 s mit 4 m/s, abzüglich Anlauf.
    CHECK(run.walked > 3.0);
    CHECK(run.stood < 0.1);
}

TEST_CASE("Game world computes the same result twice", "[game]") {
    // Grundlage für den Vergleich von Server und --headless (gleiche Prüfsumme).
    const Run a = run_two_players(60);
    const Run b = run_two_players(60);
    CHECK(a.checksum == b.checksum);
}

TEST_CASE("Game content brings its types, systems and figure", "[game]") {
    // Was ein Spiel beiträgt, kommt nur über GameContent herein (R7.3, E2).
    struct Heat {
        f32 value = 0.0f;
    };
    app::GameContent content;
    content.register_types = [](reflect::TypeRegistry& types) {
        types.add<Heat>("Heat").field("value", &Heat::value);
    };
    content.setup = [](app::GameWorld& game) {
        game.simulation().add<Heat>("Heat", [](Heat& heat) { heat.value += 1.0f; },
                                    {.phase = world::Phase::Fixed});
    };
    content.spawn_figure = [](app::GameWorld& game, math::DVec3 position) {
        return game.world().create().set(world::Transform{.position = position}).set(Heat{});
    };
    app::GameWorld game{{.content = content, .worker_count = 1}};
    CHECK(game.types().find("Heat") != nullptr);
    CHECK(game.types().find("Orbit") == nullptr);
    const world::Entity figure = game.spawn_figure({1.0, 2.0, 3.0}, "Stove");
    REQUIRE(figure);
    CHECK(figure.name() == "Stove");
    for (int i = 0; i < 3; ++i) {
        (void)game.update(1.0 / 60.0);
    }
    CHECK(figure.get<Heat>()->value == 3.0f);
}

TEST_CASE("Game world without content spawns a plain figure", "[game]") {
    app::GameWorld game{{.worker_count = 1}};
    const world::Entity figure = game.spawn_figure({0.0, 0.0, 0.0});
    CHECK(app::find_player(game.world()) == figure);
    CHECK_FALSE(game.spawn_prefab("prefabs/player.prefab", {0.0, 0.0, 0.0}));
}

TEST_CASE("Playground scene moves as a whole", "[game]") {
    // Fern vom Ursprung (--far) steht dieselbe Szene, nicht der ältere Spielplatz aus Code: Der
    // Bildvergleich der CI hält beide nebeneinander.
    const auto database = asset::AssetDatabase::open(NGINE_ASSET_SOURCE_DIR);
    REQUIRE(database.has_value());
    const math::DVec3 origin{9.984e6, 0.0, -9.984e6};
    const Places here = playground_places(*database, {0.0, 0.0, 0.0});
    const Places far = playground_places(*database, origin);
    REQUIRE(here.transforms.size() > 50);
    REQUIRE(far.transforms.size() == here.transforms.size());
    for (usize i = 0; i < here.transforms.size(); ++i) {
        CHECK(math::length(far.transforms[i] - origin - here.transforms[i]) < 1e-6);
    }
    REQUIRE_FALSE(here.orbits.empty());
    REQUIRE(far.orbits.size() == here.orbits.size());
    for (usize i = 0; i < here.orbits.size(); ++i) {
        CHECK(math::length(far.orbits[i] - origin - here.orbits[i]) < 1e-6);
    }
}

TEST_CASE("Orbit moves along its path in fixed steps", "[game]") {
    app::GameWorld game{{.content = app::sandbox_content(), .worker_count = 1}};
    const app::Orbit orbit{.radius_x = 2.0f, .radius_z = 2.0f, .speed = 1.0f};
    world::Entity moon = game.world().create("Moon");
    moon.set(world::Transform{.position = app::orbit_position(orbit)}).set(orbit);
    for (int i = 0; i < 60; ++i) {
        (void)game.update(1.0 / 60.0);
    }
    const auto* moved = moon.get<app::Orbit>();
    REQUIRE(moved != nullptr);
    CHECK(moved->time > 0.9f);
    const math::DVec3 at = moon.get<world::Transform>()->position;
    CHECK(math::length(at - app::orbit_position(*moved)) < 1e-6);
}

TEST_CASE("Flashlight follows the view of its figure", "[game]") {
    // Die Taschenlampe (R6.3) zeigt dorthin, wohin die Figur blickt, und sitzt neben dem Auge.
    app::GameWorld game{{.content = app::sandbox_content(), .worker_count = 1}};
    world::Entity figure = game.spawn_figure({10.0, 2.0, -4.0});
    world::Entity lamp;
    game.world().each<const app::Flashlight>(
        [&](world::Entity entity, const app::Flashlight&) { lamp = entity; });
    REQUIRE(lamp);
    REQUIRE(lamp.parent() == figure);
    auto* spot = lamp.get_mut<scene::SpotLight>();
    REQUIRE(spot != nullptr);
    CHECK_FALSE(spot->active);
    CHECK(spot->cast_shadows);
    CHECK(spot->shadow_priority);
    spot->active = true;
    lamp.modified<scene::SpotLight>();

    auto* input = figure.get_mut<app::PlayerInput>();
    input->yaw = 1.0f;
    input->pitch = -0.4f;
    figure.modified<app::PlayerInput>();
    world::Transform root = *figure.get<world::Transform>();
    root.rotation = math::angle_axis(input->yaw, {0.0f, 1.0f, 0.0f});
    figure.set(root);

    app::aim_flashlights(game.world());
    (void)world::update_transforms(game.world());
    const render::LightList lights = render::collect_lights(game.world(), root.position);
    REQUIRE(lights.shadows.size() == 1);
    const render::ShadowRequest& request = lights.shadows.front();
    CHECK(request.priority);
    const math::Vec3 forward = app::view_rotation(*input) * math::Vec3{0.0f, 0.0f, -1.0f};
    CHECK(math::near(request.direction, forward, 1e-4f));
    // Etwas unter dem Auge, rechts und vor der Figur.
    CHECK(request.position.y > 1.0f);
    CHECK(request.position.y < input->eye_height);
    const math::Vec3 right = app::view_rotation(*input) * math::Vec3{1.0f, 0.0f, 0.0f};
    CHECK(math::dot(math::Vec3{request.position.x, 0.0f, request.position.z}, right) > 0.1f);
}
