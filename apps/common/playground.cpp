module;

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

module app.playground;

import ngine.core;
import ngine.asset;
import ngine.audio;
import ngine.input;
import ngine.jobs;
import ngine.math;
import ngine.physics;
import ngine.reflect;
import ngine.scene;
import ngine.terrain;
import ngine.world;
import app.model_shapes;
import app.player;
import app.prefabs;

namespace app {

// MSVC sieht die using-Deklarationen der Schnittstelle hier nicht (wie in benchmark/path.cpp).
using namespace ngine;
using math::DVec3;
using math::Vec3;

namespace {

enum PlaygroundMaterial : u8 {
    ground_material,
    wood_material,
    ball_material,
    ramp_material,
    figure_material
};

// Ebene für Türme und Kugeln (R4.3): halbe Maße; sie reicht tief in den Hang hinein.
constexpr Vec3 platform_half{11.0f, 4.0f, 5.0f};

constexpr f32 ball_radius = 0.3f;

asset::Material plain_material(std::string name, math::Vec4 color, f32 roughness) {
    asset::Material result;
    result.name = std::move(name);
    result.base_color = color;
    result.metallic = 0.0f;
    result.roughness = roughness;
    return result;
}

// Keil: unten 3 × 6 m, hinten 1,5 m hoch, vorn auf dem Boden. Spitze zeigt nach +z.
asset::Primitive make_ramp() {
    constexpr f32 w = 1.5f;
    constexpr f32 l = 3.0f;
    constexpr f32 h = 1.5f;
    const Vec3 p[6] = {{-w, 0.0f, -l}, {w, 0.0f, -l}, {w, 0.0f, l},
                       {-w, 0.0f, l},  {-w, h, -l},   {w, h, -l}};
    // Flächen mit eigenen Eckpunkten (scharfe Kanten), gegen den Uhrzeigersinn von außen.
    const std::vector<std::vector<u32>> faces = {
        {0, 1, 2, 3}, // unten (wird umgedreht)
        {3, 2, 5, 4}, // schräge Oberseite
        {0, 4, 5, 1}, // hinten
        {0, 3, 4},    // links
        {1, 5, 2},    // rechts
    };
    asset::Primitive primitive;
    for (usize f = 0; f < faces.size(); ++f) {
        std::vector<u32> face = faces[f];
        if (f == 0) {
            std::ranges::reverse(face);
        }
        const auto base = static_cast<u32>(primitive.vertices.size());
        for (const u32 index : face) {
            primitive.vertices.push_back(asset::Vertex{.position = p[index],
                                                       .normal = {0.0f, 1.0f, 0.0f},
                                                       .tangent = {1.0f, 0.0f, 0.0f, 1.0f},
                                                       .uv = {p[index].x, p[index].z}});
        }
        for (u32 i = 1; i + 1 < face.size(); ++i) {
            primitive.indices.push_back(base);
            primitive.indices.push_back(base + i);
            primitive.indices.push_back(base + i + 1);
        }
    }
    asset::generate_normals(primitive.vertices, primitive.indices);
    asset::generate_tangents(primitive.vertices, primitive.indices);
    return primitive;
}

// Kapsel mit dem Fußpunkt im Ursprung: Kugel, deren obere Hälfte nach oben rückt.
asset::Primitive make_capsule(f32 radius, f32 height) {
    asset::Primitive primitive = asset::make_sphere(radius, 24, 12);
    const f32 middle = std::max(height - 2.0f * radius, 0.0f);
    for (asset::Vertex& vertex : primitive.vertices) {
        vertex.position.y += radius + (vertex.position.y > 1e-4f ? middle : 0.0f);
    }
    return primitive;
}

asset::Mesh mesh_of(std::string name, asset::Primitive primitive, u32 material) {
    primitive.material = material;
    asset::Mesh mesh{.name = std::move(name), .primitives = {}};
    mesh.primitives.push_back(std::move(primitive));
    return mesh;
}

// Himmel des Spielplatzes (seit R6.4): 15:30 Uhr im Sommer steht die Sonne etwa dort, wo sie bis
// R6.3 fest stand (Südwesten, gut 40 Grad hoch). Den Nebel legt build_playground() nach der Lage
// der Ebene in die Senken.
world::Entity add_playground_sky(world::World& world, f32 fog_height) {
    world::Entity sky = scene::create_sky(world, scene::TimeOfDay{.hours = 15.5},
                                          scene::Atmosphere{.fog_height = fog_height});
    // Wind (R6.5): biegt Gras und Bäume und schiebt den Nebel.
    sky.set(scene::Wind{});
    return sky;
}

// Höhe der Oberfläche unter (x, z), von oben gesucht.
std::optional<f64> surface_height(world::Entity terrain, f64 x, f64 z, f64 top) {
    const auto hit = terrain::raycast_terrain(terrain, {x, top, z}, {0.0f, -1.0f, 0.0f}, 400.0);
    if (!hit) {
        return std::nullopt;
    }
    return hit->y;
}

void register_orbit(reflect::TypeRegistry& types) {
    if (types.find<Orbit>() == nullptr) {
        types.add<Orbit>("Orbit")
            .field("center", &Orbit::center)
            .field("radius_x", &Orbit::radius_x)
            .range(0.0, 100.0)
            .field("radius_z", &Orbit::radius_z)
            .range(0.0, 100.0)
            .field("bob", &Orbit::bob)
            .range(0.0, 100.0)
            .field("speed", &Orbit::speed)
            .field("bob_speed", &Orbit::bob_speed)
            .field("phase", &Orbit::phase)
            .hint(reflect::Hint::Angle)
            .field("time", &Orbit::time);
    }
}

// Kreisbahnen in der festen Simulation mit Interpolation: Sie laufen bei jeder Bildrate gleich
// schnell und ruckeln trotzdem nicht (R4.1).
void add_orbits(world::World& world, world::Simulation& simulation) {
    simulation.add<Orbit, world::Transform>("Circular orbits",
                                            [&world](Orbit& orbit, world::Transform& transform) {
                                                orbit.time += world.time().delta;
                                                transform.position = orbit_position(orbit);
                                            },
                                            {.phase = world::Phase::Fixed});
}

// Kugel aus dem Auge der Figur in Blickrichtung (Server), wie ModelScene::throw_ball() lokal.
void throw_from_figure(GameWorld& game, world::Entity figure) {
    const auto* transform = figure ? figure.get<world::WorldTransform>() : nullptr;
    const auto* input = figure ? figure.get<PlayerInput>() : nullptr;
    if (transform == nullptr || input == nullptr) {
        return;
    }
    f32 eye = input->eye_height;
    if (const auto* motion = figure.get<physics::CharacterMotion>();
        motion != nullptr && motion->crouched) {
        eye *= 0.6f;
    }
    throw_ball(game.world(), transform->position() + DVec3{0.0, static_cast<f64>(eye), 0.0},
               view_rotation(*input));
}

// Summen, das um die Ebene des Spielplatzes kreist (R4.5): zeigt Doppler und Panning. Gut 12 m/s
// auf der Bahn verschieben die Tonhöhe um etwa einen halben Halbton. Ohne Datenbank oder Klang
// entsteht nichts.
void add_playground_hum(world::World& world, const PlaygroundLayout& layout,
                        const asset::AssetDatabase* database) {
    const asset::AssetInfo* hum =
        database != nullptr ? database->find_path("sounds/world/hum.wav") : nullptr;
    if (hum == nullptr) {
        return;
    }
    const Orbit orbit{.center = layout.platform + DVec3{0.0, 2.5, 0.0},
                      .radius_x = 9.0f,
                      .radius_z = 9.0f,
                      .bob = 1.0f,
                      .speed = 1.4f,
                      .bob_speed = 0.7f};
    world.create("Buzzer")
        .set(world::Transform{.position = orbit_position(orbit), .scale = {0.3f, 0.3f, 0.3f}})
        .set(scene::MeshRenderer{.mesh = playground_ref(playground_ball)})
        .set(orbit)
        .set(audio::AudioSource{.sound = hum->id,
                                .volume = 0.5f,
                                .loop = true,
                                .min_distance = 2.0f,
                                .max_distance = 35.0f});
}

// Verschiebt alles in der Welt um offset: die Lagen ohne Vorfahren mit Transform und die
// Mittelpunkte ihrer Kreisbahnen. Lichtungen der Vegetation liegen relativ zum Terrain und gehen
// mit.
void move_everything(world::World& world, DVec3 offset) {
    const world::ComponentId transform = world.component<world::Transform>();
    const auto moves_alone = [&](world::Entity entity) {
        u64 ancestor = world.parent(entity.id());
        while (ancestor != 0 && !world.has(ancestor, transform)) {
            ancestor = world.parent(ancestor);
        }
        return ancestor == 0;
    };
    world.each<world::Transform>([&](world::Entity entity, world::Transform& value) {
        if (moves_alone(entity)) {
            value.position = value.position + offset;
        }
    });
    world.each<Orbit>([&](world::Entity entity, Orbit& orbit) {
        if (moves_alone(entity)) {
            orbit.center = orbit.center + offset;
        }
    });
}

// Regen aus count Körpern (Kisten und Kugeln im Wechsel) in einem Raster über dem Boden, für die
// Messung mit vielen bewegten Körpern (--bodies).
void rain_bodies(world::World& world, DVec3 origin, u32 count) {
    const auto side = static_cast<u32>(std::ceil(std::sqrt(static_cast<f64>(count) / 10.0)));
    for (u32 i = 0; i < count; ++i) {
        const u32 layer = i / (side * side);
        const u32 cell = i % (side * side);
        const u32 row = cell / side;
        const DVec3 position = origin + DVec3{(static_cast<f64>(cell % side) - side * 0.5) * 1.6,
                                              6.0 + static_cast<f64>(layer) * 1.6,
                                              (static_cast<f64>(row) - side * 0.5) * 1.6};
        if (i % 2 == 0) {
            (void)add_box(world, position);
        } else {
            (void)add_ball(world, position, {});
        }
    }
}

} // namespace

DVec3 orbit_position(const Orbit& orbit) {
    const f32 angle = orbit.phase + orbit.time * orbit.speed;
    const f32 height =
        orbit.bob * (0.5f + 0.5f * std::sin(orbit.time * orbit.bob_speed + orbit.phase * 2.0f));
    return orbit.center + DVec3{std::cos(angle) * static_cast<f64>(orbit.radius_x), height,
                                std::sin(angle) * static_cast<f64>(orbit.radius_z)};
}

GameContent sandbox_content() {
    return {.register_types = register_orbit,
            .setup =
                [](GameWorld& game) {
                    add_orbits(game.world(), game.simulation());
                    game.shapes().add(playground_id, playground_model());
                },
            .spawn_figure =
                [](GameWorld& game, DVec3 position) {
                    const world::Entity figure =
                        game.spawn_prefab("prefabs/player.prefab", position);
                    return figure ? figure : add_player(game.world(), position);
                },
            .on_command =
                [](GameWorld& game, world::Entity figure, const input::ActionState& actions) {
                    if (actions.pressed("throw")) {
                        throw_from_figure(game, figure);
                    }
                }};
}

asset::Model playground_model() {
    asset::Model model;
    model.meshes.push_back(
        mesh_of("Ground", asset::make_box({40.0f, 0.5f, 40.0f}), ground_material));
    model.meshes.push_back(mesh_of("Crate", asset::make_box({0.5f, 0.5f, 0.5f}), wood_material));
    model.meshes.push_back(mesh_of("Ball", asset::make_sphere(ball_radius, 24, 12), ball_material));
    model.meshes.push_back(mesh_of("Ramp", make_ramp(), ramp_material));
    model.meshes.push_back(mesh_of("Platform", asset::make_box(platform_half), ramp_material));
    const physics::CharacterController figure;
    model.meshes.push_back(
        mesh_of("Figure", make_capsule(figure.radius, figure.height), figure_material));
    model.materials.push_back(plain_material("Ground", {0.45f, 0.47f, 0.45f, 1.0f}, 0.9f));
    model.materials.push_back(plain_material("Wood", {0.62f, 0.42f, 0.24f, 1.0f}, 0.7f));
    model.materials.push_back(plain_material("Ball", {0.85f, 0.2f, 0.15f, 1.0f}, 0.35f));
    model.materials.push_back(plain_material("Ramp", {0.55f, 0.55f, 0.6f, 1.0f}, 0.6f));
    model.materials.push_back(plain_material("Figure", {0.2f, 0.45f, 0.85f, 1.0f}, 0.5f));
    return model;
}

asset::AssetRef playground_ref(PlaygroundMesh mesh) {
    return {.asset = playground_id, .index = mesh};
}

world::Entity add_box(world::World& world, DVec3 position, std::string_view name) {
    world::Entity box = name.empty() ? world.create() : world.create(name);
    box.set(world::Transform{.position = position})
        .set(physics::RigidBody{.mass = 20.0f})
        .set(physics::Collider{.shape = physics::ShapeType::Box})
        .set(scene::MeshRenderer{.mesh = playground_ref(playground_box)});
    return box;
}

world::Entity add_ball(world::World& world, DVec3 position, Vec3 velocity) {
    world::Entity ball = world.create();
    ball.set(world::Transform{.position = position})
        .set(physics::RigidBody{.mass = 5.0f, .restitution = 0.3f, .linear_velocity = velocity})
        .set(physics::Collider{.shape = physics::ShapeType::Sphere, .radius = ball_radius})
        .set(scene::MeshRenderer{.mesh = playground_ref(playground_ball)});
    return ball;
}

void throw_ball(world::World& world, DVec3 eye, math::Quat view) {
    const Vec3 forward = view * Vec3{0.0f, 0.0f, -1.0f};
    add_ball(world, eye + math::to_f64(forward * 0.8f), forward * 18.0f).set(world::Name{"Throw"});
}

terrain::Terrain playground_terrain() {
    return terrain::Terrain{.shape = terrain::TerrainShape::Procedural,
                            .seed = 7,
                            .streaming = true,
                            .view_distance = 600.0f};
}

void add_playground_audio(world::World& world, const PlaygroundLayout& layout,
                          const asset::AssetDatabase* database) {
    const auto find = [&](std::string_view path) -> u64 {
        const asset::AssetInfo* info = database != nullptr ? database->find_path(path) : nullptr;
        return info != nullptr ? info->id : 0;
    };
    if (const u64 radio = find("sounds/world/radio.ogg"); radio != 0) {
        world.create("Radio")
            .set(world::Transform{.position = layout.platform + DVec3{-3.0, 0.2, 3.0},
                                  .scale = {0.6f, 0.4f, 0.4f}})
            .set(physics::RigidBody{.motion = physics::MotionType::Static})
            .set(physics::Collider{.shape = physics::ShapeType::Box})
            .set(scene::MeshRenderer{.mesh = playground_ref(playground_box)})
            .set(audio::AudioSource{.sound = radio,
                                    .volume = 0.8f,
                                    .loop = true,
                                    .min_distance = 1.5f,
                                    .max_distance = 40.0f});
    }
    if (const u64 wind = find("sounds/world/wind.ogg"); wind != 0) {
        world.create("Wind").set(audio::AudioSource{.sound = wind,
                                                    .bus = audio::AudioBus::Ambient,
                                                    .volume = 0.35f,
                                                    .loop = true,
                                                    .spatial = false});
    }
    add_playground_hum(world, layout, database);
}

world::Entity add_player(world::World& world, DVec3 position, f32 yaw) {
    const world::Entity player = create_figure(world, position, yaw);
    world::Entity body = world.create("Body");
    body.set(world::Transform{})
        .set(scene::MeshRenderer{.mesh = playground_ref(playground_figure)});
    body.set_parent(player);
    // Taschenlampe (R6.3), aus wie im Prefab; dort schaltet sie das Skript Taschenlampe.
    world::Entity lamp = world.create("Flashlight");
    lamp.set(world::Transform{})
        .set(Flashlight{})
        .set(scene::SpotLight{.color = {1.0f, 0.9f, 0.75f},
                              .intensity = 60.0f,
                              .range = 18.0f,
                              .inner_angle = 0.22f,
                              .outer_angle = 0.42f,
                              .active = false,
                              .cast_shadows = true,
                              .shadow_priority = true});
    lamp.set_parent(player);
    return player;
}

PlaygroundLayout build_playground(world::World& world, DVec3 origin, jobs::JobSystem& jobs) {
    PlaygroundLayout layout;
    world::Entity sky = add_playground_sky(world, static_cast<f32>(origin.y));
    const terrain::Terrain terrain = playground_terrain();
    layout.terrain = world.create("Terrain");
    layout.terrain.set(world::Transform{.position = origin - DVec3{0.0, terrain.ground, 0.0}})
        .set(terrain);
    (void)world::update_transforms(world);
    (void)terrain::update_terrains(world, jobs, {.observers = std::span{&origin, 1}, .wait = true});

    // Flachste Stelle für die Ebene: Höhen an den Ecken und in der Mitte der Grundfläche.
    const f64 top = origin.y + 200.0;
    const f64 hx = platform_half.x;
    const f64 hz = platform_half.z;
    f64 best_score = 1e30;
    DVec3 best = origin;
    for (i32 iz = -5; iz <= 5; ++iz) {
        for (i32 ix = -5; ix <= 5; ++ix) {
            const f64 cx = origin.x + ix * 8.0;
            const f64 cz = origin.z + iz * 8.0;
            f64 low = 1e30;
            f64 high = -1e30;
            bool complete = true;
            for (const f64 dx : {-hx, 0.0, hx}) {
                for (const f64 dz : {-hz, 0.0, hz}) {
                    const auto h = surface_height(layout.terrain, cx + dx, cz + dz, top);
                    if (!h) {
                        complete = false;
                        continue;
                    }
                    low = std::min(low, *h);
                    high = std::max(high, *h);
                }
            }
            if (!complete) {
                continue;
            }
            // Flach geht vor, nah an origin danach.
            const f64 score = (high - low) + 0.02 * std::sqrt((cx - origin.x) * (cx - origin.x) +
                                                              (cz - origin.z) * (cz - origin.z));
            if (score < best_score) {
                best_score = score;
                best = {cx, high + 0.2, cz};
            }
        }
    }
    layout.platform = best;
    // Morgennebel in den Senken unter der Ebene.
    scene::Atmosphere atmosphere = *sky.get<scene::Atmosphere>();
    atmosphere.fog_height = static_cast<f32>(best.y - 4.0);
    sky.set(atmosphere);
    world.create("Platform")
        .set(world::Transform{.position = best - DVec3{0.0, platform_half.y, 0.0}})
        .set(physics::RigidBody{.motion = physics::MotionType::Static, .friction = 0.8f})
        .set(physics::Collider{.shape = physics::ShapeType::Box, .half_extents = platform_half})
        .set(scene::MeshRenderer{.mesh = playground_ref(playground_platform)});
    world.create("Ramp")
        .set(world::Transform{.position = best + DVec3{-8.0, 0.0, 0.0}})
        .set(physics::RigidBody{.motion = physics::MotionType::Static})
        .set(physics::Collider{
            .shape = physics::ShapeType::Mesh, .model = playground_id, .mesh = playground_ramp})
        .set(scene::MeshRenderer{.mesh = playground_ref(playground_ramp)});
    world::Entity stack = world.create("Stack");
    stack.set(world::Transform{.position = best + DVec3{2.0, 0.0, -2.0}});
    for (i32 tower = 0; tower < 4; ++tower) {
        const i32 row = tower / 2;
        for (i32 level = 0; level < 5; ++level) {
            const DVec3 place{static_cast<f64>(tower % 2) * 1.05,
                              0.5 + static_cast<f64>(level) * 1.0, static_cast<f64>(row) * 1.05};
            add_box(world, best + DVec3{2.0, 0.0, -2.0} + place,
                    std::format("Crate {}", tower * 5 + level + 1));
        }
    }
    // Ein schiefer Turm daneben fällt von selbst um, sobald die Physik läuft.
    for (i32 level = 0; level < 6; ++level) {
        add_box(world,
                best + DVec3{6.0 + static_cast<f64>(level) * 0.22,
                             0.5 + static_cast<f64>(level) * 1.0, -2.0},
                std::format("Leaning tower {}", level + 1));
    }
    for (i32 i = 0; i < 3; ++i) {
        world::Entity ball =
            add_ball(world, best + DVec3{-8.5 + static_cast<f64>(i) * 0.8, 2.0, -2.5}, {});
        ball.set(world::Name{std::format("Ball {}", i + 1)});
    }

    // Vor der Ebene im Gelände: Startpunkt der Figur und lose Kisten.
    const f64 front = best.z + hz + 4.0;
    layout.spawn = {best.x, surface_height(layout.terrain, best.x, front, top).value_or(best.y),
                    front};
    const f64 lantern_x = best.x + 2.5;
    const f64 lantern_z = front - 1.5;
    layout.lantern = {lantern_x,
                      surface_height(layout.terrain, lantern_x, lantern_z, top).value_or(best.y),
                      lantern_z};
    for (i32 i = 0; i < 4; ++i) {
        const f64 x = best.x - 4.5 + static_cast<f64>(i) * 3.0;
        const f64 z = front + 4.0;
        const f64 y = surface_height(layout.terrain, x, z, top).value_or(best.y);
        layout.loose_boxes.push_back(
            add_box(world, {x, y + 0.55, z}, std::format("Loose crate {}", i + 1)));
    }
    // Wiese und Wald (R6.5): Gras überall, Bäume und Büsche erst außerhalb einer Lichtung um den
    // Startpunkt, damit die Spur der Figur frei bleibt.
    const DVec3 terrain_position = layout.terrain.get<world::Transform>()->position;
    const DVec3 clearing = layout.spawn - terrain_position;
    layout.terrain.set(terrain::Vegetation{.clearing = {clearing.x, 0.0, clearing.z},
                                           .clearing_radius = playground_clearing});
    return layout;
}

PlaygroundInfo load_playground(GameWorld& game, DVec3 origin, u32 extra_bodies) {
    world::World& world = game.world();
    const asset::AssetDatabase* database = game.database();
    PlaygroundInfo info{.spawn = origin};
    const asset::AssetInfo* scene =
        database != nullptr ? database->find_path("scenes/playground.json") : nullptr;
    bool loaded = false;
    if (scene != nullptr) {
        loaded = true;
        if (auto result = scene::load_scene_file(world, scene->file, game.prefabs().lookup())) {
            log::info("Playground from {} ({} entries)", scene->path, *result);
            info.from_scene = true;
            move_everything(world, origin);
        } else {
            log::error("Playground: {}", result.error());
        }
    }
    if (!loaded) {
        const PlaygroundLayout layout = build_playground(world, origin, game.jobs());
        (void)game.spawn_figure(layout.spawn);
        (void)game.spawn_prefab("prefabs/lantern.prefab", layout.lantern);
        add_playground_audio(world, layout, database);
        info.spawn = layout.spawn;
    }
    (void)world::update_transforms(world);
    if (const world::Entity player = find_player(world)) {
        info.spawn = player.get<world::WorldTransform>()->position();
    }
    if (extra_bodies > 0) {
        rain_bodies(world, info.spawn + DVec3{0.0, 2.0, 14.0}, extra_bodies);
    }
    return info;
}

} // namespace app
