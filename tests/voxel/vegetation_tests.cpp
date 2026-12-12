#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <ios>
#include <vector>

import ngine.core;
import ngine.jobs;
import ngine.voxel;

// Verteilung der Pflanzen (R6.5, NAT-01, ADR 0060): bitgleich, nach Material, Neigung, Lichtung
// und Samples des Chunks.

using namespace ngine;

namespace {

// Füllt die Chunks (0..1, 0..1, 0..1) der Stufe 0 mit einem Boden: fest unter height(x, z) (in
// Voxeln), Material nach material(x, z).
voxel::ChunkStore ground(const std::function<f64(i64, i64)>& height,
                         const std::function<voxel::Material(i64, i64)>& material) {
    voxel::ChunkStore store;
    for (i32 cz = 0; cz < 2; ++cz) {
        for (i32 cy = 0; cy < 2; ++cy) {
            for (i32 cx = 0; cx < 2; ++cx) {
                voxel::Chunk& chunk = store.get_or_create({cx, cy, cz, 0});
                for (u32 z = 0; z < 32; ++z) {
                    for (u32 y = 0; y < 32; ++y) {
                        for (u32 x = 0; x < 32; ++x) {
                            const i64 wx = voxel::chunk_origin(cx) + x;
                            const i64 wy = voxel::chunk_origin(cy) + y;
                            const i64 wz = voxel::chunk_origin(cz) + z;
                            const f64 d = height(wx, wz) - static_cast<f64>(wy);
                            chunk.set(x, y, z,
                                      {voxel::quantize(static_cast<f32>(d)),
                                       d > 0.0 ? material(wx, wz) : voxel::air});
                        }
                    }
                }
            }
        }
    }
    return store;
}

constexpr voxel::ChunkCoord origin_chunk{0, 0, 0, 0};

std::vector<voxel::ChunkCoord> block(i32 size_x, i32 size_y, i32 size_z) {
    std::vector<voxel::ChunkCoord> coords;
    for (i32 z = -size_z / 2; z < size_z - size_z / 2; ++z) {
        for (i32 y = 0; y < size_y; ++y) {
            for (i32 x = -size_x / 2; x < size_x - size_x / 2; ++x) {
                coords.push_back({x, y, z, 0});
            }
        }
    }
    return coords;
}

} // namespace

TEST_CASE("Plants on generated terrain have a fixed checksum on every platform", "[voxel]") {
    // Wie die Prüfsumme des Generators: Linux (Clang) und Windows (MSVC) prüfen dieselbe Zahl.
    // Ändert sich die Verteilung absichtlich, ändert sich die Zahl mit.
    const voxel::Generator generator{{.seed = 1234}};
    jobs::JobSystem jobs{{.worker_count = 2}};
    voxel::ChunkStore store;
    voxel::generate_chunks(jobs, store, block(4, 3, 4), generator);
    const std::vector<voxel::PlantRule> rules{
        {.spacing = 6.0,
         .density = 0.7,
         .materials = u64{1} << voxel::grass,
         .min_normal_y = 0.8,
         .cluster_scale = 120.0,
         .cluster = 0.8,
         .min_scale = 0.8,
         .max_scale = 1.3},
        {.spacing = 3.0,
         .density = 0.4,
         .materials = (u64{1} << voxel::grass) | (u64{1} << voxel::earth),
         .min_normal_y = 0.6}};
    const voxel::PlantDesc desc{.seed = 77, .rules = rules};
    std::vector<voxel::Plant> all;
    for (const voxel::ChunkCoord coord : block(3, 2, 3)) {
        const std::vector<voxel::Plant> plants = voxel::place_plants(store, coord, desc);
        CHECK(plants == voxel::place_plants(store, coord, desc));
        all.insert(all.end(), plants.begin(), plants.end());
    }
    REQUIRE(all.size() > 20);
    const u64 sum = voxel::checksum(all);
    UNSCOPED_INFO("Pruefsumme: " << std::hex << sum << std::dec << ", " << all.size()
                                 << " Pflanzen");
    CHECK(sum == 0xe9a9b5511c45ceb3ull);

    // Anderer Startwert, andere Pflanzen.
    const voxel::PlantDesc other{.seed = 78, .rules = rules};
    std::vector<voxel::Plant> different;
    for (const voxel::ChunkCoord coord : block(3, 2, 3)) {
        const std::vector<voxel::Plant> plants = voxel::place_plants(store, coord, other);
        different.insert(different.end(), plants.begin(), plants.end());
    }
    CHECK(voxel::checksum(different) != sum);
}

