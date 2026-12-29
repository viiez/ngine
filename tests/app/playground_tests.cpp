#include <catch2/catch_test_macros.hpp>

#include <vector>

import ngine.asset;
import ngine.core;
import ngine.game;
import ngine.math;
import ngine.render;
import ngine.scene;
import ngine.world;
import app.playground;

// Inhalt der Sandbox (R7.3, E2) in einer Spielwelt ohne GPU: Spielplatz, Kreisbahnen und Figur.

using namespace ngine;

namespace {

// Wo auf dem Spielplatz alles liegt, wenn er um origin verschoben ist.
struct Places {
    std::vector<math::DVec3> transforms;
    std::vector<math::DVec3> orbits;
};

Places playground_places(const asset::AssetDatabase& database, math::DVec3 origin) {
    game::GameWorld game{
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

TEST_CASE("Playground scene moves as a whole", "[app][game]") {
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

TEST_CASE("Orbit moves along its path in fixed steps", "[app][game]") {
    game::GameWorld game{{.content = app::sandbox_content(), .worker_count = 1}};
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

TEST_CASE("Flashlight follows the view of its figure", "[app][game]") {
    // Die Taschenlampe (R6.3) zeigt dorthin, wohin die Figur blickt, und sitzt neben dem Auge.
    game::GameWorld game{{.content = app::sandbox_content(), .worker_count = 1}};
    world::Entity figure = game.spawn_figure({10.0, 2.0, -4.0});
    world::Entity lamp;
    game.world().each<const game::Flashlight>(
        [&](world::Entity entity, const game::Flashlight&) { lamp = entity; });
    REQUIRE(lamp);
    REQUIRE(lamp.parent() == figure);
    auto* spot = lamp.get_mut<scene::SpotLight>();
    REQUIRE(spot != nullptr);
    CHECK_FALSE(spot->active);
    CHECK(spot->cast_shadows);
    CHECK(spot->shadow_priority);
    spot->active = true;
    lamp.modified<scene::SpotLight>();

    auto* input = figure.get_mut<game::PlayerInput>();
    input->yaw = 1.0f;
    input->pitch = -0.4f;
    figure.modified<game::PlayerInput>();
    world::Transform root = *figure.get<world::Transform>();
    root.rotation = math::angle_axis(input->yaw, {0.0f, 1.0f, 0.0f});
    figure.set(root);

    game::aim_flashlights(game.world());
    (void)world::update_transforms(game.world());
    const render::LightList lights = render::collect_lights(game.world(), root.position);
    REQUIRE(lights.shadows.size() == 1);
    const render::ShadowRequest& request = lights.shadows.front();
    CHECK(request.priority);
    const math::Vec3 forward = game::view_rotation(*input) * math::Vec3{0.0f, 0.0f, -1.0f};
    CHECK(math::near(request.direction, forward, 1e-4f));
    // Etwas unter dem Auge, rechts und vor der Figur.
    CHECK(request.position.y > 1.0f);
    CHECK(request.position.y < input->eye_height);
    const math::Vec3 right = game::view_rotation(*input) * math::Vec3{1.0f, 0.0f, 0.0f};
    CHECK(math::dot(math::Vec3{request.position.x, 0.0f, request.position.z}, right) > 0.1f);
}
