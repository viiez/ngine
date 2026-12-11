module;

#include <algorithm>
#include <cmath>
#include <string_view>
#include <vector>

module ngine.render;

import ngine.core;
import ngine.math;

namespace ngine::render {

using math::Vec3;

namespace {

// Hintere Grenze der letzten Schicht: „unendlich“, aber endlich für die Rechnung mit Quadern.
constexpr f32 far_away = 1.0e9f;

f32 depth_ratio(const ClusterGrid& grid) noexcept {
    return std::max(grid.far, grid.near * 1.001f) / std::max(grid.near, 1e-4f);
}

} // namespace

u32 cluster_slice(const ClusterGrid& grid, f32 depth) noexcept {
    const f32 near = std::max(grid.near, 1e-4f);
    if (grid.z == 0 || depth <= near) {
        return 0;
    }
    // Wie im Shader: log(Tiefe / near) · Z / log(far / near).
    const f32 factor = static_cast<f32>(grid.z) / std::log(depth_ratio(grid));
    const f32 slice = std::floor(std::log(depth / near) * factor);
    return static_cast<u32>(std::clamp(slice, 0.0f, static_cast<f32>(grid.z - 1)));
}

f32 slice_depth(const ClusterGrid& grid, u32 slice) noexcept {
    if (slice == 0) {
        return 0.0f;
    }
    if (slice >= grid.z) {
        return far_away;
    }
    const f32 t = static_cast<f32>(slice) / static_cast<f32>(grid.z);
    return std::max(grid.near, 1e-4f) * std::pow(depth_ratio(grid), t);
}

u32 cluster_index(const ClusterGrid& grid, u32 x, u32 y, u32 z) noexcept {
    return x + grid.x * (y + grid.y * z);
}

ClusterBounds cluster_bounds(const ClusterGrid& grid, f32 tan_x, f32 tan_y, u32 x, u32 y,
                             u32 z) noexcept {
    const f32 d0 = slice_depth(grid, z);
    const f32 d1 = slice_depth(grid, z + 1);
    // Ränder der Kachel in NDC; y zählt von oben.
    const f32 x0 = -1.0f + 2.0f * static_cast<f32>(x) / static_cast<f32>(grid.x);
    const f32 x1 = -1.0f + 2.0f * static_cast<f32>(x + 1) / static_cast<f32>(grid.x);
    const f32 y0 = 1.0f - 2.0f * static_cast<f32>(y + 1) / static_cast<f32>(grid.y);
    const f32 y1 = 1.0f - 2.0f * static_cast<f32>(y) / static_cast<f32>(grid.y);
    ClusterBounds bounds{.min = {far_away, far_away, d0}, .max = {-far_away, -far_away, d1}};
    for (const f32 d : {d0, d1}) {
        for (const f32 nx : {x0, x1}) {
            bounds.min.x = std::min(bounds.min.x, nx * tan_x * d);
            bounds.max.x = std::max(bounds.max.x, nx * tan_x * d);
        }
        for (const f32 ny : {y0, y1}) {
            bounds.min.y = std::min(bounds.min.y, ny * tan_y * d);
            bounds.max.y = std::max(bounds.max.y, ny * tan_y * d);
        }
    }
    return bounds;
}

ViewLight view_light(const GpuLight& light, Vec3 right, Vec3 up, Vec3 forward) noexcept {
    const auto type = static_cast<LightType>(static_cast<u32>(light.color_type.w + 0.5f));
    const Vec3 p = math::xyz(light.position_range);
    const Vec3 d = math::xyz(light.direction);
    ViewLight view{.type = type,
                   .position = {math::dot(p, right), math::dot(p, up), math::dot(p, forward)},
                   .range = light.position_range.w,
                   .direction = {math::dot(d, right), math::dot(d, up), math::dot(d, forward)}};
    if (type == LightType::Spot && light.spot.x > 0.0f) {
        view.cos_outer = std::clamp(-light.spot.y / light.spot.x, -1.0f, 1.0f);
        view.sin_outer = std::sqrt(std::max(1.0f - view.cos_outer * view.cos_outer, 0.0f));
    }
    return view;
}

bool light_touches(const ViewLight& light, const ClusterBounds& bounds) noexcept {
    if (light.type == LightType::Directional || light.range <= 0.0f) {
        return true;
    }
    // Kugel der Reichweite gegen den Quader: nächster Punkt des Quaders.
    const Vec3 closest{std::clamp(light.position.x, bounds.min.x, bounds.max.x),
                       std::clamp(light.position.y, bounds.min.y, bounds.max.y),
                       std::clamp(light.position.z, bounds.min.z, bounds.max.z)};
    const Vec3 offset = closest - light.position;
    if (math::dot(offset, offset) > light.range * light.range) {
        return false;
    }
    if (light.type != LightType::Spot) {
        return true;
    }
    // Kegel gegen die Hüllkugel des Quaders (Wronski 2016).
    const Vec3 center = (bounds.min + bounds.max) * 0.5f;
    const f32 radius = math::length(bounds.max - bounds.min) * 0.5f;
    const Vec3 v = center - light.position;
    const f32 length2 = math::dot(v, v);
    const f32 along = math::dot(v, light.direction);
    const f32 across = std::sqrt(std::max(length2 - along * along, 0.0f));
    const f32 closest_distance = light.cos_outer * across - along * light.sin_outer;
    return !(closest_distance > radius || along > radius + light.range || along < -radius);
}

bool is_light_pass(std::string_view name) {
    return std::ranges::find(light_pass_names, name) != light_pass_names.end();
}

std::vector<u32> assign_lights(const ClusterGrid& grid, f32 tan_x, f32 tan_y,
                               const std::vector<ViewLight>& lights) {
    std::vector<u32> masks(usize{grid.count()} * cluster_words, 0u);
    for (u32 z = 0; z < grid.z; ++z) {
        for (u32 y = 0; y < grid.y; ++y) {
            for (u32 x = 0; x < grid.x; ++x) {
                const ClusterBounds bounds = cluster_bounds(grid, tan_x, tan_y, x, y, z);
                const usize base = usize{cluster_index(grid, x, y, z)} * cluster_words;
                for (u32 i = 0; i < lights.size() && i < max_lights; ++i) {
                    if (light_touches(lights[i], bounds)) {
                        masks[base + i / 32] |= 1u << (i % 32);
                    }
                }
            }
        }
    }
    return masks;
}

} // namespace ngine::render
