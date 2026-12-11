module;

#include <optional>

// Komponenten des Renderers in der Reflection und die Kamera der Welt.
module ngine.render;

import ngine.core;
import ngine.math;
import ngine.reflect;
import ngine.world;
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

void register_types(reflect::TypeRegistry& types) {
    if (types.find<Camera>() == nullptr) {
        // Bereiche und Hinweise für den Inspector (R2.2); Winkel speichern Bogenmaß.
        types.add<Camera>("Camera")
            .field("fov_y", &Camera::fov_y)
            .hint(reflect::Hint::Angle)
            .range(0.01, 3.1, 0.005)
            .field("near_plane", &Camera::near_plane)
            .range(0.0001, 100.0, 0.01)
            .field("exposure", &Camera::exposure)
            .range(0.0, 100.0, 0.01)
            .field("active", &Camera::active);
    }
    if (types.find<PostProcess>() == nullptr) {
        types.add<PostProcess>("PostProcess")
            .field("auto_exposure", &PostProcess::auto_exposure)
            .field("exposure_min", &PostProcess::exposure_min)
            .range(-16.0, 16.0, 0.05)
            .field("exposure_max", &PostProcess::exposure_max)
            .range(-16.0, 16.0, 0.05)
            .field("exposure_compensation", &PostProcess::exposure_compensation)
            .range(-8.0, 8.0, 0.05)
            .field("adaptation_speed", &PostProcess::adaptation_speed)
            .range(0.01, 20.0, 0.05)
            .field("bloom_intensity", &PostProcess::bloom_intensity)
            .range(0.0, 1.0, 0.002)
            .field("contrast", &PostProcess::contrast)
            .range(0.0, 3.0, 0.01)
            .field("saturation", &PostProcess::saturation)
            .range(0.0, 3.0, 0.01)
            .field("temperature", &PostProcess::temperature)
            .range(-1.0, 1.0, 0.01)
            .field("tint", &PostProcess::tint)
            .range(-1.0, 1.0, 0.01)
            .field("color_filter", &PostProcess::color_filter)
            .hint(reflect::Hint::Color);
    }
    if (types.find<DirectionalLight>() == nullptr) {
        types.add<DirectionalLight>("DirectionalLight")
            .replicated()
            .field("color", &DirectionalLight::color)
            .hint(reflect::Hint::Color)
            .field("intensity", &DirectionalLight::intensity)
            .range(0.0, 1000.0, 0.05)
            .field("cast_shadows", &DirectionalLight::cast_shadows)
            .field("active", &DirectionalLight::active);
    }
    if (types.find<PointLight>() == nullptr) {
        types.add<PointLight>("PointLight")
            .replicated()
            .field("color", &PointLight::color)
            .hint(reflect::Hint::Color)
            .field("intensity", &PointLight::intensity)
            .range(0.0, 100000.0, 0.1)
            .field("range", &PointLight::range)
            .range(0.0, 10000.0, 0.05)
            .field("active", &PointLight::active)
            .field("cast_shadows", &PointLight::cast_shadows)
            .field("shadow_priority", &PointLight::shadow_priority)
            .field("flicker", &PointLight::flicker)
            .range(0.0, 1.0, 0.01);
    }
    if (types.find<SpotLight>() == nullptr) {
        types.add<SpotLight>("SpotLight")
            .replicated()
            .field("color", &SpotLight::color)
            .hint(reflect::Hint::Color)
            .field("intensity", &SpotLight::intensity)
            .range(0.0, 100000.0, 0.1)
            .field("range", &SpotLight::range)
            .range(0.0, 10000.0, 0.05)
            .field("inner_angle", &SpotLight::inner_angle)
            .hint(reflect::Hint::Angle)
            .range(0.0, 1.5707963267948966, 0.005)
            .field("outer_angle", &SpotLight::outer_angle)
            .hint(reflect::Hint::Angle)
            .range(0.0, 1.5707963267948966, 0.005)
            .field("active", &SpotLight::active)
            .field("cast_shadows", &SpotLight::cast_shadows)
            .field("shadow_priority", &SpotLight::shadow_priority)
            .field("flicker", &SpotLight::flicker)
            .range(0.0, 1.0, 0.01);
    }
    if (types.find<asset::AssetRef>() == nullptr) {
        types.add<asset::AssetRef>("AssetRef")
            .field("asset", &asset::AssetRef::asset)
            .hint(reflect::Hint::Asset)
            .field("index", &asset::AssetRef::index);
    }
    if (types.find<MeshRenderer>() == nullptr) {
        types.add<MeshRenderer>("MeshRenderer")
            .replicated()
            .field("mesh", &MeshRenderer::mesh)
            .field("material", &MeshRenderer::material)
            .field("cast_shadows", &MeshRenderer::cast_shadows);
    }
}

std::optional<CameraView> find_camera(world::World& world) {
    std::optional<CameraView> found;
    world.each<const world::WorldTransform, const Camera>(
        [&](world::Entity entity, const world::WorldTransform& transform, const Camera& camera) {
            if (found || !camera.active) {
                return;
            }
            found = CameraView{.position = transform.position(),
                               .rotation = orthonormal(transform.value.linear),
                               .camera = camera};
            if (const PostProcess* post = entity.get<PostProcess>()) {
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
