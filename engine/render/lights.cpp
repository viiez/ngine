module;

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

module ngine.render;

import ngine.core;
import ngine.math;
import ngine.scene;
import ngine.world;

namespace ngine::render {

namespace {

using math::Vec3;
using math::Vec4;

// Richtung der lokalen -z-Achse in der Welt.
Vec3 forward(const world::WorldTransform& transform) {
    return -math::normalize(transform.value.linear[2]);
}

f32 light_type(LightType type) {
    return static_cast<f32>(static_cast<u32>(type));
}

} // namespace

LightList collect_lights(world::World& world, math::DVec3 origin, f64 time) {
    LightList list;
    bool warned = false;
    const auto push = [&](const GpuLight& light) {
        if (list.lights.size() >= max_lights) {
            if (!warned) {
                log::warn("More than {} lights; the rest stay dark", max_lights);
                warned = true;
            }
            return false;
        }
        list.lights.push_back(light);
        return true;
    };
    // Flackern als Darstellung (R6.3, TD-67): Faktor aus der Zeit der Welt und dem Ort.
    const auto flickered = [&](math::DVec3 position, f32 flicker) {
        return flicker > 0.0f ? flicker_factor(flicker, time, flicker_phase(position)) : 1.0f;
    };

    world.each<const world::WorldTransform, const scene::DirectionalLight>(
        [&](const world::WorldTransform& transform, const scene::DirectionalLight& light) {
            if (!light.active) {
                return;
            }
            const Vec3 direction = forward(transform);
            const Vec3 radiance = light.color * light.intensity;
            if (!list.sun) {
                list.sun = Sun{
                    .to_sun = -direction, .radiance = radiance, .cast_shadows = light.cast_shadows};
                return;
            }
            (void)push({.position_range = {0.0f, 0.0f, 0.0f, 0.0f},
                        .color_type = math::extend(radiance, light_type(LightType::Directional)),
                        .direction = math::extend(direction, light_mask_bits(no_light_mask)),
                        .spot = {0.0f, 0.0f, -1.0f, light_mask_bits(no_light_mask)}});
        });
    world.each<const world::WorldTransform, const scene::PointLight>(
        [&](const world::WorldTransform& transform, const scene::PointLight& light) {
            if (!light.active) {
                return;
            }
            const Vec3 position = math::to_f32(transform.position() - origin);
            const f32 intensity = light.intensity * flickered(transform.position(), light.flicker);
            const auto index = static_cast<u32>(list.lights.size());
            const bool pushed = push(
                {.position_range = math::extend(position, std::max(light.range, 0.0f)),
                 .color_type = math::extend(light.color * intensity, light_type(LightType::Point)),
                 .direction = math::extend(forward(transform), light_mask_bits(no_light_mask)),
                 .spot = {0.0f, 0.0f, -1.0f, light_mask_bits(no_light_mask)}});
            if (pushed && light.ies.valid()) {
                list.masks.push_back({.light = index, .ies = light.ies});
            }
            if (pushed && light.cast_shadows) {
                list.shadows.push_back({.light = index,
                                        .type = LightType::Point,
                                        .position = position,
                                        .range = std::max(light.range, 0.0f),
                                        .priority = light.shadow_priority});
            }
        });
    world.each<const world::WorldTransform, const scene::SpotLight>(
        [&](const world::WorldTransform& transform, const scene::SpotLight& light) {
            if (!light.active) {
                return;
            }
            const f32 outer = std::clamp(light.outer_angle, 0.0f, math::pi * 0.5f);
            const f32 inner = std::clamp(light.inner_angle, 0.0f, outer);
            const f32 cos_outer = std::cos(outer);
            const f32 scale = 1.0f / std::max(0.001f, std::cos(inner) - cos_outer);
            const Vec3 position = math::to_f32(transform.position() - origin);
            const Vec3 direction = forward(transform);
            const f32 intensity = light.intensity * flickered(transform.position(), light.flicker);
            const auto index = static_cast<u32>(list.lights.size());
            const bool pushed = push(
                {.position_range = math::extend(position, std::max(light.range, 0.0f)),
                 .color_type = math::extend(light.color * intensity, light_type(LightType::Spot)),
                 .direction = math::extend(direction, light_mask_bits(no_light_mask)),
                 .spot = {scale, -cos_outer * scale, -1.0f, light_mask_bits(no_light_mask)}});
            if (pushed && (light.cookie != scene::LightCookie::None ||
                           light.cookie_texture.valid() || light.ies.valid())) {
                list.masks.push_back({.light = index,
                                      .cookie = light.cookie,
                                      .cookie_texture = light.cookie_texture,
                                      .ies = light.ies});
            }
            if (pushed && light.cast_shadows) {
                list.shadows.push_back({.light = index,
                                        .type = LightType::Spot,
                                        .position = position,
                                        .direction = direction,
                                        .range = std::max(light.range, 0.0f),
                                        .outer_angle = outer,
                                        .priority = light.shadow_priority});
            }
        });
    // Feuer und Glut (R6.8): Licht eines Emitters als flackerndes Punktlicht ohne Schatten.
    world.each<const world::WorldTransform, const scene::ParticleEmitter>(
        [&](const world::WorldTransform& transform, const scene::ParticleEmitter& emitter) {
            if (!emitter.active || emitter.light_intensity <= 0.0f) {
                return;
            }
            const Vec3 position = math::to_f32(transform.position() - origin);
            const f32 intensity =
                emitter.light_intensity * flickered(transform.position(), emitter.light_flicker);
            (void)push(
                {.position_range = math::extend(position, std::max(emitter.light_range, 0.0f)),
                 .color_type =
                     math::extend(emitter.light_color * intensity, light_type(LightType::Point)),
                 .direction = math::extend(Vec3{0.0f, -1.0f, 0.0f}, light_mask_bits(no_light_mask)),
                 .spot = {0.0f, 0.0f, -1.0f, light_mask_bits(no_light_mask)}});
        });
    return list;
}

} // namespace ngine::render
