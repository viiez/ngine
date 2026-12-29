#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>
#include <vector>

import ngine.core;
import ngine.reflect;
import ngine.filesystem;
import ngine.world;
import ngine.terrain;
import ngine.scene;

using namespace ngine;

namespace {

struct Orbit {
    f64 radius = 0.0;
    f32 speed = 0.0f;
    f32 angle = 0.0f;
};

struct Planet {
    std::string kind;
    bool habitable = false;
};

reflect::TypeRegistry make_types() {
    reflect::TypeRegistry types;
    scene::register_types(types);
    types.add<Orbit>("Orbit")
        .field("radius", &Orbit::radius)
        .field("speed", &Orbit::speed)
        .field("angle", &Orbit::angle);
    types.add<Planet>("Planet").field("kind", &Planet::kind).field("habitable", &Planet::habitable);
    return types;
}

void build_solar_system(world::World& world) {
    world::Entity sun = world.create("Sun");
    world::Entity earth = world.create("Earth");
    earth.set(Orbit{1.496e11, 0.01f, 0.5f}).set(Planet{"Rock", true}).set_parent(sun);
    world::Entity moon = world.create("Moon");
    moon.set(Orbit{3.844e8, 0.1f, 1.0f}).set_parent(earth);
    world::Entity mars = world.create("Mars");
    mars.set(Orbit{2.279e11, 0.008f, 2.0f}).set(Planet{"Rock", false}).set_parent(sun);
    world.create("Comet without a parent").set(Orbit{1e12, 0.001f, 0.0f});
}

} // namespace

TEST_CASE("Scenes round trip with hierarchy and components", "[scene]") {
    const auto types = make_types();
    world::World original{types};
    build_solar_system(original);
    const std::string text = scene::save_scene(original);

    world::World loaded{types};
    const auto count = scene::load_scene(loaded, text);
    REQUIRE(count);
    CHECK(*count == 5);
    CHECK(loaded.entity_count() == 5);
    // Dieselbe Szene ergibt denselben Text: Hierarchie, Reihenfolge und Werte sind gleich.
    CHECK(scene::save_scene(loaded) == text);

    int moons = 0;
    loaded.each<const world::Name>([&](world::Entity entity, const world::Name& name) {
        if (name.value == "Moon") {
            ++moons;
            REQUIRE(entity.parent());
            CHECK(entity.parent().name() == "Earth");
            CHECK(entity.parent().parent().name() == "Sun");
            CHECK(entity.get<Orbit>()->radius == 3.844e8);
        }
    });
    CHECK(moons == 1);
}

TEST_CASE("Scene files are written and read", "[scene]") {
    const auto types = make_types();
    world::World original{types};
    build_solar_system(original);

    const auto base = std::filesystem::temp_directory_path() / "ngine_scene_tests";
    const std::u8string base_text = base.u8string();
    const std::string dir{base_text.begin(), base_text.end()};
    const std::string path = filesystem::join(dir, "solar-system.scene.json");
    REQUIRE(scene::save_scene_file(original, path));

    world::World loaded{types};
    const auto count = scene::load_scene_file(loaded, path);
    REQUIRE(count);
    CHECK(*count == 5);
    static_cast<void>(filesystem::remove(dir));
}

TEST_CASE("Scenes keep unknown components and defaults for missing fields", "[scene]") {
    const auto types = make_types();
    world::World world{types};
    const auto count = scene::load_scene(world, R"({
        "format": "ngine.scene", "version": 1,
        "entities": [
            {"id": 7, "components": {"Name": {"value": "A"}, "Does not exist": {}}},
            {"id": 3, "parent": 7, "components": {"Orbit": {"speed": 2}}}
        ]
    })");
    REQUIRE(count);
    CHECK(*count == 2);
    world.each<const Orbit>([](world::Entity entity, const Orbit& orbit) {
        CHECK(orbit.speed == 2.0f);
        CHECK(orbit.radius == 0.0);
        CHECK(entity.parent().name() == "A");
    });
}

