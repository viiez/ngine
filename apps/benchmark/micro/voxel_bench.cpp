#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <vector>

import ngine.core;
import ngine.math;
import ngine.voxel;

// Terrain (VOX-02, VOX-04, VOX-05, NAT-01): was der Streamer je Chunk in den Jobs rechnet, auf
// einem Kern. Gemessen an Chunks, durch die die Oberfläche geht: Reine Luft und reiner Fels sind
// viel billiger.

using namespace ngine;

namespace {

// Chunk der Stufe level an der Oberfläche über der Mitte des Chunks (x, z).
voxel::ChunkCoord surface_chunk(const voxel::Generator& generator, i32 x, i32 z, u8 level) {
    const i64 step = i64{1} << level;
    const i64 half = step * voxel::chunk_voxels / 2;
    const f64 height = generator.height(voxel::chunk_origin(x, level) + half,
                                        voxel::chunk_origin(z, level) + half);
    return {x, static_cast<i32>(std::floor(height / static_cast<f64>(step * voxel::chunk_voxels))),
            z, level};
}

// Der Chunk und seine 26 Nachbarn.
std::vector<voxel::ChunkCoord> neighbourhood(voxel::ChunkCoord center) {
    std::vector<voxel::ChunkCoord> coords;
    for (i32 z = -1; z <= 1; ++z) {
        for (i32 y = -1; y <= 1; ++y) {
            for (i32 x = -1; x <= 1; ++x) {
                coords.push_back({center.x + x, center.y + y, center.z + z, center.level});
            }
        }
    }
    return coords;
}

} // namespace

TEST_CASE("Terrain generator", "[voxel]") {
    const voxel::Generator generator{{.seed = 1}};
    const voxel::ChunkCoord fine = surface_chunk(generator, 2, 3, 0);
    const voxel::ChunkCoord coarse = surface_chunk(generator, 2, 3, 4);
    voxel::Chunk chunk;
    generator.fill(fine, chunk);
    REQUIRE_FALSE(chunk.uniform());
    generator.fill(coarse, chunk);
    REQUIRE_FALSE(chunk.uniform());

    BENCHMARK("Generator::fill(), Chunk an der Oberfläche, Stufe 0") {
        generator.fill(fine, chunk);
    };
    BENCHMARK("Generator::fill(), Chunk an der Oberfläche, Stufe 4") {
        generator.fill(coarse, chunk);
    };
}

TEST_CASE("Terrain meshing", "[voxel]") {
    const voxel::Generator generator{{.seed = 1}};
    const voxel::ChunkCoord coord = surface_chunk(generator, 2, 3, 0);
    const std::vector<voxel::ChunkCoord> coords = neighbourhood(coord);
    voxel::ChunkStore store;
    for (const voxel::ChunkCoord& c : coords) {
        generator.fill(c, store.get_or_create(c));
    }
    voxel::Mesh mesh;

    voxel::Grid padded{{voxel::padded_samples, voxel::padded_samples, voxel::padded_samples}};
    voxel::Mesher mesher;
    BENCHMARK("Mesher: Chunk mit Randschicht") {
        voxel::gather(store, coord, padded);
        mesher.build_chunk(padded, mesh);
        return mesh.indices.size();
    };
    REQUIRE(mesh.indices.size() > 1000);

    const voxel::LodLayout layout{coords};
    voxel::LodMesher lod_mesher;
    BENCHMARK("LodMesher: Blatt der Stufe 0") {
        lod_mesher.build(layout, store, coord, mesh);
        return mesh.indices.size();
    };
    REQUIRE(mesh.indices.size() > 1000);

    const std::array rules{
        voxel::PlantRule{.spacing = 6.0, .materials = u64{1} << voxel::grass, .min_normal_y = 0.5}};
    const voxel::PlantDesc plants{.seed = 1, .rules = rules};
    REQUIRE_FALSE(voxel::place_plants(store, coord, plants).empty());
    BENCHMARK("Pflanzen eines Chunks verteilen, eine Art") {
        return voxel::place_plants(store, coord, plants);
    };
}

TEST_CASE("Terrain level of detail", "[voxel]") {
    // Sichtweite 4 km, das Ziel von R7.
    const voxel::LodDesc desc{
        .min_chunk_y = -4, .max_chunk_y = 12, .view_distance = 4000.0 / voxel::voxel_size};
    const std::array observers{math::DVec3{100.0, 40.0, -60.0}};
    REQUIRE(voxel::select_lod(observers, desc).leaves().size() > 100);
    BENCHMARK("Blätter für 4 km Sicht wählen") {
        return voxel::select_lod(observers, desc);
    };
}
