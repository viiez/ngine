module;

#include <array>
#include <bit>
#include <cmath>
#include <optional>
#include <span>
#include <vector>

// Verteilung der Pflanzen (R6.5, ADR 0060). Wie generator.cpp ohne zusammengezogene Operationen
// übersetzt (CMake: -ffp-contract=off): nur f64 mit + − × ÷ und sqrt, damit Clang und MSVC
// dieselben Bits rechnen.
module ngine.voxel;

import ngine.core;

namespace ngine::voxel {

namespace {

// Zufallswert in [0, 1) aus 53 Bits eines Hashs (exakt in f64).
f64 unit(u64 hash) noexcept {
    return static_cast<f64>(hash >> 11) * (1.0 / 9007199254740992.0);
}

// Chunk und seine Nachbarn derselben Stufe in +x, +y und +z; nullptr, wo keiner ist.
struct Neighbours {
    std::array<const Chunk*, 8> chunks{};

    [[nodiscard]] const Chunk* get(u32 dx, u32 dy, u32 dz) const noexcept {
        return chunks[dx + dy * 2 + dz * 4];
    }
    // Sample (i, j, k) mit Indizes von 0 bis 32; 32 liegt im Nachbarn.
    [[nodiscard]] std::optional<Sample> sample(u32 i, u32 j, u32 k) const noexcept {
        const Chunk* chunk = get(i >> 5, j >> 5, k >> 5);
        if (chunk == nullptr) {
            return std::nullopt;
        }
        return chunk->sample(i & 31u, j & 31u, k & 31u);
    }
};

// Vier Säulen um einen Fußpunkt, bilinear gewichtet.
struct Column {
    u32 i = 0;
    u32 k = 0;
    f64 tx = 0.0;
    f64 tz = 0.0;
};

struct Corner4 {
    std::array<Sample, 4> samples{};
};

// Die vier Samples der Säulen in Höhe j: (i, k), (i+1, k), (i, k+1), (i+1, k+1).
std::optional<Corner4> corners(const Neighbours& n, const Column& c, u32 j) noexcept {
    Corner4 out;
    const std::array<std::array<u32, 2>, 4> offsets{{{0, 0}, {1, 0}, {0, 1}, {1, 1}}};
    for (usize q = 0; q < 4; ++q) {
        const auto s = n.sample(c.i + offsets[q][0], j, c.k + offsets[q][1]);
        if (!s) {
            return std::nullopt;
        }
        out.samples[q] = *s;
    }
    return out;
}

f64 bilinear(const Corner4& c, f64 tx, f64 tz) noexcept {
    const auto d = [&](usize q) { return static_cast<f64>(c.samples[q].density); };
    const f64 low = d(0) + (d(1) - d(0)) * tx;
    const f64 high = d(2) + (d(3) - d(2)) * tx;
    return low + (high - low) * tz;
}

// Material am Fußpunkt: das nächste feste Sample der vier in der unteren Reihe; ist es Luft, das
// dichteste feste der vier.
Material surface_material(const Corner4& c, f64 tx, f64 tz) noexcept {
    const usize nearest = (tx < 0.5 ? 0u : 1u) + (tz < 0.5 ? 0u : 2u);
    if (c.samples[nearest].density > 0) {
        return c.samples[nearest].material;
    }
    i32 best = 0;
    Material material = air;
    for (const Sample& s : c.samples) {
        if (s.density > best) {
            best = s.density;
            material = s.material;
        }
    }
    return material;
}

} // namespace

std::vector<Plant> place_plants(const ChunkStore& store, ChunkCoord coord, const PlantDesc& desc) {
    std::vector<Plant> plants;
    if (desc.rules.empty() || desc.density <= 0.0) {
        return plants;
    }
    Neighbours n;
    for (u32 dz = 0; dz < 2; ++dz) {
        for (u32 dy = 0; dy < 2; ++dy) {
            for (u32 dx = 0; dx < 2; ++dx) {
                n.chunks[dx + dy * 2 + dz * 4] =
                    store.find({coord.x + static_cast<i32>(dx), coord.y + static_cast<i32>(dy),
                                coord.z + static_cast<i32>(dz), coord.level});
            }
        }
    }
    if (n.get(0, 0, 0) == nullptr) {
        return plants;
    }
    const i64 stride = i64{1} << coord.level;
    const i64 ox = chunk_origin(coord.x, coord.level);
    const i64 oy = chunk_origin(coord.y, coord.level);
    const i64 oz = chunk_origin(coord.z, coord.level);
    const i64 width = i64{chunk_voxels} * stride;
    const f64 step = static_cast<f64>(stride);
    const f64 clearing_sq = desc.clearing_radius * desc.clearing_radius;

    for (usize kind = 0; kind < desc.rules.size(); ++kind) {
        const PlantRule& rule = desc.rules[kind];
        if (coord.level > rule.max_level || rule.spacing <= 0.0 || rule.density <= 0.0) {
            continue;
        }
        const u64 kind_seed = mix_seed(desc.seed, 1000 + kind);
        const Noise cluster_noise{mix_seed(desc.seed, 2000 + kind)};
        const f64 s = rule.spacing;
        const i64 first_x = floor_to_int(static_cast<f64>(ox) / s);
        const i64 last_x = floor_to_int(static_cast<f64>(ox + width) / s);
        const i64 first_z = floor_to_int(static_cast<f64>(oz) / s);
        const i64 last_z = floor_to_int(static_cast<f64>(oz + width) / s);
        for (i64 ck = first_z; ck <= last_z; ++ck) {
            for (i64 ci = first_x; ci <= last_x; ++ci) {
                const u64 cell =
                    mix_seed(mix_seed(kind_seed, static_cast<u64>(ci)), static_cast<u64>(ck));
                const f64 px = (static_cast<f64>(ci) + unit(mix_seed(cell, 1))) * s;
                const f64 pz = (static_cast<f64>(ck) + unit(mix_seed(cell, 2))) * s;
                if (px < static_cast<f64>(ox) || px >= static_cast<f64>(ox + width) ||
                    pz < static_cast<f64>(oz) || pz >= static_cast<f64>(oz + width)) {
                    continue;
                }
                if (clearing_sq > 0.0) {
                    const f64 dx = px - desc.clearing_x;
                    const f64 dz = pz - desc.clearing_z;
                    if (dx * dx + dz * dz < clearing_sq) {
                        continue;
                    }
                }
                f64 chance = rule.density * desc.density;
                if (rule.cluster > 0.0 && rule.cluster_scale > 0.0) {
                    const f64 field = 0.5 + 0.5 * cluster_noise.sample(px / rule.cluster_scale,
                                                                       pz / rule.cluster_scale);
                    chance *= 1.0 - rule.cluster + rule.cluster * smoothstep(0.42, 0.58, field);
                }
                if (unit(mix_seed(cell, 3)) >= chance) {
                    continue;
                }

                // Lage im Chunk in Samples dieser Stufe.
                const f64 fx = (px - static_cast<f64>(ox)) / step;
                const f64 fz = (pz - static_cast<f64>(oz)) / step;
                Column column;
                column.i = static_cast<u32>(floor_to_int(fx));
                column.k = static_cast<u32>(floor_to_int(fz));
                column.tx = fx - static_cast<f64>(column.i);
                column.tz = fz - static_cast<f64>(column.k);

                std::optional<Corner4> below = corners(n, column, 0);
                if (!below) {
                    continue;
                }
                for (u32 j = 0; j < static_cast<u32>(chunk_voxels); ++j) {
                    const std::optional<Corner4> above = corners(n, column, j + 1);
                    if (!above) {
                        break;
                    }
                    const f64 d0 = bilinear(*below, column.tx, column.tz);
                    const f64 d1 = bilinear(*above, column.tx, column.tz);
                    if (d0 > 0.0 && d1 <= 0.0) {
                        const Material material = surface_material(*below, column.tx, column.tz);
                        const bool allowed =
                            material < 64 && ((rule.materials >> material) & 1u) != 0;
                        if (allowed) {
                            // Höhe der Nullstelle zwischen den beiden Reihen.
                            const f64 t = d0 / (d0 - d1);
                            // Gefälle des trilinearen Felds in der Zelle an dieser Stelle: Die
                            // Normale zeigt nach außen, also gegen das Gefälle der Dichte.
                            const auto value = [](const Corner4& c, usize q) {
                                return static_cast<f64>(c.samples[q].density);
                            };
                            const f64 tx = column.tx;
                            const f64 tz = column.tz;
                            const auto lerp = [](f64 a, f64 b, f64 w) { return a + (b - a) * w; };
                            const f64 gx = lerp(lerp(value(*below, 1) - value(*below, 0),
                                                     value(*below, 3) - value(*below, 2), tz),
                                                lerp(value(*above, 1) - value(*above, 0),
                                                     value(*above, 3) - value(*above, 2), tz),
                                                t);
                            const f64 gz = lerp(lerp(value(*below, 2) - value(*below, 0),
                                                     value(*below, 3) - value(*below, 1), tx),
                                                lerp(value(*above, 2) - value(*above, 0),
                                                     value(*above, 3) - value(*above, 1), tx),
                                                t);
                            const f64 gy = d1 - d0;
                            const f64 length = std::sqrt(gx * gx + gy * gy + gz * gz);
                            const f64 normal_y = length > 0.0 ? -gy / length : 0.0;
                            if (normal_y >= rule.min_normal_y) {
                                Plant plant;
                                plant.x = px;
                                plant.y = static_cast<f64>(oy) + (static_cast<f64>(j) + t) * step;
                                plant.z = pz;
                                // 2π als Zahl, damit kein Wert aus <numbers> abweichen kann.
                                plant.yaw =
                                    static_cast<f32>(unit(mix_seed(cell, 4)) * 6.283185307179586);
                                plant.scale = static_cast<f32>(rule.min_scale +
                                                               (rule.max_scale - rule.min_scale) *
                                                                   unit(mix_seed(cell, 5)));
                                plant.rank = static_cast<f32>(unit(mix_seed(cell, 6)));
                                plant.kind = static_cast<u16>(kind);
                                plants.push_back(plant);
                            }
                        }
                    }
                    below = above;
                }
            }
        }
    }
    return plants;
}

u64 checksum(std::span<const Plant> plants) noexcept {
    u64 hash = 14695981039346656037ull;
    const auto add = [&](u64 bits, u32 bytes) {
        for (u32 b = 0; b < bytes; ++b) {
            hash = (hash ^ static_cast<u8>(bits >> (b * 8))) * 1099511628211ull;
        }
    };
    for (const Plant& plant : plants) {
        add(std::bit_cast<u64>(plant.x), 8);
        add(std::bit_cast<u64>(plant.y), 8);
        add(std::bit_cast<u64>(plant.z), 8);
        add(std::bit_cast<u32>(plant.yaw), 4);
        add(std::bit_cast<u32>(plant.scale), 4);
        add(std::bit_cast<u32>(plant.rank), 4);
        add(plant.kind, 2);
    }
    return hash;
}

} // namespace ngine::voxel
