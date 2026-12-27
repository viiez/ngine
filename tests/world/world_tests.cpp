#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <string>
#include <vector>

import ngine.core;
import ngine.memory;
import ngine.reflect;
import ngine.world;

using namespace ngine;

namespace {

struct Position {
    f32 x = 0.0f;
    f32 y = 0.0f;
};

struct Velocity {
    f32 x = 0.0f;
    f32 y = 0.0f;
};

// Besitzt Heap-Speicher: prüft, dass flecs Konstruktoren und Destruktoren richtig aufruft, wenn
// Entities zwischen Tabellen wandern.
struct Inventory {
    std::vector<std::string> items;
    std::string owner = "nobody";
};

reflect::TypeRegistry make_types() {
    reflect::TypeRegistry types;
    world::register_scene_types(types);
    types.add<Position>("Position").field("x", &Position::x).field("y", &Position::y);
    types.add<Velocity>("Velocity").field("x", &Velocity::x).field("y", &Velocity::y);
    types.add<Inventory>("Inventory").field("owner", &Inventory::owner);
    return types;
}

} // namespace

TEST_CASE("Entities hold components", "[world]") {
    const auto types = make_types();
    world::World world{types};

    world::Entity entity = world.create("Player");
    CHECK(entity.alive());
    CHECK(entity.name() == "Player");
    CHECK_FALSE(entity.has<Position>());

    entity.set(Position{1.0f, 2.0f});
    REQUIRE(entity.has<Position>());
    CHECK(entity.get<Position>()->x == 1.0f);

    entity.get_mut<Position>()->y = 5.0f;
    CHECK(entity.get<Position>()->y == 5.0f);

    entity.set(Position{3.0f, 4.0f});
    CHECK(entity.get<Position>()->x == 3.0f);

    entity.remove<Position>();
    CHECK_FALSE(entity.has<Position>());
    CHECK(entity.get<Position>() == nullptr);
    CHECK(world.entity_count() == 1);
}

TEST_CASE("Destroyed entities are no longer alive", "[world]") {
    const auto types = make_types();
    world::World world{types};

    world::Entity a = world.create();
    const world::Entity copy = a;
    a.destroy();
    CHECK_FALSE(copy.alive());
    CHECK(world.entity_count() == 0);

    // Die Kennung kommt mit neuer Generation wieder; der alte Griff bleibt tot.
    const world::Entity b = world.create();
    CHECK(b.alive());
    CHECK(b != copy);
    CHECK_FALSE(copy.alive());
}

TEST_CASE("Components with heap memory survive table moves", "[world]") {
    const auto types = make_types();
    world::World world{types};

    std::vector<world::Entity> entities;
    for (int i = 0; i < 100; ++i) {
        world::Entity entity = world.create();
        Inventory inventory;
        inventory.owner = "Owner with a long name number " + std::to_string(i);
        inventory.items.assign(static_cast<usize>(i % 5), "Item");
        entity.set(std::move(inventory));
        entities.push_back(entity);
    }
    // Weitere Komponenten verschieben die Entities in andere Tabellen.
    for (usize i = 0; i < entities.size(); i += 2) {
        entities[i].set(Position{});
    }
    for (usize i = 0; i < entities.size(); i += 3) {
        entities[i].destroy();
    }
    for (usize i = 0; i < entities.size(); ++i) {
        if (i % 3 == 0) {
            continue;
        }
        const Inventory* inventory = entities[i].get<Inventory>();
        REQUIRE(inventory != nullptr);
        CHECK(inventory->owner == "Owner with a long name number " + std::to_string(i));
        CHECK(inventory->items.size() == i % 5);
    }
}

TEST_CASE("New components start with their default value", "[world]") {
    const auto types = make_types();
    world::World world{types};
    world::Entity entity = world.create();
    const auto component = world.component<Inventory>();
    const auto* inventory = static_cast<const Inventory*>(world.ensure(entity.id(), component));
    CHECK(inventory->owner == "nobody");
}

TEST_CASE("Queries visit matching entities", "[world]") {
    const auto types = make_types();
    world::World world{types};
    for (int i = 0; i < 10; ++i) {
        world::Entity entity = world.create();
        entity.set(Position{static_cast<f32>(i), 0.0f});
        if (i % 2 == 0) {
            entity.set(Velocity{1.0f, 2.0f});
        }
    }

    auto query = world.query<const Velocity, Position>();
    CHECK(query.count() == 5);
    query.each([](const Velocity& velocity, Position& position) {
        position.x += velocity.x;
        position.y += velocity.y;
    });

    int moved = 0;
    f32 sum = 0.0f;
    world.each<const Position>([&](world::Entity entity, const Position& position) {
        CHECK(entity.alive());
        sum += position.x;
        if (position.y == 2.0f) {
            ++moved;
        }
    });
    CHECK(moved == 5);
    CHECK(sum == 45.0f + 5.0f);
}