TEST_CASE("Plants stand on the surface of allowed materials", "[voxel]") {
    // Ebener Boden bei y = 10,25; links Gras, rechts Fels.
    const voxel::ChunkStore store =
        ground([](i64, i64) { return 10.25; },
               [](i64 x, i64) { return x < 16 ? voxel::grass : voxel::rock; });
    const std::vector<voxel::PlantRule> grass_only{
        {.spacing = 2.0, .density = 1.0, .materials = u64{1} << voxel::grass}};
    const std::vector<voxel::Plant> plants =
        voxel::place_plants(store, origin_chunk, {.seed = 5, .rules = grass_only});
    REQUIRE(plants.size() > 40);
    for (const voxel::Plant& plant : plants) {
        CHECK(plant.x < 16.5);
        CHECK(plant.x >= 0.0);
        CHECK(plant.z >= 0.0);
        CHECK(plant.z < 32.0);
        // Fußpunkt auf der Oberfläche (Quantisierung der Dichte: 1/32 Voxel).
        CHECK(std::abs(plant.y - 10.25) < 0.05);
        CHECK(plant.kind == 0);
        CHECK(plant.rank >= 0.0f);
        CHECK(plant.rank < 1.0f);
        CHECK(plant.yaw >= 0.0f);
        CHECK(plant.yaw < 6.2832f);
    }

    // Fels erlaubt: Pflanzen auf beiden Seiten.
    const std::vector<voxel::PlantRule> both{
        {.spacing = 2.0,
         .density = 1.0,
         .materials = (u64{1} << voxel::grass) | (u64{1} << voxel::rock)}};
    const std::vector<voxel::Plant> everywhere =
        voxel::place_plants(store, origin_chunk, {.seed = 5, .rules = both});
    CHECK(everywhere.size() > plants.size());
    CHECK(std::ranges::any_of(everywhere, [](const voxel::Plant& p) { return p.x > 17.0; }));

    // Größe zwischen den Grenzen der Art.
    const std::vector<voxel::PlantRule> sized{{.spacing = 2.0,
                                               .density = 1.0,
                                               .materials = u64{1} << voxel::grass,
                                               .min_scale = 0.5,
                                               .max_scale = 2.0}};
    for (const voxel::Plant& plant :
         voxel::place_plants(store, origin_chunk, {.seed = 5, .rules = sized})) {
        CHECK(plant.scale >= 0.5f);
        CHECK(plant.scale <= 2.0f);
    }
}

