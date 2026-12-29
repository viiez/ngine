#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <span>
#include <string>

import ngine.core;
import ngine.jobs;
import ngine.math;
import ngine.reflect;
import ngine.voxel;
import ngine.world;
import ngine.terrain;
import ngine.scene;

// Vegetation am Terrain (R6.5, NAT-01, ADR 0060): Tabelle der Arten, Pflanzen je Chunk in
// update_terrains(), Graben und neue Tabellen.

using namespace ngine;

namespace {

reflect::TypeRegistry make_types() {
    reflect::TypeRegistry types;
    scene::register_types(types);
    return types;
}

// Kleines festes Terrain mit flachen Hügeln aus Gras (ohne Sand: Boden über sand_level).
terrain::Terrain hills() {
    return terrain::Terrain{.size_x = 3,
                            .size_y = 2,
                            .size_z = 3,
                            .shape = terrain::TerrainShape::Hills,
                            .seed = 21,
                            .ground = 10.0f,
                            .height = 3.0f,
                            .sand_level = 0.0f};
}

u32 plant_count(const terrain::TerrainData& data) {
    u32 count = 0;
    for (const auto& [coord, plants] : data.plants) {
        count += static_cast<u32>(plants.plants.size());
    }
    return count;
}

} // namespace

TEST_CASE("Vegetation table round-trips and matches the asset file", "[terrain]") {
    const terrain::VegetationTable& standard = terrain::standard_vegetation();
    REQUIRE(standard.kinds.size() == 3);
    CHECK(standard.kinds[0].name == "Bush");
    CHECK(standard.kinds[0].shape == terrain::PlantShape::Bush);
    CHECK(standard.kinds[0].trunk_radius == 0.0f);
    CHECK(standard.kinds[1].shape == terrain::PlantShape::Broadleaf);
    CHECK(standard.kinds[1].trunk_radius > 0.0f);
    CHECK(standard.kinds[2].shape == terrain::PlantShape::Conifer);
    CHECK(standard.grass.enabled);
    CHECK(standard.grass.materials == (1u << voxel::grass));

    const auto parsed = terrain::parse_vegetation(terrain::write_vegetation(standard));
    REQUIRE(parsed.has_value());
    CHECK(*parsed == standard);

    // Die Datei im Asset-Ordner ist die eingebaute Tabelle.
    const auto file =
        terrain::load_vegetation_file(NGINE_ASSET_SOURCE_DIR "/terrain/default.vegetation");
    REQUIRE(file.has_value());
    CHECK(*file == standard);

    // Regeln in Voxeln, Neigung als Kosinus.
    const std::vector<voxel::PlantRule> rules = terrain::plant_rules(standard);
    REQUIRE(rules.size() == standard.kinds.size());
    CHECK(rules[1].spacing == static_cast<f64>(standard.kinds[1].spacing) / voxel::voxel_size);
    CHECK(rules[1].materials == (u64{1} << voxel::grass));
    CHECK(std::abs(rules[1].min_normal_y - std::cos(28.0 * 3.14159265358979 / 180.0)) < 1e-4);
    CHECK(rules[0].max_level == 1);

    CHECK_FALSE(terrain::parse_vegetation("{}").has_value());
    CHECK_FALSE(terrain::parse_vegetation(R"({"format": "ngine.vegetation"})").has_value());
    const auto minimal = terrain::parse_vegetation(R"({"format": "ngine.vegetation", "version": 1,
                                    "kinds": [{"name": "Shrub", "shape": "Bush"}]})");
    REQUIRE(minimal.has_value());
    REQUIRE(minimal->kinds.size() == 1);
    CHECK(minimal->kinds[0].name == "Shrub");
    CHECK(minimal->grass == terrain::GrassDesc{});
}

TEST_CASE("update_terrains places plants only on terrains with vegetation", "[terrain]") {
    const auto types = make_types();
    world::World world{types};
    jobs::JobSystem jobs{{.worker_count = 2}};
    world::Entity terrain = world.create("Terrain").set(hills());
    terrain::update_terrains(world, jobs);
    const terrain::TerrainData& data = *terrain.get<terrain::TerrainState>()->data;
    CHECK(data.plants.empty());
    CHECK_FALSE(data.plant_source.has_value());

    terrain.set(terrain::Vegetation{});
    terrain::update_terrains(world, jobs);
    REQUIRE(data.plant_source.has_value());
    CHECK(data.plant_source->terrain_seed == 21);
    const u32 count = plant_count(data);
    CHECK(count > 20);
    CHECK(data.stats.plants == count);
    CHECK(data.stats.plant_chunks == data.plants.size());
    for (const auto& [coord, plants] : data.plants) {
        CHECK(data.meshes.contains(coord));
        CHECK(plants.version > 0);
        for (const voxel::Plant& plant : plants.plants) {
            CHECK(plant.kind < terrain::standard_vegetation().kinds.size());
            // Fußpunkt im Chunk.
            const f64 x0 = static_cast<f64>(voxel::chunk_origin(coord.x));
            CHECK(plant.x >= x0);
            CHECK(plant.x < x0 + voxel::chunk_voxels);
        }
    }

    // Gleiche Welt in einer zweiten Welt: dieselben Pflanzen (Server und Client).
    world::World other{types};
    world::Entity copy = other.create("Terrain").set(hills()).set(terrain::Vegetation{});
    terrain::update_terrains(other, jobs);
    const terrain::TerrainData& copied = *copy.get<terrain::TerrainState>()->data;
    REQUIRE(copied.plants.size() == data.plants.size());
    for (const auto& [coord, plants] : data.plants) {
        REQUIRE(copied.plants.contains(coord));
        CHECK(copied.plants.at(coord).plants == plants.plants);
    }

    // Abgeschaltet oder ohne Komponente: keine Pflanzen.
    terrain.set(terrain::Vegetation{.enabled = false});
    terrain::update_terrains(world, jobs);
    CHECK(plant_count(data) == 0);
    terrain.remove<terrain::Vegetation>();
    terrain::update_terrains(world, jobs);
    CHECK(data.plants.empty());
    CHECK_FALSE(data.plant_source.has_value());
}

