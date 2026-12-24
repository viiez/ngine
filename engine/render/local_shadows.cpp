module;

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <vector>

module ngine.render;

import ngine.core;
import ngine.math;

namespace ngine::render {

using math::Mat4;
using math::Vec3;
using math::Vec4;

namespace {

f32 shadow_range(const ShadowRequest& light) noexcept {
    return light.range > 0.0f ? light.range : unbounded_shadow_range;
}

// Ein Vektor, der nicht parallel zu direction ist (für look_at()).
Vec3 any_up(Vec3 direction) noexcept {
    return std::abs(direction.y) < 0.99f ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{0.0f, 0.0f, 1.0f};
}

// Blickrichtungen der sechs Seiten eines Punktlichts und ihre Oben-Vektoren.
constexpr std::array<Vec3, 6> face_directions{
    Vec3{1.0f, 0.0f, 0.0f},  Vec3{-1.0f, 0.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f},
    Vec3{0.0f, -1.0f, 0.0f}, Vec3{0.0f, 0.0f, 1.0f},  Vec3{0.0f, 0.0f, -1.0f},
};
constexpr std::array<Vec3, 6> face_ups{
    Vec3{0.0f, 1.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}, Vec3{0.0f, 0.0f, -1.0f},
    Vec3{0.0f, 0.0f, 1.0f}, Vec3{0.0f, 1.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f},
};

} // namespace

AtlasTile spot_tile(u32 resolution, u32 index) noexcept {
    const u32 size = resolution / 4;
    const u32 i = std::min(index, atlas_spot_tiles - 1);
    return {.x = (i % 4) * size, .y = (i / 4) * size, .size = size};
}

AtlasTile point_tile(u32 resolution, u32 index, u32 face) noexcept {
    const u32 size = resolution / 8;
    // Untere Hälfte: 4 Zeilen zu 8 Kacheln, je Licht sechs hintereinander.
    const u32 i = std::min(index, atlas_point_lights - 1) * 6 + std::min(face, 5u);
    return {.x = (i % 8) * size, .y = resolution / 2 + (i / 8) * size, .size = size};
}

std::vector<ShadowAssignment> select_shadow_lights(std::span<const ShadowRequest> candidates,
                                                   std::span<const Vec4, 6> planes,
                                                   const LocalShadowSettings& settings) {
    struct Scored {
        const ShadowRequest* light;
        f32 score;
    };
    std::vector<Scored> scored;
    for (const ShadowRequest& light : candidates) {
        if (light.type == LightType::Directional) {
            continue;
        }
        const f32 range = shadow_range(light);
        bool visible = true;
        for (const Vec4& plane : planes) {
            if (math::dot(math::xyz(plane), light.position) + plane.w < -range) {
                visible = false;
                break;
            }
        }
        if (!visible) {
            continue;
        }
        // Größe auf dem Bild: Reichweite durch Abstand; steht die Kamera im Licht, ist sie groß.
        const f32 distance = std::max(math::length(light.position), 0.1f);
        scored.push_back({.light = &light, .score = range / distance});
    }
    std::ranges::stable_sort(scored, [](const Scored& a, const Scored& b) {
        if (a.light->priority != b.light->priority) {
            return a.light->priority;
        }
        return a.score > b.score;
    });
    const u32 max_spot = std::min(settings.max_spot, atlas_spot_tiles);
    const u32 max_point = std::min(settings.max_point, atlas_point_lights);
    std::vector<ShadowAssignment> chosen;
    u32 spots = 0;
    u32 points = 0;
    for (const Scored& entry : scored) {
        const ShadowRequest& light = *entry.light;
        if (light.type == LightType::Spot && spots < max_spot) {
            chosen.push_back({.light = light.light, .type = light.type, .slot = spots++});
        } else if (light.type == LightType::Point && points < max_point) {
            chosen.push_back({.light = light.light, .type = light.type, .slot = points++});
        }
    }
    return chosen;
}

f32 shadow_near(const ShadowRequest& light) noexcept {
    return std::clamp(shadow_range(light) * 0.01f, 0.05f, 0.25f);
}

f32 spot_shadow_fov(const ShadowRequest& light) noexcept {
    return std::clamp(2.0f * light.outer_angle + 0.05f, 0.1f, math::radians(160.0f));
}

f32 point_shadow_fov(u32 tile_size) noexcept {
    // Etwas mehr als 90°, damit die Proben am Rand der Seite noch in der Kachel liegen.
    return 2.0f * std::atan(1.0f + 6.0f / static_cast<f32>(std::max(tile_size, 8u)));
}

Mat4 spot_shadow_matrix(const ShadowRequest& light) noexcept {
    const Vec3 direction = math::normalize(light.direction);
    const f32 fov = spot_shadow_fov(light);
    const Mat4 view = math::look_at(light.position, light.position + direction, any_up(direction));
    return math::perspective(fov, 1.0f, shadow_near(light), shadow_range(light)) * view;
}

Mat4 point_shadow_matrix(const ShadowRequest& light, u32 face, u32 tile_size) noexcept {
    const u32 f = std::min(face, 5u);
    const f32 fov = point_shadow_fov(tile_size);
    const Mat4 view =
        math::look_at(light.position, light.position + face_directions[f], face_ups[f]);
    return math::perspective(fov, 1.0f, shadow_near(light), shadow_range(light)) * view;
}

Mat4 tile_matrix(const Mat4& view_projection, const AtlasTile& tile, u32 resolution) noexcept {
    const f32 res = static_cast<f32>(std::max(resolution, 1u));
    const f32 w = static_cast<f32>(tile.size) / res;
    const f32 u0 = static_cast<f32>(tile.x) / res;
    const f32 v0 = static_cast<f32>(tile.y) / res;
    // NDC der Kachel: x' = x·w + (2·u0 + w − 1), y' = y·w + (1 − 2·v0 − w); in Clip-Koordinaten
    // mit w multipliziert. Texturkoordinaten: u = x'/2 + 1/2, v = 1/2 − y'/2.
    const Mat4 map =
        Mat4::from_columns({w, 0.0f, 0.0f, 0.0f}, {0.0f, w, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f},
                           {2.0f * u0 + w - 1.0f, 1.0f - 2.0f * v0 - w, 0.0f, 1.0f});
    return map * view_projection;
}

GpuShadowView shadow_view(const Mat4& view_projection, const AtlasTile& tile, u32 resolution,
                          f32 fov, f32 near) noexcept {
    const f32 res = static_cast<f32>(std::max(resolution, 1u));
    const Mat4 rows = math::transpose(tile_matrix(view_projection, tile, resolution));
    GpuShadowView view{};
    for (u32 i = 0; i < 4; ++i) {
        view.rows[i] = rows[i];
    }
    view.rect = {static_cast<f32>(tile.x) / res, static_cast<f32>(tile.y) / res,
                 static_cast<f32>(tile.x + tile.size) / res,
                 static_cast<f32>(tile.y + tile.size) / res};
    view.params = {2.0f * std::tan(fov * 0.5f) / static_cast<f32>(std::max(tile.size, 1u)), near,
                   0.0f, 0.0f};
    return view;
}

f32 flicker_factor(f32 flicker, f64 time, f32 phase) noexcept {
    if (flicker <= 0.0f) {
        return 1.0f;
    }
    const f64 t = time + static_cast<f64>(phase);
    const f64 wobble = 0.6 * std::sin(t * 7.3) + 0.4 * std::sin(t * 13.1 + 1.7);
    return std::max(0.0f, 1.0f + std::min(flicker, 1.0f) * static_cast<f32>(wobble));
}

std::array<u32, 3> place_cell(math::DVec3 position, u32 cells_per_metre) noexcept {
    const i64 period = i64{place_period} * cells_per_metre;
    const auto cell = [&](f64 value) {
        // Erst runden, dann einrasten: Knapp unter null und fern vom Ursprung bleibt es so
        // dieselbe Zelle.
        const i64 rest = std::llround(value * cells_per_metre) % period;
        return static_cast<u32>(rest < 0 ? rest + period : rest);
    };
    return {cell(position.x), cell(position.y), cell(position.z)};
}

f32 flicker_phase(math::DVec3 position) noexcept {
    // Ganze Zentimeter, gemischt wie bei einem Hash (splitmix64).
    u64 h = 0x9E3779B97F4A7C15ull;
    for (const u32 cell : place_cell(position, 100)) {
        h ^= cell;
        h += 0x9E3779B97F4A7C15ull;
        h = (h ^ (h >> 30)) * 0xBF58476D1CE4E5B9ull;
        h = (h ^ (h >> 27)) * 0x94D049BB133111EBull;
        h ^= h >> 31;
    }
    // Eine Sekunde Versatz reicht, damit zwei Laternen nicht im Gleichtakt flackern.
    return static_cast<f32>(h % 10000) / 1000.0f;
}

} // namespace ngine::render
