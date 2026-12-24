#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <vector>

import ngine.core;
import ngine.math;
import ngine.reflect;
import ngine.world;

// ECS und Transforms (WORLD-01, WORLD-03). 100.000 Entities ist das Ziel des Benchmarks für
// Objekte im Bild (R7.2).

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

reflect::TypeRegistry make_types() {
    reflect::TypeRegistry types;
    world::register_types(types);
    types.add<Position>("Position").field("x", &Position::x).field("y", &Position::y);
    types.add<Velocity>("Velocity").field("x", &Velocity::x).field("y", &Velocity::y);
    return types;
}

} // namespace

TEST_CASE("Entities", "[world]") {
    const reflect::TypeRegistry types = make_types();
    world::World world{types};
    constexpr u32 count = 100'000;
    constexpr u32 some = 1000;
    std::vector<world::Entity> entities;
    entities.reserve(count);
    for (u32 i = 0; i < count; ++i) {
        entities.push_back(world.create().set(Position{}).set(Velocity{1.0f, 0.5f}));
    }

    // TD-09: Komponente über ihren C++-Typ suchen.
    BENCHMARK("Entity::get<T>(), zweimal für 1.000 Entities") {
        f32 sum = 0.0f;
        for (u32 i = 0; i < some; ++i) {
            sum += entities[i].get<Position>()->x + entities[i].get<Velocity>()->y;
        }
        return sum;
    };

    const auto query = world.query<const Velocity, Position>();
    BENCHMARK("Query::each(), 2 Komponenten von 100.000 Entities") {
        query.each([](const Velocity& velocity, Position& position) {
            position.x += velocity.x * 0.01f;
            position.y += velocity.y * 0.01f;
        });
    };

    BENCHMARK("1.000 Entities mit 2 Komponenten anlegen und löschen") {
        std::vector<world::Entity> made;
        made.reserve(some);
        for (u32 i = 0; i < some; ++i) {
            made.push_back(world.create().set(Position{}).set(Velocity{}));
        }
        for (world::Entity& entity : made) {
            entity.destroy();
        }
    };

    REQUIRE(query.count() == count);
    REQUIRE(entities.front().get<Position>()->x > 0.0f);
}

TEST_CASE("Transforms", "[world]") {
    const reflect::TypeRegistry types = make_types();
    world::World world{types};
    constexpr u32 root_count = 10'000;
    constexpr u32 children = 9;
    constexpr usize transform_count = usize{root_count} * (children + 1);
    std::vector<world::Entity> roots;
    roots.reserve(root_count);
    for (u32 i = 0; i < root_count; ++i) {
        world::Entity root =
            world.create().set(world::Transform{.position = {static_cast<f64>(i), 0.0, 0.0}});
        for (u32 child = 0; child < children; ++child) {
            world.create()
                .set(world::Transform{.position = {0.0, static_cast<f64>(child), 0.0}})
                .set_parent(root);
        }
        roots.push_back(root);
    }
    REQUIRE(world::update_transforms(world) == transform_count);

    BENCHMARK("100.000 Transforms in Ruhe") {
        return world::update_transforms(world);
    };

    const auto move = [&](u32 count) {
        for (u32 i = 0; i < count; ++i) {
            roots[i].get_mut<world::Transform>()->position.y += 0.01;
            roots[i].modified<world::Transform>();
        }
        return world::update_transforms(world);
    };
    // Die Erkennung arbeitet je Chunk (TD-15), deshalb kostet ein Prozent mehr als ein Hundertstel.
    BENCHMARK("100.000 Transforms, 1 % der Gruppen bewegt") {
        return move(root_count / 100);
    };
    BENCHMARK("100.000 Transforms, alle bewegt") {
        return move(root_count);
    };
    REQUIRE(move(root_count) == transform_count);
}