TEST_CASE("Unknown components survive saving and are adopted once the type exists", "[scene]") {
    const std::string text = R"({
        "format": "ngine.scene", "version": 1,
        "entities": [
            {"id": 1, "components": {"Name": {"value": "A"}, "Lantern": {"on": true, "color": {"x": 1, "y": 0.5, "z": 0}}}}
        ]
    })";
    // Ohne den Typ (z. B. Skript fehlt): Werte bleiben als JSON und kommen beim Speichern zurück.
    reflect::TypeRegistry types;
    scene::register_types(types);
    world::World world{types};
    REQUIRE(scene::load_scene(world, text));
    const std::string saved = scene::save_scene(world);
    CHECK(saved.find("\"Lantern\": {") != std::string::npos);
    CHECK(saved.find("\"on\": true") != std::string::npos);
    CHECK(saved.find("UnknownComponents") == std::string::npos);
    world::World again{types};
    REQUIRE(scene::load_scene(again, saved));
    CHECK(scene::save_scene(again) == saved);

    // Der Typ kommt dazu (Skripte gebaut): adopt_unknown_components übernimmt die Werte.
    const reflect::TypeInfo& bool_type = *types.find("bool");
    const reflect::TypeInfo* vec3 = types.find("Vec3");
    REQUIRE(vec3 != nullptr);
    const std::vector<reflect::TypeRegistry::CompositeField> fields{
        {.name = "on", .type = &bool_type}, {.name = "color", .type = vec3}};
    const reflect::TypeInfo& lantern = types.add_composite("Lantern", fields);
    CHECK(scene::adopt_unknown_components(world) == 1);
    usize found = 0;
    world.each<const world::Name>([&](world::Entity entity, const world::Name&) {
        const void* data = world.get(entity.id(), world.component(lantern));
        REQUIRE(data != nullptr);
        CHECK(*static_cast<const bool*>(data));
        CHECK_FALSE(entity.has<scene::UnknownComponents>());
        ++found;
    });
    CHECK(found == 1);
    const std::string adopted = scene::save_scene(world);
    CHECK(adopted.find("\"on\": true") != std::string::npos);
    CHECK(adopted.find("\"x\": 1.0") != std::string::npos); // jetzt mit Typ geschrieben
}

TEST_CASE("Scenes keep their order when the world reuses ids", "[scene]") {
    const auto types = make_types();
    world::World original{types};
    build_solar_system(original);
    const std::string text = scene::save_scene(original);

    // Gelöschte Entities hinterlassen Kennungen, die die Welt in umgekehrter Reihenfolge wieder
    // vergibt (wie beim Öffnen einer Szene im Editor).
    world::World loaded{types};
    std::vector<world::Entity> old;
    for (int i = 0; i < 8; ++i) {
        old.push_back(loaded.create());
    }
    for (world::Entity& entity : old) {
        entity.destroy();
    }
    REQUIRE(scene::load_scene(loaded, text));
    CHECK(scene::save_scene(loaded) == text);
}

TEST_CASE("Failed scene loads leave no empty entities", "[scene]") {
    const auto types = make_types();
    world::World world{types};
    CHECK_FALSE(scene::load_scene(world, R"({"format": "ngine.scene", "version": 1,
        "entities": [{"id": 1}, {"id": 2, "parent": 7}, {"id": 3}]})"));
    // Die erste Entity ist geladen; die zweite scheitert und bleibt wie die dritte nicht übrig
    // (seit R2.5 prüft das Laden den Elternteil, bevor es die Entity vergibt).
    CHECK(world.entity_count() == 1);
}

TEST_CASE("Invalid scenes report errors", "[scene]") {
    const auto types = make_types();
    world::World world{types};
    CHECK_FALSE(scene::load_scene(world, "not json"));
    CHECK_FALSE(scene::load_scene(world, R"({"format": "other", "version": 1, "entities": []})"));
    CHECK_FALSE(
        scene::load_scene(world, R"({"format": "ngine.scene", "version": 2, "entities": []})"));
    CHECK_FALSE(scene::load_scene(
        world, R"({"format": "ngine.scene", "version": 1, "entities": [{"id": 1, "parent": 2}]})"));
    CHECK_FALSE(scene::load_scene(
        world, R"({"format": "ngine.scene", "version": 1, "entities": [{"id": 1}, {"id": 1}]})"));

    const auto wrong_value = scene::load_scene(world, R"({
        "format": "ngine.scene", "version": 1,
        "entities": [{"id": 1, "components": {"Orbit": {"radius": "far"}}}]
    })");
    REQUIRE_FALSE(wrong_value);
    CHECK(wrong_value.error().find("radius") != std::string::npos);
}

TEST_CASE("An empty world saves an empty scene", "[scene]") {
    const auto types = make_types();
    const world::World world{types};
    const std::string text = scene::save_scene(world);
    world::World loaded{types};
    CHECK(scene::load_scene(loaded, text) == 0u);
}

TEST_CASE("Registering scene types brings everything below, also twice", "[scene]") {
    reflect::TypeRegistry types;
    scene::register_types(types);
    CHECK(types.find<world::Transform>() != nullptr);
    CHECK(types.find<terrain::Terrain>() != nullptr);
    CHECK(types.find<scene::PrefabInstance>() != nullptr);
    const usize count = types.types().size();
    scene::register_types(types);
    world::register_types(types);
    CHECK(types.types().size() == count);
}
