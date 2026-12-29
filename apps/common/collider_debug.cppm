module;

#include <algorithm>
#include <cmath>

// Kollisionsformen als Debug-Linien (F3, R4.2), seit R4.3 mit den Formen der Chunks und der Kapsel
// der Spielfigur.
export module app.collider_debug;

import ngine.core;
import ngine.game;
import ngine.math;
import ngine.physics;
import ngine.render;
import ngine.world;

namespace app {

using namespace ngine;
using namespace ngine::game;
using math::DVec3;
using math::Vec3;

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
                const usize count = std::min(mesh->indices.size(), usize{3} * 4000);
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

} // namespace app
