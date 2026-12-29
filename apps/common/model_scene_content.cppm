module;

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <limits>
#include <optional>
#include <string>
#include <utility>

// Inhalt der Standardszene (seit R6.1 aus model_scene.cppm): erzeugtes Modell mit Boden, Kugel,
// Säule, Leuchtkugel und Materialien, Aufbau der Welt mit Kugelraster, Säulen, Laternen und
// Lichtern, Sonne und Debug-Zeichnen. Nur ids sind exportiert; den Rest nutzt ModelScene.
export module app.model_scene:content;

import ngine.core;
import ngine.asset;
import ngine.game;
import ngine.math;
import ngine.render;
import ngine.voxel;
import ngine.world;
import ngine.terrain;
import ngine.scene;
import app.playground;

namespace app {

using namespace ngine;
using namespace ngine::game;
using math::DVec3;
using math::Vec3;

// Kennung des erzeugten Modells der Standardszene.
export constexpr asset::AssetId default_scene_id = asset::generated_id("app.model_scene.default");
// Kennung des Bodens unter einem Modell aus --model.
export constexpr asset::AssetId model_ground_id = asset::generated_id("app.model_scene.ground");

constexpr u32 grid_size = 7;
constexpr f32 grid_spacing = 2.5f;
constexpr u32 light_count = 8;
// Richtung zur Sonne: links vorn und hoch, Schatten fallen nach rechts hinten.
constexpr Vec3 to_sun{-0.55f, 0.65f, 0.5f};

// Farbe auf dem Farbkreis (Sättigung und Helligkeit voll).
Vec3 hue(f32 h) {
    const auto channel = [&](f32 offset) {
        const f32 k = std::fmod(h * 6.0f + offset, 6.0f);
        return 1.0f - std::max(0.0f, std::min({k, 4.0f - k, 1.0f}));
    };
    return {channel(5.0f), channel(3.0f), channel(1.0f)};
}

math::Quat shine_along(Vec3 direction) {
    const Vec3 d = math::normalize(direction);
    const Vec3 up = std::abs(d.y) > 0.99f ? Vec3{0.0f, 0.0f, -1.0f} : Vec3{0.0f, 1.0f, 0.0f};
    return math::look_rotation(d, up);
}

// Hülle aller MeshRenderer in Weltkoordinaten (relativ zu origin, damit 32 Bit reichen).
std::optional<std::pair<Vec3, Vec3>> world_bounds(world::World& world, render::Renderer& renderer,
                                                  DVec3 origin) {
    constexpr f32 big = std::numeric_limits<f32>::max();
    Vec3 low{big, big, big};
    Vec3 high{-big, -big, -big};
    bool any = false;
    world.each<const world::WorldTransform, const scene::MeshRenderer>(
        [&](const world::WorldTransform& transform, const scene::MeshRenderer& component) {
            const render::GpuMesh* mesh = renderer.find_mesh(component.mesh);
            if (mesh == nullptr || mesh->submeshes.empty()) {
                return;
            }
            for (u32 corner = 0; corner < 8; ++corner) {
                const Vec3 local{(corner & 1) != 0 ? mesh->bounds_max.x : mesh->bounds_min.x,
                                 (corner & 2) != 0 ? mesh->bounds_max.y : mesh->bounds_min.y,
                                 (corner & 4) != 0 ? mesh->bounds_max.z : mesh->bounds_min.z};
                const Vec3 p =
                    math::to_f32(transform.value.transform_point(math::to_f64(local)) - origin);
                low = math::min(low, p);
                high = math::max(high, p);
                any = true;
            }
        });
    if (!any) {
        return std::nullopt;
    }
    return std::make_pair(low, high);
}

// Meshes der Standardszene im erzeugten Modell (Index in Model::meshes).
enum DefaultMesh : u32 { ground_mesh, sphere_mesh, pillar_mesh, bulb_mesh };
// Materialien: Boden, Stein, acht leuchtende, danach die Kugeln Zeile für Zeile.
enum DefaultMaterial : u32 { ground_material, stone_material, first_glow_material };
constexpr u32 first_sphere_material = first_glow_material + light_count;

// Mesh mit einem Teilnetz für ein erzeugtes Modell.
asset::Mesh single_mesh(std::string name, asset::Primitive primitive,
                        std::optional<u32> material = std::nullopt) {
    primitive.material = material;
    asset::Mesh mesh{.name = std::move(name), .primitives = {}};
    mesh.primitives.push_back(std::move(primitive));
    return mesh;
}

// Material nach glTF; die Standardwerte von asset::Material (metallisch) passen hier nicht.
asset::Material material(std::string name, math::Vec4 color, f32 roughness, f32 metallic = 0.0f,
                         Vec3 emissive = {0.0f, 0.0f, 0.0f}) {
    asset::Material result;
    result.name = std::move(name);
    result.base_color = color;
    result.metallic = metallic;
    result.roughness = roughness;
    result.emissive = emissive;
    return result;
}

asset::AssetRef default_ref(u32 index) {
    return {.asset = default_scene_id, .index = index};
}

asset::Material ground() {
    return material("Ground", {0.5f, 0.5f, 0.48f, 1.0f}, 0.9f);
}

// Boden unter einem Modell aus --model: flacher Quader mit Oberseite bei 0.
asset::Model ground_model(f32 half_size) {
    asset::Model model;
    model.materials.push_back(ground());
    model.meshes.push_back(single_mesh("Ground", asset::make_box({half_size, 0.1f, half_size}), 0));
    return model;
}

// Erzeugtes Modell der Standardszene: Boden, Kugel, Säule, Leuchtkugel und alle Materialien.
asset::Model default_model() {
    asset::Model model;
    model.meshes.push_back(
        single_mesh("Ground", asset::make_box({60.0f, 0.1f, 60.0f}), ground_material));
    model.meshes.push_back(single_mesh("Ball", asset::make_sphere(1.0f, 64, 32)));
    model.meshes.push_back(
        single_mesh("Pillar", asset::make_box({0.5f, 3.0f, 0.5f}), stone_material));
    model.meshes.push_back(single_mesh("Glowing ball", asset::make_sphere(0.12f, 16, 8)));
    model.materials.push_back(ground());
    model.materials.push_back(material("Stone", {0.75f, 0.72f, 0.66f, 1.0f}, 0.7f));
    for (u32 i = 0; i < light_count; ++i) {
        const Vec3 color = hue(static_cast<f32>(i) / static_cast<f32>(light_count));
        model.materials.push_back(material(std::format("Lights {}", i), {0.0f, 0.0f, 0.0f, 1.0f},
                                           1.0f, 0.0f, color * 4.0f));
    }
    for (u32 row = 0; row < grid_size; ++row) {
        for (u32 column = 0; column < grid_size; ++column) {
            const f32 metallic = static_cast<f32>(row) / static_cast<f32>(grid_size - 1);
            const f32 roughness =
                std::max(static_cast<f32>(column) / static_cast<f32>(grid_size - 1), 0.05f);
            model.materials.push_back(material(std::format("Ball {} {}", row, column),
                                               {0.9f, 0.45f, 0.2f, 1.0f}, roughness, metallic));
        }
    }
    return model;
}

void add_sun(world::World& world) {
    world.create("Sun")
        .set(world::Transform{.rotation = shine_along(-to_sun)})
        .set(scene::DirectionalLight{.color = {1.0f, 0.95f, 0.88f}, .intensity = 3.0f});
}

// 7 × 7 Kugeln: Roughness wächst nach rechts, Metallic nach oben.
void build_spheres(world::World& world, DVec3 origin) {
    world::Entity root = world.create("Ball grid");
    root.set(world::Transform{.position = origin});
    const f32 half = static_cast<f32>(grid_size - 1) * grid_spacing * 0.5f;
    for (u32 row = 0; row < grid_size; ++row) {
        for (u32 column = 0; column < grid_size; ++column) {
            world::Entity entity = world.create(std::format("Ball {} {}", row, column));
            entity
                .set(
                    world::Transform{.position = {static_cast<f64>(column) * grid_spacing - half,
                                                  static_cast<f64>(row) * grid_spacing + 1.2, 0.0}})
                .set(scene::MeshRenderer{
                    .mesh = default_ref(sphere_mesh),
                    .material = default_ref(first_sphere_material + row * grid_size + column)});
            entity.set_parent(root);
        }
    }
}

// Vier Laternen als Instanzen von prefabs/lantern.prefab (WORLD-04) an den Ecken des Rasters;
// die letzte leuchtet zur Probe der Überschreibungen kalt.
void add_lanterns(world::World& world, DVec3 origin, asset::AssetId id, PrefabLibrary& prefabs) {
    const scene::Prefab* prefab = id != 0 ? prefabs.get(id) : nullptr;
    if (prefab == nullptr) {
        return;
    }
    constexpr DVec3 places[] = {
        {-10.0, 0.0, 6.0}, {10.0, 0.0, 6.0}, {-10.0, 0.0, -6.0}, {10.0, 0.0, -6.0}};
    for (u32 i = 0; i < 4; ++i) {
        auto lantern = scene::instantiate(world, *prefab, id);
        if (!lantern) {
            log::warn("Lantern: {}", lantern.error());
            return;
        }
        world::Transform transform = *lantern->get<world::Transform>();
        transform.position = origin + places[i];
        lantern->set(transform);
        lantern->set(world::Name{std::format("Lantern {}", i + 1)});
        if (i == 3) {
            for (const auto& [node, entity] : scene::instance_nodes(world, lantern->id())) {
                world::Entity member = world.entity(entity);
                if (const auto* light = member.get<scene::PointLight>()) {
                    scene::PointLight cold = *light;
                    cold.color = {0.45f, 0.65f, 1.0f};
                    member.set(cold);
                }
            }
        }
    }
}

// Grenzen der Chunks mit Netz, nach Stufe gefärbt: fein gelb, dann orange, rot, violett, blau,
// türkis. Zeigt, wo das Terrain gröber wird.
void draw_chunk_bounds(world::World& world, render::DebugDraw& debug) {
    constexpr std::array<Vec3, 6> colors{{{0.95f, 0.85f, 0.2f},
                                          {0.95f, 0.55f, 0.15f},
                                          {0.9f, 0.2f, 0.15f},
                                          {0.7f, 0.2f, 0.8f},
                                          {0.25f, 0.4f, 0.95f},
                                          {0.2f, 0.85f, 0.85f}}};
    world.each<const world::WorldTransform, const terrain::TerrainState>(
        [&](const world::WorldTransform& transform, const terrain::TerrainState& terrain) {
            for (const auto& [coord, mesh] : terrain.data->meshes) {
                const DVec3 corner = transform.position() + voxel::chunk_position(coord);
                const f64 size = voxel::chunk_size * static_cast<f64>(1u << coord.level);
                debug.aabb(corner, corner + DVec3{size, size, size},
                           colors[std::min<usize>(coord.level, colors.size() - 1)]);
            }
        });
}

// Hüllquader aller Meshes, Lichter als Kugeln, Spotlichter mit Linie, Chunks des Terrains,
// Achsenkreuz im Ursprung.
void draw_scene_debug(world::World& world, render::Renderer& renderer, DVec3 origin) {
    render::DebugDraw& debug = renderer.debug();
    world.each<const world::WorldTransform, const scene::MeshRenderer>(
        [&](const world::WorldTransform& transform, const scene::MeshRenderer& component) {
            if (const render::GpuMesh* mesh = renderer.find_mesh(component.mesh)) {
                debug.box(transform.value, mesh->bounds_min, mesh->bounds_max, {0.9f, 0.8f, 0.2f});
            }
        });
    world.each<const world::WorldTransform, const scene::PointLight>(
        [&](const world::WorldTransform& transform, const scene::PointLight& light) {
            debug.sphere(transform.position(), 0.35f, light.color, 16);
        });
    world.each<const world::WorldTransform, const scene::SpotLight>(
        [&](const world::WorldTransform& transform, const scene::SpotLight& light) {
            const Vec3 direction = -math::normalize(transform.value.linear[2]);
            debug.sphere(transform.position(), 0.35f, light.color, 16);
            debug.line(transform.position(),
                       transform.position() + math::to_f64(direction * light.range), light.color);
        });
    draw_chunk_bounds(world, debug);
    debug.axes(math::Affine::from(origin, math::quat_identity(), {1.0f, 1.0f, 1.0f}), 2.0f);
}

// Kennungen der Assets aus dem Asset-Ordner, die die Standardszene nutzt; 0, wenn sie fehlen.
struct DefaultSceneAssets {
    asset::AssetId ground = 0;
    asset::AssetId pillar = 0;
    asset::AssetId lantern = 0;
};

// Standardszene: Kugelraster auf dem Boden, Säulen bis in 60 m Entfernung, vier Laternen, acht
// kreisende Punktlichter mit leuchtenden Kugeln und ein Spotlicht.
void build_default_world(world::World& world, DVec3 origin, const DefaultSceneAssets& assets,
                         PrefabLibrary& prefabs) {
    // Boden und Säulen aus dem Asset-Ordner (R2.5), sonst erzeugt wie bis R2.4.
    if (const asset::AssetId ground = assets.ground; ground != 0) {
        world.create("Ground")
            .set(world::Transform{.position = origin})
            .set(scene::MeshRenderer{.mesh = {.asset = ground, .index = 0}});
    } else {
        world.create("Ground")
            .set(world::Transform{.position = origin + DVec3{0.0, -0.1, 0.0}})
            .set(scene::MeshRenderer{.mesh = default_ref(ground_mesh)});
    }
    build_spheres(world, origin);

    const asset::AssetId pillar = assets.pillar;
    for (u32 i = 0; i < 16; ++i) {
        const f64 side = (i % 2 == 0) ? -12.0 : 12.0;
        const f64 z = -4.0 - static_cast<f64>(i / 2) * 7.0;
        world.create(std::format("Pillar {}", i))
            .set(world::Transform{.position = origin + DVec3{side, 3.0, z}})
            .set(scene::MeshRenderer{.mesh = pillar != 0
                                                 ? asset::AssetRef{.asset = pillar, .index = 0}
                                                 : default_ref(pillar_mesh)});
    }
    add_lanterns(world, origin, assets.lantern, prefabs);

    for (u32 i = 0; i < light_count; ++i) {
        const Vec3 color = hue(static_cast<f32>(i) / static_cast<f32>(light_count));
        // Punktlichter kreisen vor dem Kugelraster, jedes auf eigener Höhe.
        const Orbit orbit{.center = origin + DVec3{0.0, 0.8, 5.0},
                          .radius_x = 7.0f,
                          .radius_z = 4.0f,
                          .bob = 1.6f,
                          .speed = 0.4f,
                          .bob_speed = 0.9f,
                          .phase = static_cast<f32>(i) / static_cast<f32>(light_count) * 2.0f *
                                   math::pi};
        world.create(std::format("Light {}", i))
            .set(world::Transform{.position = orbit_position(orbit)})
            .set(orbit)
            .set(world::Interpolated{})
            .set(scene::PointLight{
                .color = color, .intensity = 10.0f, .range = 9.0f, .cast_shadows = true})
            .set(scene::MeshRenderer{.mesh = default_ref(bulb_mesh),
                                     .material = default_ref(first_glow_material + i),
                                     .cast_shadows = false});
    }
    world.create("Spot")
        .set(world::Transform{.position = origin + DVec3{0.0, 9.0, 9.0},
                              .rotation = shine_along({0.0f, -1.0f, -0.35f})})
        .set(scene::SpotLight{.color = {1.0f, 0.85f, 0.6f},
                              .intensity = 200.0f,
                              .range = 25.0f,
                              .inner_angle = 0.15f,
                              .outer_angle = 0.35f,
                              .cast_shadows = true});
}

// Feld aus count Punktlichtern ohne Netz um base (R6.3, --lights): ein Raster mit 3 m Abstand,
// 1,5 m über base, jedes mit eigener Farbe und 5 m Reichweite. Zum Messen des Clustered Shading.
export void add_light_field(world::World& world, DVec3 base, u32 count) {
    const auto columns =
        static_cast<u32>(std::ceil(std::sqrt(static_cast<f64>(std::max(count, 1u)))));
    for (u32 i = 0; i < count; ++i) {
        const f64 x = (static_cast<f64>(i % columns) - static_cast<f64>(columns) * 0.5) * 3.0;
        const f64 z = -2.0 - static_cast<f64>(i / columns) * 3.0;
        world.create(std::format("Light field {}", i + 1))
            .set(world::Transform{.position = base + DVec3{x, 1.5, z}})
            .set(scene::PointLight{
                .color = hue(static_cast<f32>(i % 13) / 13.0f), .intensity = 6.0f, .range = 5.0f});
    }
}

} // namespace app