TEST_CASE("Digging removes plants and a new table spreads them again", "[terrain]") {
    const auto types = make_types();
    world::World world{types};
    jobs::JobSystem jobs{{.worker_count = 2}};
    // Nur dichte Büsche, damit an jeder Stelle etwas wächst.
    terrain::VegetationTable table;
    table.kinds.push_back({.name = "Bush",
                           .shape = terrain::PlantShape::Bush,
                           .spacing = 1.0f,
                           .density = 1.0f,
                           .max_slope = 60.0f,
                           .cluster = 0.0f,
                           .height = 1.0f});
    world::Entity terrain = world.create("Terrain").set(hills()).set(terrain::Vegetation{});
    terrain::update_terrains(world, jobs, {.vegetation = &table});
    const terrain::TerrainData& data = *terrain.get<terrain::TerrainState>()->data;
    REQUIRE(data.plant_source.has_value());
    CHECK(data.plant_source->table == table);
    const u32 before = plant_count(data);
    REQUIRE(before > 200);

    // Pflanzen um den Mittelpunkt der Grube (Voxel des Terrains).
    const auto hit =
        terrain::raycast_terrain(terrain, {0.3, 100.0, 0.3}, {0.0f, -1.0f, 0.0f}, 200.0);
    REQUIRE(hit);
    const math::DVec3 center = terrain::terrain_voxels(terrain, *hit);
    const auto near_center = [&] {
        u32 count = 0;
        for (const auto& [coord, plants] : data.plants) {
            for (const voxel::Plant& plant : plants.plants) {
                const f64 dx = plant.x - center.x;
                const f64 dz = plant.z - center.z;
                count += dx * dx + dz * dz < 9.0 ? 1u : 0u;
            }
        }
        return count;
    };
    REQUIRE(near_center() > 0);
    (void)terrain::edit_terrain(
        terrain,
        {.mode = voxel::BrushMode::Remove, .center = math::to_f32(center), .radius = 6.0f});
    terrain::update_terrains(world, jobs, {.vegetation = &table});
    CHECK(near_center() == 0);
    CHECK(plant_count(data) < before);

    // Eine andere Tabelle verteilt alles neu.
    terrain::VegetationTable sparse = table;
    sparse.kinds[0].density = 0.2f;
    terrain::update_terrains(world, jobs, {.vegetation = &sparse});
    CHECK(data.plant_source->table == sparse);
    CHECK(plant_count(data) < before / 2);

    // Lichtung um den Treffer: dort wächst nichts mehr.
    const math::DVec3 local = *hit - terrain.get<world::Transform>()->position;
    terrain.set(terrain::Vegetation{.clearing = local, .clearing_radius = 8.0f});
    terrain::update_terrains(world, jobs, {.vegetation = &table});
    for (const auto& [coord, plants] : data.plants) {
        for (const voxel::Plant& plant : plants.plants) {
            const f64 dx = plant.x * voxel::voxel_size - local.x;
            const f64 dz = plant.z * voxel::voxel_size - local.z;
            CHECK(dx * dx + dz * dz >= 64.0);
        }
    }
}

TEST_CASE("Scenes store vegetation with the terrain", "[terrain]") {
    const auto types = make_types();
    world::World world{types};
    world.create("Terrain").set(hills()).set(terrain::Vegetation{.density = 0.5f,
                                                                 .seed = 3,
                                                                 .grass = false,
                                                                 .clearing = {4.0, 0.0, -2.0},
                                                                 .clearing_radius = 12.0f});
    const std::string text = scene::save_scene(world);
    world::World loaded{types};
    REQUIRE(scene::load_scene(loaded, text).has_value());
    u32 found = 0;
    loaded.each<const terrain::Vegetation>([&](const terrain::Vegetation& vegetation) {
        ++found;
        CHECK(vegetation.density == 0.5f);
        CHECK(vegetation.seed == 3);
        CHECK_FALSE(vegetation.grass);
        CHECK(vegetation.clearing.x == 4.0);
        CHECK(vegetation.clearing_radius == 12.0f);
    });
    CHECK(found == 1);
    const reflect::TypeInfo* info = types.find<terrain::Vegetation>();
    REQUIRE(info != nullptr);
    CHECK(info->replicated);
}