TEST_CASE("Structural changes inside each take effect afterwards", "[world]") {
    const auto types = make_types();
    world::World world{types};
    for (int i = 0; i < 4; ++i) {
        world.create().set(Position{});
    }
    world.each<Position>([](world::Entity entity, Position&) { entity.set(Velocity{}); });
    CHECK(world.query<const Velocity>().count() == 4);
}

TEST_CASE("Hierarchy keeps parents and children", "[world]") {
    const auto types = make_types();
    world::World world{types};

    world::Entity sun = world.create("Sun");
    world::Entity earth = world.create("Earth");
    world::Entity moon = world.create("Moon");
    world::Entity mars = world.create("Mars");
    earth.set_parent(sun);
    moon.set_parent(earth);
    mars.set_parent(sun);

    CHECK(moon.parent() == earth);
    CHECK(earth.parent() == sun);
    CHECK_FALSE(sun.parent());
    CHECK(sun.children() == std::vector<world::Entity>{earth, mars});

    // Ein neues Elternteil ersetzt das alte.
    moon.set_parent(mars);
    CHECK(moon.parent() == mars);
    CHECK(earth.children().empty());

    moon.set_parent({});
    CHECK_FALSE(moon.parent());

    // Mit dem Elternteil verschwinden die Kinder.
    moon.set_parent(earth);
    sun.destroy();
    CHECK_FALSE(earth.alive());
    CHECK_FALSE(moon.alive());
    CHECK_FALSE(mars.alive());
    CHECK(world.entity_count() == 0);
}

TEST_CASE("Components can be visited without knowing their type", "[world]") {
    const auto types = make_types();
    world::World world{types};
    world::Entity entity = world.create("Crate");
    entity.set(Position{1.0f, 2.0f});
    world::Entity child = world.create();
    child.set_parent(entity);

    std::vector<std::string> names;
    auto visit = [&](const reflect::TypeInfo& type, world::ComponentId, const void*) {
        names.push_back(type.name);
    };
    world.for_each_component(entity.id(), {.context = &visit,
                                           .visit = [](void* context, const reflect::TypeInfo& type,
                                                       world::ComponentId id, const void* data) {
                                               (*static_cast<decltype(visit)*>(context))(type, id,
                                                                                         data);
                                           }});
    // Die Beziehung zum Elternteil ist keine Komponente.
    CHECK(names == std::vector<std::string>{"Name", "Position"});
}

TEST_CASE("Memory that flecs allocates counts towards the world budget", "[world][memory]") {
    const reflect::TypeRegistry types = make_types();
    const memory::Stats before = memory::stats(memory::Category::World);
    {
        world::World world{types};
        for (i32 i = 0; i < 1000; ++i) {
            world.create().set(Position{static_cast<f32>(i), 0.0f}).set(Velocity{});
        }
        const memory::Stats during = memory::stats(memory::Category::World);
        CHECK(during.current > before.current + 1000 * sizeof(Position));
        CHECK(during.allocations > before.allocations);
    }
    // Andere Welten (z. B. in parallelen Tests) gibt es hier nicht: alles ist zurückgegeben.
    CHECK(memory::stats(memory::Category::World).current == before.current);
}

