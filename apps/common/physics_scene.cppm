module;

#include <algorithm>
#include <cmath>
#include <format>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

// Physik in Sandbox und Editor (R4.2): Formen aus Modellen für die Physik-Welt, Kollisionsformen
// als Debug-Linien und der Spielplatz der Sandbox (Rampe, Kistenstapel, Würfe, Regen aus vielen
// Körpern). Der Spielplatz entsteht ohne GPU, damit --headless dieselbe Welt rechnet. Seit R4.3
// steht er auf dem endlosen Terrain mit einer Spielfigur; F3 zeigt auch die Formen der Chunks und
// die Kapsel der Figur.
export module app.physics;

import ngine.core;
import ngine.asset;
import ngine.audio;
import ngine.jobs;
import ngine.math;
import ngine.physics;
import ngine.render;
import ngine.world;
import ngine.terrain;
import ngine.scene;
import app.player;

namespace app {

using namespace ngine;
using math::DVec3;
using math::Vec3;

// Dreiecke der Meshes von Modellen für ConvexHull und Mesh: erzeugte Modelle direkt, Modelle aus
// dem Asset-Ordner gekocht aus dem Cache oder aus der glTF-Quelle. Gelesen wird beim ersten Bedarf
// im Hauptthread und danach gemerkt; die Physik baut daraus ihre Formen einmal pro Skalierung.
export class ModelShapes {
public:
    ModelShapes() = default;
    // database und cache dürfen fehlen und müssen sonst die Formen überleben.
    ModelShapes(const asset::AssetDatabase* database, const asset::AssetCache* cache)
        : database_{database}, cache_{cache} {}

    // Erzeugtes Modell (z. B. der Spielplatz) unter seiner Kennung.
    void add(asset::AssetId id, asset::Model model) {
        models_[id] = std::move(model);
        meshes_.clear();
    }

    // Quelle für physics::PhysicsWorld::set_shape_source(); diese Formen müssen sie überleben.
    [[nodiscard]] physics::ShapeSource source() {
        return [this](u64 model, u32 mesh) { return find(model, mesh); };
    }

    [[nodiscard]] const physics::TriangleMesh* find_mesh(u64 model, u32 mesh) {
        const auto key = std::pair{model, mesh};
        if (const auto found = meshes_.find(key); found != meshes_.end()) {
            return found->second ? &*found->second : nullptr;
        }
        const asset::Model* source = load(model);
        std::optional<physics::TriangleMesh> result;
        if (source != nullptr && mesh < source->meshes.size()) {
            physics::TriangleMesh triangles;
            for (const asset::Primitive& primitive : source->meshes[mesh].primitives) {
                const auto base = static_cast<u32>(triangles.positions.size());
                for (const asset::Vertex& vertex : primitive.vertices) {
                    triangles.positions.push_back(vertex.position);
                }
                for (const u32 index : primitive.indices) {
                    triangles.indices.push_back(base + index);
                }
            }
            result = std::move(triangles);
        }
        const auto& stored = meshes_.emplace(key, std::move(result)).first->second;
        return stored ? &*stored : nullptr;
    }

private:
    std::optional<physics::TriangleMesh> find(u64 model, u32 mesh) {
        const physics::TriangleMesh* triangles = find_mesh(model, mesh);
        if (triangles == nullptr) {
            return std::nullopt;
        }
        return *triangles;
    }

    const asset::Model* load(asset::AssetId id) {
        if (const auto found = models_.find(id); found != models_.end()) {
            return &found->second;
        }
        if (failed_.contains(id) || database_ == nullptr) {
            return nullptr;
        }
        const asset::AssetInfo* info = database_->find(id);
        if (info == nullptr || info->type != asset::AssetType::Model) {
            failed_[id] = true;
            return nullptr;
        }
        if (cache_ != nullptr && cache_->enabled()) {
            if (auto cooked = cache_->load_model(id); cooked && *cooked) {
                return &(models_[id] = std::move((*cooked)->model));
            }
        }
        auto model = asset::load_gltf(info->file);
        if (!model) {
            log::warn("Physics: cannot read model {}: {}", info->path, model.error());
            failed_[id] = true;
            return nullptr;
        }
        return &(models_[id] = *std::move(model));
    }