TEST_CASE("Plants keep off steep slopes and out of the clearing", "[voxel]") {
    // Hang mit 45 Grad: Normale mit y = 0,707.
    const voxel::ChunkStore slope =
        ground([](i64 x, i64) { return 4.0 + static_cast<f64>(x) * 0.5 + 0.25; },
               [](i64, i64) { return voxel::grass; });
    const auto count = [&](const voxel::ChunkStore& store, f64 min_normal_y) {
        const std::vector<voxel::PlantRule> rules{{.spacing = 2.0,
                                                   .density = 1.0,
                                                   .materials = u64{1} << voxel::grass,
                                                   .min_normal_y = min_normal_y}};
        return voxel::place_plants(store, origin_chunk, {.seed = 9, .rules = rules}).size();
    };
    // Steigung 0,5: Normale (−0,447, 0,894).
    CHECK(count(slope, 0.95) == 0);
    CHECK(count(slope, 0.85) > 20);

    // Lichtung um (16, 16) mit Radius 8: nichts darin, außerhalb weiter Pflanzen.
    const voxel::ChunkStore flat =
        ground([](i64, i64) { return 8.5; }, [](i64, i64) { return voxel::grass; });
    const std::vector<voxel::PlantRule> rules{
        {.spacing = 1.5, .density = 1.0, .materials = u64{1} << voxel::grass}};
    const std::vector<voxel::Plant> open =
        voxel::place_plants(flat, origin_chunk, {.seed = 3, .rules = rules});
    const std::vector<voxel::Plant> cleared = voxel::place_plants(flat, origin_chunk,
                                                                  {.seed = 3,
                                                                   .rules = rules,
                                                                   .clearing_x = 16.0,
                                                                   .clearing_z = 16.0,
                                                                   .clearing_radius = 8.0});
    CHECK(cleared.size() < open.size());
    CHECK_FALSE(cleared.empty());
    for (const voxel::Plant& plant : cleared) {
        const f64 dx = plant.x - 16.0;
        const f64 dz = plant.z - 16.0;
        CHECK(dx * dx + dz * dz >= 64.0);
    }
    // Die übrigen sind dieselben wie ohne Lichtung (gleicher Startwert je Zelle).
    for (const voxel::Plant& plant : cleared) {
        CHECK(std::ranges::find(open, plant) != open.end());
    }

    // Dichte 0 und Faktor 0 lassen nichts wachsen.
    CHECK(voxel::place_plants(flat, origin_chunk, {.seed = 3, .rules = rules, .density = 0.0})
              .empty());
}

TEST_CASE("Digging removes plants and missing neighbours skip only border plants", "[voxel]") {
    voxel::ChunkStore store =
        ground([](i64, i64) { return 12.5; }, [](i64, i64) { return voxel::grass; });
    const std::vector<voxel::PlantRule> rules{
        {.spacing = 1.0, .density = 0.8, .materials = u64{1} << voxel::grass}};
    const voxel::PlantDesc desc{.seed = 11, .rules = rules};
    const std::vector<voxel::Plant> before = voxel::place_plants(store, origin_chunk, desc);
    REQUIRE(before.size() > 200);

    // Grube um (10, 10): alle Voxel in x und z von 7 bis 13 werden bis zum Grund Luft.
    for (i64 z = 7; z <= 13; ++z) {
        for (i64 y = 0; y <= 15; ++y) {
            for (i64 x = 7; x <= 13; ++x) {
                (void)store.set(x, y, z, {voxel::quantize(-1.0f), voxel::air});
            }
        }
    }
    const std::vector<voxel::Plant> after = voxel::place_plants(store, origin_chunk, desc);
    CHECK(after.size() < before.size());
    for (const voxel::Plant& plant : after) {
        const bool in_pit = plant.x > 7.5 && plant.x < 12.5 && plant.z > 7.5 && plant.z < 12.5;
        CHECK_FALSE(in_pit);
    }

    // Ohne den Nachbarn in +x fehlen nur Pflanzen der letzten Voxelspalte.
    voxel::ChunkStore partial =
        ground([](i64, i64) { return 12.5; }, [](i64, i64) { return voxel::grass; });
    partial.remove({1, 0, 0, 0});
    const std::vector<voxel::Plant> full = voxel::place_plants(
        ground([](i64, i64) { return 12.5; }, [](i64, i64) { return voxel::grass; }), origin_chunk,
        desc);
    const std::vector<voxel::Plant> without = voxel::place_plants(partial, origin_chunk, desc);
    CHECK(without.size() < full.size());
    for (const voxel::Plant& plant : full) {
        if (plant.x < 31.0) {
            CHECK(std::ranges::find(without, plant) != without.end());
        }
    }
    // Ohne den Chunk selbst nichts.
    CHECK(voxel::place_plants(voxel::ChunkStore{}, origin_chunk, desc).empty());
}