TEST_CASE("Composite types made at runtime work as components and in scenes", "[world]") {
    reflect::TypeRegistry types;
    world::register_scene_types(types);
    using Field = reflect::TypeRegistry::CompositeField;
    const std::array<Field, 4> fields{
        Field{.name = "on", .type = types.find("bool")},
        Field{.name = "label", .type = types.find("string")},
        Field{.name = "brightness", .type = types.find("f32"), .range = reflect::Range{0.0, 10.0}},
        Field{.name = "color", .type = types.find("Vec3"), .hint = reflect::Hint::Color}};
    const reflect::TypeInfo& lantern = types.add_composite("Lantern", fields);
    CHECK_FALSE(lantern.trivial);
    CHECK(lantern.fields[1].offset % alignof(std::string) == 0);
    CHECK(lantern.size % lantern.alignment == 0);
    CHECK(lantern.fields[2].range->max == 10.0);
    // Standardwerte über die Vorlage.
    auto* prototype = static_cast<std::byte*>(reflect::TypeRegistry::composite_prototype(lantern));
    *reinterpret_cast<bool*>(prototype + lantern.fields[0].offset) = true;
    *reinterpret_cast<std::string*>(prototype + lantern.fields[1].offset) = "Lantern";
    *reinterpret_cast<f32*>(prototype + lantern.fields[2].offset) = 2.5f;

    world::World w{types};
    const world::ComponentId id = w.component(lantern);
    world::Entity entity = w.create("Lamp");
    auto* data = static_cast<std::byte*>(w.ensure(entity.id(), id));
    CHECK(*reinterpret_cast<bool*>(data + lantern.fields[0].offset));
    CHECK(*reinterpret_cast<std::string*>(data + lantern.fields[1].offset) == "Lantern");
    *reinterpret_cast<f32*>(data + lantern.fields[2].offset) = 7.0f;
    *reinterpret_cast<std::string*>(data + lantern.fields[1].offset) =
        "A very long lantern that does not fit into SSO";
    w.modified(entity.id(), id);

    // Szenen speichern und laden zusammengesetzte Typen wie jede Komponente.
    const std::string text = world::save_scene(w);
    CHECK(text.find("\"Lantern\"") != std::string::npos);
    world::World loaded{types};
    REQUIRE(world::load_scene(loaded, text));
    bool found = false;
    loaded.each<const world::Name>([&](world::Entity e, const world::Name& name) {
        if (name.value != "Lamp") {
            return;
        }
        const auto* values =
            static_cast<const std::byte*>(loaded.get(e.id(), loaded.component(lantern)));
        REQUIRE(values != nullptr);
        CHECK(*reinterpret_cast<const f32*>(values + lantern.fields[2].offset) == 7.0f);
        CHECK(*reinterpret_cast<const std::string*>(values + lantern.fields[1].offset) ==
              "A very long lantern that does not fit into SSO");
        found = true;
    });
    CHECK(found);

    // Ersetzen: Der alte Typ bleibt gültig, der Name ist frei für einen neuen.
    types.retire(lantern);
    CHECK(lantern.retired);
    CHECK(types.find("Lantern") == nullptr);
    const std::array<Field, 1> fewer{Field{.name = "on", .type = types.find("bool")}};
    const reflect::TypeInfo& replacement = types.add_composite("Lantern", fewer);
    CHECK(types.find("Lantern") == &replacement);
    CHECK(replacement.trivial);
    CHECK(w.get(entity.id(), id) != nullptr);
}

namespace {

struct Heat {
    f32 degrees = 20.0f;
};
struct Glow {
    f32 strength = 0.0f;
};
struct Torch {
    f32 fuel = 1.0f;
};

} // namespace

TEST_CASE("Components bring the components they require", "[world]") {
    reflect::TypeRegistry types;
    world::register_types(types);
    types.add<Heat>("Heat").field("degrees", &Heat::degrees);
    types.add<Glow>("Glow").require<Heat>().field("strength", &Glow::strength);
    types.add<Torch>("Torch").require<Glow>().require<world::Transform>().field("fuel",
                                                                                &Torch::fuel);
    world::World world{types};
    world::Entity torch = world.create();
    torch.set(Torch{.fuel = 0.5f});
    CHECK(torch.get<Torch>()->fuel == 0.5f);
    // Auch über mehrere Stufen, jeweils mit Standardwert.
    REQUIRE(torch.has<Glow>());
    REQUIRE(torch.has<Heat>());
    CHECK(torch.get<Heat>()->degrees == 20.0f);
    CHECK(torch.has<world::WorldTransform>());
    // Umgekehrt nicht.
    world::Entity stove = world.create();
    stove.set(Heat{.degrees = 90.0f});
    CHECK_FALSE(stove.has<Glow>());
}

TEST_CASE("A world works without the types of terrain and scenes", "[world]") {
    reflect::TypeRegistry types;
    world::register_types(types);
    CHECK(types.find<world::Terrain>() == nullptr);
    CHECK(types.find<world::PrefabInstance>() == nullptr);
    world::World world{types};
    world::Entity entity = world.create("Alone");
    entity.set(world::Transform{.position = {1.0, 2.0, 3.0}});
    world::update_transforms(world);
    CHECK(entity.get<world::WorldTransform>()->position().x == 1.0);
}

TEST_CASE("Registering scene types brings everything below, also twice", "[world]") {
    reflect::TypeRegistry types;
    world::register_scene_types(types);
    CHECK(types.find<world::Transform>() != nullptr);
    CHECK(types.find<world::Terrain>() != nullptr);
    CHECK(types.find<world::PrefabInstance>() != nullptr);
    const usize count = types.types().size();
    world::register_scene_types(types);
    world::register_types(types);
    CHECK(types.types().size() == count);
}