    const asset::AssetDatabase* database_ = nullptr;
    const asset::AssetCache* cache_ = nullptr;
    std::map<asset::AssetId, asset::Model> models_;
    std::map<asset::AssetId, bool> failed_;
    std::map<std::pair<u64, u32>, std::optional<physics::TriangleMesh>> meshes_;
};

// Kollisionsformen als Linien: grün wach, blau schlafend, grau unbewegt, gelb Auslöser. physics
// darf fehlen (Editor außerhalb des Spielens), dann sind alle Formen grau bzw. gelb.
export void draw_colliders(world::World& world, const physics::PhysicsWorld* physics,
                           ModelShapes* shapes, render::DebugDraw& debug) {
    constexpr Vec3 awake{0.2f, 0.9f, 0.3f};
    constexpr Vec3 sleeping{0.3f, 0.5f, 1.0f};
    constexpr Vec3 still{0.6f, 0.6f, 0.6f};
    constexpr Vec3 trigger{1.0f, 0.85f, 0.2f};
    world.each<const world::WorldTransform, const physics::RigidBody, const physics::Collider>(
        [&](world::Entity entity, const world::WorldTransform& transform,
            const physics::RigidBody& body, const physics::Collider& collider) {
            Vec3 color = still;
            if (collider.sensor || body.layer == physics::PhysicsLayer::Sensor) {
                color = trigger;
            } else if (body.motion != physics::MotionType::Static) {
                color = physics != nullptr && !physics->is_active(entity.id()) ? sleeping : awake;
            }
            const math::Decomposed pose = math::decompose(transform.value);
            const math::Affine frame =
                math::Affine::from(pose.translation, pose.rotation, {1.0f, 1.0f, 1.0f});
            const Vec3 scale{std::abs(pose.scale.x), std::abs(pose.scale.y),
                             std::abs(pose.scale.z)};
            const Vec3 offset{collider.offset.x * pose.scale.x, collider.offset.y * pose.scale.y,
                              collider.offset.z * pose.scale.z};
            const DVec3 center = frame.transform_point(math::to_f64(offset));
            switch (collider.shape) {
            case physics::ShapeType::Box: {
                const Vec3 half{collider.half_extents.x * scale.x,
                                collider.half_extents.y * scale.y,
                                collider.half_extents.z * scale.z};
                debug.box(frame, offset - half, offset + half, color);
                break;
            }
            case physics::ShapeType::Sphere:
                debug.sphere(center, collider.radius * std::max({scale.x, scale.y, scale.z}), color,
                             16);
                break;
            case physics::ShapeType::Capsule: {
                const f32 radius = collider.radius * std::max(scale.x, scale.z);
                const f32 half = collider.half_height * scale.y;
                const Vec3 up = frame.transform_direction({0.0f, half, 0.0f});
                debug.sphere(center + math::to_f64(up), radius, color, 16);
                debug.sphere(center - math::to_f64(up), radius, color, 16);
                for (const Vec3 side : {Vec3{1.0f, 0.0f, 0.0f}, Vec3{-1.0f, 0.0f, 0.0f},
                                        Vec3{0.0f, 0.0f, 1.0f}, Vec3{0.0f, 0.0f, -1.0f}}) {
                    const DVec3 rim = math::to_f64(frame.transform_direction(side * radius));
                    debug.line(center + math::to_f64(up) + rim, center - math::to_f64(up) + rim,
                               color);
                }
                break;
            }
            case physics::ShapeType::ConvexHull:
            case physics::ShapeType::Mesh: {
                const physics::TriangleMesh* mesh =
                    shapes != nullptr ? shapes->find_mesh(collider.model, collider.mesh) : nullptr;
                if (mesh == nullptr) {
                    debug.sphere(center, 0.25f, color, 8);
                    break;
                }
                // Große Netze nur mit ihren ersten Dreiecken, damit die Linien bezahlbar bleiben.
                const usize count = std::min<usize>(mesh->indices.size(), 3 * 4000);
                const auto point = [&](u32 index) {
                    const Vec3 p = mesh->positions[index];
                    return frame.transform_point(math::to_f64(
                        Vec3{p.x * pose.scale.x, p.y * pose.scale.y, p.z * pose.scale.z} + offset));
                };
                if (collider.shape == physics::ShapeType::Mesh) {
                    for (usize i = 0; i + 2 < count; i += 3) {
                        const DVec3 a = point(mesh->indices[i]);
                        const DVec3 b = point(mesh->indices[i + 1]);
                        const DVec3 c = point(mesh->indices[i + 2]);
                        debug.line(a, b, color);
                        debug.line(b, c, color);
                        debug.line(c, a, color);
                    }
                } else {
                    // Hülle: Hüllquader der Punkte reicht als Anhalt.
                    Vec3 low = mesh->positions.empty() ? Vec3{} : mesh->positions.front();
                    Vec3 high = low;
                    for (const Vec3& p : mesh->positions) {
                        low = math::min(low, p);
                        high = math::max(high, p);
                    }
                    const Vec3 s = pose.scale;
                    const Vec3 a{low.x * s.x, low.y * s.y, low.z * s.z};
                    const Vec3 b{high.x * s.x, high.y * s.y, high.z * s.z};
                    debug.box(frame, math::min(a, b) + offset, math::max(a, b) + offset, color);
                }
                break;
            }
            }
        });
    // Spielfiguren (R4.3): Kapsel vom Fußpunkt aus, grün auf dem Boden, orange in der Luft.
    world.each<const world::WorldTransform, const physics::CharacterController>(
        [&](world::Entity entity, const world::WorldTransform& transform,
            const physics::CharacterController& controller) {
            const auto* motion = entity.get<physics::CharacterMotion>();
            const bool crouched = motion != nullptr && motion->crouched;
            const bool grounded =
                motion != nullptr && motion->ground == physics::GroundState::Ground;
            const Vec3 color = grounded ? awake : Vec3{1.0f, 0.55f, 0.15f};
            const f32 height = crouched ? controller.crouch_height : controller.height;
            const f32 radius = controller.radius;
            const DVec3 foot = transform.position();
            const DVec3 low = foot + DVec3{0.0, radius, 0.0};
            const DVec3 high = foot + DVec3{0.0, std::max(height - radius, radius), 0.0};
            debug.sphere(low, radius, color, 16);
            debug.sphere(high, radius, color, 16);
            for (const DVec3 side : {DVec3{1.0, 0.0, 0.0}, DVec3{-1.0, 0.0, 0.0},
                                     DVec3{0.0, 0.0, 1.0}, DVec3{0.0, 0.0, -1.0}}) {
                const DVec3 rim = side * static_cast<f64>(radius);
                debug.line(low + rim, high + rim, color);
            }
        });
    // Formen der Chunks des Terrains (R4.3) als Hüllquader: grau fertig, gelb im Bau.
    if (physics != nullptr) {
        for (const physics::TerrainChunkShape& chunk : physics->terrain_shapes()) {
            const math::Affine frame =
                math::Affine::from(chunk.corner, math::quat_identity(), {1.0f, 1.0f, 1.0f});
            debug.box(frame, {0.0f, 0.0f, 0.0f}, {chunk.size, chunk.size, chunk.size},
                      chunk.rebuilding ? trigger : still);
        }
    }
}

// Kennung des erzeugten Modells des Spielplatzes.
export constexpr asset::AssetId playground_id = asset::generated_id("app.physics.playground");

// Meshes und Materialien im Modell des Spielplatzes.
export enum PlaygroundMesh : u32 {
    playground_ground,
    playground_box,
    playground_ball,
    playground_ramp,
    playground_platform,
    playground_figure
};
enum PlaygroundMaterial : u32 {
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

// Erzeugtes Modell des Spielplatzes: Boden, Kiste, Kugel, Rampe.
export asset::Model playground_model() {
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

export asset::AssetRef playground_ref(PlaygroundMesh mesh) {
    return {.asset = playground_id, .index = mesh};
}

// Eine Kiste zu 1 m an position.
export world::Entity add_box(world::World& world, DVec3 position, std::string name = {}) {
    world::Entity box = name.empty() ? world.create() : world.create(name);
    box.set(world::Transform{.position = position})
        .set(physics::RigidBody{.mass = 20.0f})
        .set(physics::Collider{.shape = physics::ShapeType::Box})
        .set(scene::MeshRenderer{.mesh = playground_ref(playground_box)});
    return box;
}

// Eine Kugel, die mit velocity losfliegt.
export world::Entity add_ball(world::World& world, DVec3 position, Vec3 velocity) {
    world::Entity ball = world.create();
    ball.set(world::Transform{.position = position})
        .set(physics::RigidBody{.mass = 5.0f, .restitution = 0.3f, .linear_velocity = velocity})
        .set(physics::Collider{.shape = physics::ShapeType::Sphere, .radius = ball_radius})
        .set(scene::MeshRenderer{.mesh = playground_ref(playground_ball)});
    return ball;
}

// Terrain des Spielplatzes (R4.3): endlos mit festem Startwert, Hügel, Felsen und Höhlen. Die
// Sichtweite ist kleiner als im Benchmark, damit der Start schnell bleibt.
export terrain::Terrain playground_terrain() {
    return terrain::Terrain{.shape = terrain::TerrainShape::Procedural,
                            .seed = 7,
                            .streaming = true,
                            .view_distance = 600.0f};
}

// Radius der Lichtung ohne Bäume um den Startpunkt der Figur (R6.5) in Metern.
export constexpr f32 playground_clearing = 55.0f;

// Lage der Dinge auf dem Spielplatz, wie build_playground() sie ausgerechnet hat.
export struct PlaygroundLayout {
    world::Entity terrain;
    // Mitte der Oberseite der Ebene mit den Türmen.
    DVec3 platform{0.0, 0.0, 0.0};
    // Fußpunkt der Spielfigur.
    DVec3 spawn{0.0, 0.0, 0.0};
    // Lose Kisten auf dem Terrain (zum Graben).
    std::vector<world::Entity> loose_boxes;
    // Fußpunkt einer Laterne neben dem Start (R4.4, Prefab prefabs/lantern.prefab).
    DVec3 lantern{0.0, 0.0, 0.0};
};

// Klänge des Spielplatzes (R4.5) aus dem Asset-Ordner: ein Radio auf der Ebene als geortete
// Quelle in Schleife (Strom, weil länger als fünf Sekunden) und leiser Wind ohne Ortung auf dem Bus
// Atmosphäre. Ohne Datenbank oder ohne die Klänge entsteht nichts.
export void add_playground_audio(world::World& world, const PlaygroundLayout& layout,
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
}

// Spielfigur aus Code: Kapsel mit CharacterController, PlayerInput und TerrainObserver, Körper und
// Taschenlampe als Kinder. Dasselbe steht im Prefab prefabs/player.prefab, das Szenen
// verwenden.
export world::Entity add_player(world::World& world, DVec3 position, f32 yaw = 0.0f) {
    world::Entity player = world.create("Player");
    player.set(world::Transform{.position = position})
        .set(physics::CharacterController{})
        .set(PlayerInput{.yaw = yaw})
        .set(terrain::TerrainObserver{})
        .set(world::Interpolated{});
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

// Spielfigur an position: aus dem Prefab, wenn es da ist (Szenen speichern dann die Instanz),
// sonst aus Code (add_player()).
export world::Entity spawn_player(world::World& world, DVec3 position, const scene::Prefab* prefab,
                                  u64 prefab_id) {
    if (prefab != nullptr) {
        if (auto player = scene::instantiate(world, *prefab, prefab_id)) {
            world::Transform transform = *player->get<world::Transform>();
            transform.position = position;
            player->set(transform);
            return *player;
        } else {
            log::warn("Player character: {}", player.error());
        }
    }
    return add_player(world, position);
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

// Spielplatz um origin (R4.2, seit R4.3 auf dem Terrain): Himmel mit Sonne und Mond (R6.4),
// endloses Terrain, eine Ebene am Hang mit einer Rampe als Dreiecksnetz, einem Stapel aus 20 Kisten
// (vier Türme zu fünf), einem schiefen Turm aus sechs Kisten und drei Kugeln oben auf der Rampe,
// dazu lose Kisten im Gelände, seit R6.5 Wind, Gras und Wald mit einer Lichtung um den Startpunkt.
// Ohne GPU; die Meshes kommen aus playground_model(). Die Ebene sucht
// sich die flachste Stelle in der Nähe von origin; dafür entstehen die Chunks um origin hier schon
// (bitgleich überall, ADR 0039). Die Spielfigur legt add_player() bzw. das Prefab an der Stelle
// spawn an.
export PlaygroundLayout build_playground(world::World& world, DVec3 origin, jobs::JobSystem& jobs) {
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
        for (i32 level = 0; level < 5; ++level) {
            const DVec3 place{static_cast<f64>(tower % 2) * 1.05,
                              0.5 + static_cast<f64>(level) * 1.0,
                              static_cast<f64>(tower / 2) * 1.05};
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

// Regen aus count Körpern (Kisten und Kugeln im Wechsel) in einem Raster über dem Boden, für die
// Messung mit vielen bewegten Körpern (--bodies).
export void rain_bodies(world::World& world, DVec3 origin, u32 count) {
    const auto side = static_cast<u32>(std::ceil(std::sqrt(static_cast<f64>(count) / 10.0)));
    for (u32 i = 0; i < count; ++i) {
        const u32 layer = i / (side * side);
        const u32 cell = i % (side * side);
        const DVec3 position = origin + DVec3{(static_cast<f64>(cell % side) - side * 0.5) * 1.6,
                                              6.0 + static_cast<f64>(layer) * 1.6,
                                              (static_cast<f64>(cell / side) - side * 0.5) * 1.6};
        if (i % 2 == 0) {
            (void)add_box(world, position);
        } else {
            (void)add_ball(world, position, {});
        }
    }
}

} // namespace app
