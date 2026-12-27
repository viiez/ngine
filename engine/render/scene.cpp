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
    world::register_terrain_types(types);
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
    if (types.find<asset::AssetRef>() == nullptr) {
        types.add<asset::AssetRef>("AssetRef")
            .field("asset", &asset::AssetRef::asset)
            .hint(reflect::Hint::Asset)
            .field("index", &asset::AssetRef::index);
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
            .hint(reflect::Hint::Color)
            .field("focus_distance", &PostProcess::focus_distance)
            .range(0.05, 1000.0, 0.05)
            .field("focus_range", &PostProcess::focus_range)
            .range(0.0, 1000.0, 0.05)
            .field("dof_blur", &PostProcess::dof_blur)
            .range(0.0, 0.05, 0.0005)
            .field("motion_blur", &PostProcess::motion_blur)
            .range(0.0, 1.0, 0.01)
            .field("vignette", &PostProcess::vignette)
            .range(0.0, 1.0, 0.01)
            .field("film_grain", &PostProcess::film_grain)
            .range(0.0, 1.0, 0.01)
            .field("chromatic_aberration", &PostProcess::chromatic_aberration)
            .range(0.0, 1.0, 0.01)
            .field("lens_dirt", &PostProcess::lens_dirt)
            .range(0.0, 1.0, 0.01)
            .field("lens_flare", &PostProcess::lens_flare)
            .range(0.0, 1.0, 0.01);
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
            .range(0.0, 1.0, 0.01)
            .field("ies", &PointLight::ies);
    }
    // Lichtmasken (R6.8).
    if (types.find<LightCookie>() == nullptr) {
        types.add<LightCookie>("LightCookie")
            .value("None", LightCookie::None)
            .value("Flashlight", LightCookie::Flashlight)
            .value("Window", LightCookie::Window)
            .value("Leaves", LightCookie::Leaves);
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
            .range(0.0, 1.0, 0.01)
            .field("cookie", &SpotLight::cookie)
            .field("cookie_texture", &SpotLight::cookie_texture)
            .field("ies", &SpotLight::ies);
    }
    // Partikel und Decals (R6.8): Emitter und Decals gehen an die Clients, die Partikel nicht.
    if (types.find<ParticleShape>() == nullptr) {
        types.add<ParticleShape>("ParticleShape")
            .value("Glow", ParticleShape::Glow)
            .value("Flame", ParticleShape::Flame)
            .value("Smoke", ParticleShape::Smoke)
            .value("Spark", ParticleShape::Spark)
            .value("Dust", ParticleShape::Dust);
    }
    if (types.find<ParticleEmitter>() == nullptr) {
        types.add<ParticleEmitter>("ParticleEmitter")
            .replicated()
            .field("active", &ParticleEmitter::active)
            .field("shape", &ParticleEmitter::shape)
            .field("rate", &ParticleEmitter::rate)
            .range(0.0, 10000.0, 0.5)
            .field("burst", &ParticleEmitter::burst)
            .range(0.0, 10000.0, 1.0)
            .field("lifetime", &ParticleEmitter::lifetime)
            .range(0.01, 60.0, 0.05)
            .field("lifetime_spread", &ParticleEmitter::lifetime_spread)
            .range(0.0, 1.0, 0.01)
            .field("speed", &ParticleEmitter::speed)
            .range(0.0, 100.0, 0.05)
            .field("speed_spread", &ParticleEmitter::speed_spread)
            .range(0.0, 1.0, 0.01)
            .field("spread_angle", &ParticleEmitter::spread_angle)
            .hint(reflect::Hint::Angle)
            .range(0.0, 3.14159265358979, 0.005)
            .field("radius", &ParticleEmitter::radius)
            .range(0.0, 100.0, 0.01)
            .field("size_start", &ParticleEmitter::size_start)
            .range(0.001, 100.0, 0.01)
            .field("size_end", &ParticleEmitter::size_end)
            .range(0.001, 100.0, 0.01)
            .field("spin", &ParticleEmitter::spin)
            .range(0.0, 20.0, 0.05)
            .field("color_start", &ParticleEmitter::color_start)
            .hint(reflect::Hint::Color)
            .field("alpha_start", &ParticleEmitter::alpha_start)
            .range(0.0, 1.0, 0.01)
            .field("color_end", &ParticleEmitter::color_end)
            .hint(reflect::Hint::Color)
            .field("alpha_end", &ParticleEmitter::alpha_end)
            .range(0.0, 1.0, 0.01)
            .field("fade_in", &ParticleEmitter::fade_in)
            .range(0.0, 1.0, 0.01)
            .field("fade_out", &ParticleEmitter::fade_out)
            .range(0.0, 1.0, 0.01)
            .field("emissive", &ParticleEmitter::emissive)
            .range(0.0, 1000.0, 0.1)
            .field("additive", &ParticleEmitter::additive)
            .field("gravity", &ParticleEmitter::gravity)
            .range(-100.0, 100.0, 0.05)
            .field("drag", &ParticleEmitter::drag)
            .range(0.0, 20.0, 0.05)
            .field("wind", &ParticleEmitter::wind)
            .range(0.0, 2.0, 0.01)
            .field("turbulence", &ParticleEmitter::turbulence)
            .range(0.0, 20.0, 0.05)
            .field("soft_distance", &ParticleEmitter::soft_distance)
            .range(0.0, 10.0, 0.01)
            .field("light_color", &ParticleEmitter::light_color)
            .hint(reflect::Hint::Color)
            .field("light_intensity", &ParticleEmitter::light_intensity)
            .range(0.0, 100000.0, 0.1)
            .field("light_range", &ParticleEmitter::light_range)
            .range(0.0, 1000.0, 0.05)
            .field("light_flicker", &ParticleEmitter::light_flicker)
            .range(0.0, 1.0, 0.01);
    }
    if (types.find<DecalShape>() == nullptr) {
        types.add<DecalShape>("DecalShape")
            .value("Blood", DecalShape::Blood)
            .value("BloodDrops", DecalShape::BloodDrops)
            .value("Footprint", DecalShape::Footprint)
            .value("Symbol", DecalShape::Symbol)
            .value("Scorch", DecalShape::Scorch);
    }
    if (types.find<Decal>() == nullptr) {
        types.add<Decal>("Decal")
            .replicated()
            .field("active", &Decal::active)
            .field("shape", &Decal::shape)
            .field("size", &Decal::size)
            .field("color", &Decal::color)
            .hint(reflect::Hint::Color)
            .field("opacity", &Decal::opacity)
            .range(0.0, 1.0, 0.01)
            .field("roughness", &Decal::roughness)
            .range(-1.0, 1.0, 0.01)
            .field("angle_fade", &Decal::angle_fade)
            .hint(reflect::Hint::Angle)
            .range(0.0, 3.14159265358979, 0.005)
            .field("rotation", &Decal::rotation)
            .hint(reflect::Hint::Angle);
    }
    // Himmel, Tag-Nacht und Nebel (R6.4): Uhrzeit, Atmosphäre und welches DirectionalLight Sonne
    // oder Mond ist. Alle drei gehen an die Clients; die Uhr zählt nur der Server.
    if (types.find<TimeOfDay>() == nullptr) {
        types.add<TimeOfDay>("TimeOfDay")
            .replicated()
            .field("hours", &TimeOfDay::hours)
            .range(0.0, 24.0, 0.01)
            .field("speed", &TimeOfDay::speed)
            .range(0.0, 100000.0, 1.0)
            .field("day_of_year", &TimeOfDay::day_of_year)
            .range(1.0, 365.0, 1.0)
            .field("latitude", &TimeOfDay::latitude)
            .hint(reflect::Hint::Angle)
            .range(-1.5707963267948966, 1.5707963267948966, 0.005)
            .field("north", &TimeOfDay::north)
            .hint(reflect::Hint::Angle);
    }
    if (types.find<Atmosphere>() == nullptr) {
        types.add<Atmosphere>("Atmosphere")
            .replicated()
            .field("sun_intensity", &Atmosphere::sun_intensity)
            .range(0.0, 1000.0, 0.05)
            .field("sun_color", &Atmosphere::sun_color)
            .hint(reflect::Hint::Color)
            .field("moon_intensity", &Atmosphere::moon_intensity)
            .range(0.0, 10.0, 0.001)
            .field("moon_color", &Atmosphere::moon_color)
            .hint(reflect::Hint::Color)
            .field("star_brightness", &Atmosphere::star_brightness)
            .range(0.0, 10.0, 0.001)
            .field("min_ambient", &Atmosphere::min_ambient)
            .range(0.0, 1.0, 0.0001)
            .field("planet_radius", &Atmosphere::planet_radius)
            .range(100.0, 100000.0, 1.0)
            .field("atmosphere_height", &Atmosphere::atmosphere_height)
            .range(1.0, 1000.0, 0.5)
            .field("rayleigh_scattering", &Atmosphere::rayleigh_scattering)
            .field("rayleigh_height", &Atmosphere::rayleigh_height)
            .range(0.01, 100.0, 0.05)
            .field("mie_scattering", &Atmosphere::mie_scattering)
            .range(0.0, 1000.0, 0.05)
            .field("mie_absorption", &Atmosphere::mie_absorption)
            .range(0.0, 1000.0, 0.05)
            .field("mie_height", &Atmosphere::mie_height)
            .range(0.01, 100.0, 0.05)
            .field("mie_anisotropy", &Atmosphere::mie_anisotropy)
            .range(-0.99, 0.99, 0.01)
            .field("ozone_absorption", &Atmosphere::ozone_absorption)
            .field("ground_albedo", &Atmosphere::ground_albedo)
            .hint(reflect::Hint::Color)
            .field("sea_level", &Atmosphere::sea_level)
            .field("aerial_perspective", &Atmosphere::aerial_perspective)
            .field("fog", &Atmosphere::fog)
            .field("fog_density", &Atmosphere::fog_density)
            .range(0.0, 1.0, 0.0005)
            .field("fog_height", &Atmosphere::fog_height)
            .field("fog_falloff", &Atmosphere::fog_falloff)
            .range(0.0, 10.0, 0.005)
            .field("morning_fog", &Atmosphere::morning_fog)
            .range(0.0, 100.0, 0.1)
            .field("fog_noise", &Atmosphere::fog_noise)
            .range(0.0, 1.0, 0.01)
            .field("fog_noise_size", &Atmosphere::fog_noise_size)
            .range(0.1, 1000.0, 0.1)
            .field("fog_wind", &Atmosphere::fog_wind)
            .field("fog_albedo", &Atmosphere::fog_albedo)
            .hint(reflect::Hint::Color)
            .field("fog_anisotropy", &Atmosphere::fog_anisotropy)
            .range(-0.95, 0.95, 0.01)
            .field("fog_distance", &Atmosphere::fog_distance)
            .range(10.0, 5000.0, 1.0);
    }
    // Wind (R6.5): biegt Pflanzen und schiebt den Nebel; geht an die Clients wie die Tageszeit.
    if (types.find<Wind>() == nullptr) {
        types.add<Wind>("Wind")
            .replicated()
            .field("direction", &Wind::direction)
            .field("speed", &Wind::speed)
            .range(0.0, 60.0, 0.05)
            .field("gusts", &Wind::gusts)
            .range(0.0, 1.0, 0.01)
            .field("gust_size", &Wind::gust_size)
            .range(0.1, 1000.0, 0.5);
    }
    if (types.find<CelestialBody>() == nullptr) {
        types.add<CelestialBody>("CelestialBody")
            .value("Sun", CelestialBody::Sun)
            .value("Moon", CelestialBody::Moon);
    }
    if (types.find<Celestial>() == nullptr) {
        types.add<Celestial>("Celestial").replicated().field("body", &Celestial::body);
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
