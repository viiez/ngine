module;

#include <optional>

// Komponenten des Renderers in der Reflection und die Kamera der Welt.
module ngine.render;

import ngine.core;
import ngine.math;
import ngine.scene;
import ngine.reflect;
import ngine.world;
import ngine.terrain;
import ngine.asset;

namespace ngine::render {

namespace {

// Drehung aus dem linearen Teil einer Lage, ohne Skalierung (Spalten normiert, rechtwinklig).
math::Mat3 orthonormal(const math::Mat3& linear) {
    const math::Vec3 z = math::normalize(linear[2]);
    const math::Vec3 x = math::normalize(math::cross(linear[1], z));
    const math::Vec3 y = math::cross(z, x);
    return math::Mat3::from_columns(x, y, z);
}

} // namespace

std::optional<CameraView> find_camera(world::World& world) {
    std::optional<CameraView> found;
    world.each<const world::WorldTransform, const scene::Camera>(
        [&](world::Entity entity, const world::WorldTransform& transform,
            const scene::Camera& camera) {
            if (found || !camera.active) {
                return;
            }
            found = CameraView{.position = transform.position(),
                               .rotation = orthonormal(transform.value.linear),
                               .camera = camera};
            if (const scene::PostProcess* post = entity.get<scene::PostProcess>()) {
                found->post = *post;
            }
        });
    return found;
}

math::Mat4 view_projection(const CameraView& view, f32 aspect) {
    // Kamerarelativ: Die Blickmatrix ist nur die umgekehrte Drehung (ADR 0012).
    const math::Mat4 rotation = math::to_mat4(math::transpose(view.rotation));
    return math::perspective_reverse_z(view.camera.fov_y, aspect, view.camera.near_plane) *
           rotation;
}

} // namespace ngine::render
