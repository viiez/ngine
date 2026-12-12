module;

#include <algorithm>
#include <charconv>
#include <cmath>
#include <numbers>
#include <optional>
#include <string_view>
#include <system_error>

// Himmel, Tag-Nacht und Nebel ohne GPU (R6.4): Uhr, Stand von Sonne und Mond, Durchlässigkeit der
// Luft, Lichter der Himmelskörper, Dichte des Nebels, sphärische Harmonische.
module ngine.render;

import ngine.core;
import ngine.math;
import ngine.world;

namespace ngine::render {

namespace {

using math::Vec3;

constexpr f32 pi = std::numbers::pi_v<f32>;

// Neigung der Erdachse in Bogenmaß.
constexpr f32 axial_tilt = 23.44f * pi / 180.0f;

f32 smoothstep(f32 edge0, f32 edge1, f32 x) noexcept {
    const f32 t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Richtung eines Himmelskörpers mit Stundenwinkel hour_angle und Deklination declination für
// die Breite latitude, gedreht um north: x Osten, y oben, -z Norden.
Vec3 horizontal_direction(f32 hour_angle, f32 declination, f32 latitude, f32 north) noexcept {
    const f32 sin_lat = std::sin(latitude);
    const f32 cos_lat = std::cos(latitude);
    const f32 sin_dec = std::sin(declination);
    const f32 cos_dec = std::cos(declination);
    const f32 east = -cos_dec * std::sin(hour_angle);
    const f32 to_north = cos_lat * sin_dec - sin_lat * cos_dec * std::cos(hour_angle);
    const f32 up = sin_lat * sin_dec + cos_lat * cos_dec * std::cos(hour_angle);
    // Drehung um die Hochachse.
    const f32 c = std::cos(north);
    const f32 s = std::sin(north);
    const Vec3 local{east, up, -to_north};
    return math::normalize(Vec3{c * local.x + s * local.z, local.y, -s * local.x + c * local.z});
}

f32 declination_of(u32 day_of_year) noexcept {
    const f32 day = static_cast<f32>(std::clamp(day_of_year, 1u, 365u));
    return -axial_tilt * std::cos(2.0f * pi / 365.0f * (day + 10.0f));
}

f32 hour_angle_of(f64 hours) noexcept {
    return static_cast<f32>((wrap_hours(hours) - 12.0) / 12.0) * pi;
}

// Entfernung von einem Punkt im Abstand r vom Mittelpunkt mit Kosinus mu zur Hochachse bis zur
// Kugel mit Radius radius (nach außen), oder negativ ohne Schnitt.
f32 ray_to_sphere(f32 r, f32 mu, f32 radius) noexcept {
    const f32 discriminant = r * r * (mu * mu - 1.0f) + radius * radius;
    if (discriminant < 0.0f) {
        return -1.0f;
    }
    return -r * mu + std::sqrt(discriminant);
}

} // namespace

f64 wrap_hours(f64 hours) noexcept {
    f64 wrapped = std::fmod(hours, hours_per_day);
    if (wrapped < 0.0) {
        wrapped += hours_per_day;
    }
    return wrapped >= hours_per_day ? 0.0 : wrapped;
}

void advance_time_of_day(TimeOfDay& time, f64 seconds) noexcept {
    const f64 hours = time.hours + seconds * static_cast<f64>(time.speed) / 3600.0;
    const f64 days = std::floor(hours / hours_per_day);
    time.hours = wrap_hours(hours);
    if (days != 0.0) {
        const auto day =
            static_cast<i64>(std::clamp(time.day_of_year, 1u, 365u)) - 1 + static_cast<i64>(days);
        time.day_of_year = static_cast<u32>(((day % 365) + 365) % 365) + 1;
    }
}

std::optional<f64> parse_time_of_day(std::string_view text) noexcept {
    const auto parse = [](std::string_view part) -> std::optional<f64> {
        if (part.empty()) {
            return std::nullopt;
        }
        f64 value = 0.0;
        const auto [end, error] = std::from_chars(part.data(), part.data() + part.size(), value);
        if (error != std::errc{} || end != part.data() + part.size()) {
            return std::nullopt;
        }
        return value;
    };
    std::optional<f64> hours;
    if (const usize colon = text.find(':'); colon != std::string_view::npos) {
        const std::optional<f64> h = parse(text.substr(0, colon));
        const std::optional<f64> m = parse(text.substr(colon + 1));
        if (!h || !m || *m < 0.0 || *m >= 60.0 || *h != std::floor(*h)) {
            return std::nullopt;
        }
        hours = *h + *m / 60.0;
    } else {
        hours = parse(text);
    }
    if (!hours || *hours < 0.0 || *hours > hours_per_day) {
        return std::nullopt;
    }
    return wrap_hours(*hours);
}

Vec3 sun_direction(const TimeOfDay& time) noexcept {
    return horizontal_direction(hour_angle_of(time.hours), declination_of(time.day_of_year),
                                time.latitude, time.north);
}

Vec3 moon_direction(const TimeOfDay& time) noexcept {
    // Gegenüber der Sonne, um gut eine Stunde versetzt und mit umgekehrter Deklination, damit er
    // im Sommer tief und im Winter hoch steht wie der volle Mond.
    return horizontal_direction(hour_angle_of(time.hours) + pi - 0.3f,
                                -declination_of(time.day_of_year), time.latitude, time.north);
}

math::Mat3 star_rotation(const TimeOfDay& time) noexcept {
    // Himmelspol über dem Nordhorizont in Höhe der Breite; die Sterne drehen sich einmal am Tag
    // um ihn (Sternzeit genähert als Uhrzeit).
    const f32 angle = static_cast<f32>(wrap_hours(time.hours) / hours_per_day) * 2.0f * pi;
    const Vec3 pole = horizontal_direction(0.0f, pi * 0.5f, time.latitude, time.north);
    const math::Quat spin = math::angle_axis(-angle, pole);
    // Raum der Sterne: z zum Pol, x und y in der Ebene des Äquators.
    const Vec3 east = horizontal_direction(-pi * 0.5f, 0.0f, time.latitude, time.north);
    const Vec3 z = pole;
    const Vec3 x = math::normalize(east - z * math::dot(east, z));
    const Vec3 y = math::cross(z, x);
    return math::to_mat3(spin) * math::Mat3::from_columns(x, y, z);
}

Vec3 atmosphere_transmittance(const Atmosphere& atmosphere, f32 altitude, Vec3 direction) noexcept {
    const f32 bottom = std::max(atmosphere.planet_radius, 1.0f);
    const f32 top = bottom + std::max(atmosphere.atmosphere_height, 0.01f);
    const f32 r = std::clamp(bottom + altitude, bottom, top);
    // Unter dem Horizont zählt der Horizont (sonst fiele das Licht schlagartig auf null).
    const f32 horizon = -std::sqrt(std::max(1.0f - (bottom * bottom) / (r * r), 0.0f));
    const f32 mu = std::max(math::normalize(direction).y, horizon);
    const f32 length = std::max(ray_to_sphere(r, mu, top), 0.0f);
    constexpr u32 steps = 40;
    const f32 dt = length / static_cast<f32>(steps);
    Vec3 optical{};
    for (u32 i = 0; i < steps; ++i) {
        const f32 t = (static_cast<f32>(i) + 0.5f) * dt;
        const f32 height =
            std::sqrt(r * r + t * t + 2.0f * r * t * mu) - bottom; // Höhe über dem Meer in km
        const f32 rayleigh = std::exp(-height / std::max(atmosphere.rayleigh_height, 0.01f));
        const f32 mie = std::exp(-height / std::max(atmosphere.mie_height, 0.01f));
        const f32 ozone = std::max(0.0f, 1.0f - std::abs(height - 25.0f) / 15.0f);
        const Vec3 extinction =
            atmosphere.rayleigh_scattering * rayleigh +
            Vec3{1.0f, 1.0f, 1.0f} *
                ((atmosphere.mie_scattering + atmosphere.mie_absorption) * mie) +
            atmosphere.ozone_absorption * ozone;
        optical += extinction * (dt * 1.0e-3f);
    }
    return {std::exp(-optical.x), std::exp(-optical.y), std::exp(-optical.z)};
}

SkyLights sky_lights(const TimeOfDay& time, const Atmosphere& atmosphere, f32 altitude) noexcept {
    SkyLights lights;
    lights.to_sun = sun_direction(time);
    lights.to_moon = moon_direction(time);
    // Die Sonne verschwindet weich hinter dem Horizont; der Mond leuchtet erst, wenn die Sonne
    // ein Stück darunter steht. Dazwischen leuchtet keiner von beiden, so wechselt der Schatten
    // ohne Sprung.
    const f32 sun_fade = smoothstep(-0.02f, 0.03f, lights.to_sun.y);
    const f32 night = 1.0f - smoothstep(-0.12f, -0.05f, lights.to_sun.y);
    const f32 moon_fade = smoothstep(-0.02f, 0.03f, lights.to_moon.y) * night;
    lights.sun_radiance = atmosphere.sun_color *
                          atmosphere_transmittance(atmosphere, altitude, lights.to_sun) *
                          (atmosphere.sun_intensity * sun_fade);
    lights.moon_radiance = atmosphere.moon_color *
                           atmosphere_transmittance(atmosphere, altitude, lights.to_moon) *
                           (atmosphere.moon_intensity * moon_fade);
    lights.sun_active = sun_fade > 0.0f;
    lights.moon_active = !lights.sun_active && moon_fade > 0.0f;
    return lights;
}

std::optional<SkySetup> find_sky(world::World& world) {
    std::optional<TimeOfDay> time;
    std::optional<Atmosphere> atmosphere;
    world.each<const TimeOfDay>([&](const TimeOfDay& found) {
        if (!time) {
            time = found;
        }
    });
    world.each<const Atmosphere>([&](const Atmosphere& found) {
        if (!atmosphere) {
            atmosphere = found;
        }
    });
    if (!time || !atmosphere) {
        return std::nullopt;
    }
    return SkySetup{.time = *time, .atmosphere = *atmosphere};
}

void apply_time_of_day(world::World& world) {
    const std::optional<SkySetup> sky = find_sky(world);
    if (!sky) {
        return;
    }
    // Lichter stehen am Boden der Szene (Höhe des Meeres); die Höhe der Kamera zählt erst für den
    // Himmel im Renderer.
    const SkyLights lights = sky_lights(sky->time, sky->atmosphere);
    world.each<const Celestial, world::Transform, DirectionalLight>(
        [&](world::Entity entity, const Celestial& celestial, world::Transform& transform,
            DirectionalLight& light) {
            const bool sun = celestial.body == CelestialBody::Sun;
            const Vec3 to_light = sun ? lights.to_sun : lights.to_moon;
            const Vec3 radiance = sun ? lights.sun_radiance : lights.moon_radiance;
            const bool active = sun ? lights.sun_active : lights.moon_active;
            // Licht leuchtet entlang -z; oben ist +y, außer das Licht steht fast senkrecht.
            const Vec3 up =
                std::abs(to_light.y) > 0.99f ? Vec3{0.0f, 0.0f, -1.0f} : Vec3{0.0f, 1.0f, 0.0f};
            const math::Quat rotation = math::look_rotation(-to_light, up);
            const f32 peak = std::max({radiance.x, radiance.y, radiance.z});
            const Vec3 color = peak > 0.0f ? radiance / peak : Vec3{1.0f, 1.0f, 1.0f};
            const bool changed =
                transform.rotation.x != rotation.x || transform.rotation.y != rotation.y ||
                transform.rotation.z != rotation.z || transform.rotation.w != rotation.w ||
                light.intensity != peak || light.active != active || light.color.x != color.x ||
                light.color.y != color.y || light.color.z != color.z;
            if (!changed) {
                return;
            }
            transform.rotation = rotation;
            light.color = color;
            light.intensity = peak;
            light.active = active;
            entity.modified<world::Transform>();
            entity.modified<DirectionalLight>();
        });
}

world::Entity create_sky(world::World& world, const TimeOfDay& time, const Atmosphere& atmosphere) {
    world::Entity sky = world.create("Himmel");
    sky.set(time).set(atmosphere);
    world.create("Sonne")
        .set(world::Transform{})
        .set(DirectionalLight{})
        .set(Celestial{.body = CelestialBody::Sun});
    world.create("Mond")
        .set(world::Transform{})
        .set(DirectionalLight{.active = false})
        .set(Celestial{.body = CelestialBody::Moon});
    apply_time_of_day(world);
    return sky;
}

bool set_time_of_day(world::World& world, std::optional<f64> hours, std::optional<f32> speed) {
    bool found = false;
    world.each<TimeOfDay>([&](world::Entity entity, TimeOfDay& time) {
        if (found) {
            return;
        }
        found = true;
        if (hours) {
            time.hours = wrap_hours(*hours);
        }
        if (speed) {
            time.speed = *speed;
        }
        entity.modified<TimeOfDay>();
    });
    if (found) {
        apply_time_of_day(world);
    }
    return found;
}

void TimeOfDayFollower::follow(world::World& world, u32 last_tick, f64 render_tick, f64 tick_rate) {
    world.each<TimeOfDay>([&](world::Entity, TimeOfDay& time) {
        if (!known_ || time.hours != written_) {
            server_hours_ = time.hours;
            server_tick_ = last_tick;
            known_ = true;
        }
        const f64 seconds = (render_tick - static_cast<f64>(server_tick_)) / tick_rate;
        const f64 shown =
            wrap_hours(server_hours_ + static_cast<f64>(time.speed) * seconds / 3600.0);
        // Nur die Anzeige: Die Komponente gilt als vom Server gesetzt, nicht als geändert.
        time.hours = shown;
        written_ = shown;
    });
}

void TimeOfDayFollower::reset() noexcept {
    known_ = false;
}

f32 morning_fog_factor(f64 hours) noexcept {
    // Nebel der Nacht: wächst ab 20 Uhr, ist um 6:30 Uhr am dichtesten und gegen 10 Uhr fort.
    // Gezählt ab 20 Uhr, damit Mitternacht kein Sonderfall ist.
    const auto t = static_cast<f32>(wrap_hours(hours - 20.0));
    const f32 rise = smoothstep(0.0f, 10.5f, t);
    const f32 fall = 1.0f - smoothstep(10.5f, 14.0f, t);
    return rise * fall;
}

f32 fog_density(const Atmosphere& atmosphere, f64 hours, f32 height) noexcept {
    if (!atmosphere.fog) {
        return 0.0f;
    }
    const f32 base = std::max(atmosphere.fog_density, 0.0f) *
                     (1.0f + std::max(atmosphere.morning_fog, 0.0f) * morning_fog_factor(hours));
    const f32 above = std::max(height - atmosphere.fog_height, 0.0f);
    return base * std::exp(-std::max(atmosphere.fog_falloff, 0.0f) * above);
}

f32 fog_optical_depth(const Atmosphere& atmosphere, f64 hours, f32 height, f32 dir_y,
                      f32 length) noexcept {
    // Geschlossen nur für die Höhe ab der Kamera; unter fog_height ist die Dichte gekappt. Das ist
    // dieselbe Näherung wie im Shader: Dichte an der Kamera mal Weg mal Abfall entlang des Wegs.
    const f32 start = fog_density(atmosphere, hours, height);
    const f32 k = std::max(atmosphere.fog_falloff, 0.0f) * dir_y * length;
    const f32 factor = std::abs(k) < 1.0e-4f ? 1.0f - 0.5f * k : (1.0f - std::exp(-k)) / k;
    // Abwärts bleibt die Dichte unter fog_height gleich: nicht über die Kappe hinaus wachsen.
    const f32 cap = fog_density(atmosphere, hours, atmosphere.fog_height);
    return std::min(start * length * factor, cap * length);
}

math::Vec3 fog_noise_offset(const Atmosphere& atmosphere, math::DVec3 camera, f64 time) noexcept {
    // Eine Schwade bei x liegt nach t Sekunden bei x + Wind · t: Das Rauschen dort ist das von x,
    // also rückt der Versatz gegen den Wind.
    const f64 size = std::max(static_cast<f64>(atmosphere.fog_noise_size), 0.1);
    const math::DVec3 drift = camera - math::to_f64(atmosphere.fog_wind) * time;
    const f64 period = size * 256.0;
    const auto wrap = [period](f64 v) {
        return static_cast<f32>(v - std::floor(v / period) * period);
    };
    return {wrap(drift.x), wrap(drift.y), wrap(drift.z)};
}

f32 henyey_greenstein(f32 cos_theta, f32 g) noexcept {
    const f32 g2 = g * g;
    const f32 denominator = 1.0f + g2 - 2.0f * g * cos_theta;
    return (1.0f - g2) / (4.0f * pi * denominator * std::sqrt(std::max(denominator, 1.0e-6f)));
}

ClusterGrid fog_grid(u32 x, u32 y, u32 z, f32 distance) noexcept {
    return ClusterGrid{.x = std::clamp(x, 1u, 256u),
                       .y = std::clamp(y, 1u, 256u),
                       .z = std::clamp(z, 2u, 256u),
                       .near = 1.0f,
                       .far = std::max(distance, 2.0f)};
}

f32 fog_lookup_w(const ClusterGrid& grid, f32 depth) noexcept {
    const f32 z = static_cast<f32>(grid.z);
    const f32 slice =
        std::log(std::max(depth, grid.near) / grid.near) * z / std::log(grid.far / grid.near);
    return std::clamp((slice - 0.5f) / z, 0.5f / z, 1.0f - 0.5f / z);
}

std::array<f32, 9> sh_basis(Vec3 d) noexcept {
    return {0.282095f,
            0.488603f * d.y,
            0.488603f * d.z,
            0.488603f * d.x,
            1.092548f * d.x * d.y,
            1.092548f * d.y * d.z,
            0.315392f * (3.0f * d.z * d.z - 1.0f),
            1.092548f * d.x * d.z,
            0.546274f * (d.x * d.x - d.y * d.y)};
}

Sh9 irradiance_sh(const Sh9& radiance) noexcept {
    // Faltung mit dem Kosinus: Grad 0 mal π, Grad 1 mal 2π/3, Grad 2 mal π/4.
    constexpr std::array<f32, 9> bands{
        pi,        2.0f * pi / 3.0f, 2.0f * pi / 3.0f, 2.0f * pi / 3.0f, pi / 4.0f,
        pi / 4.0f, pi / 4.0f,        pi / 4.0f,        pi / 4.0f};
    Sh9 result{};
    for (usize i = 0; i < 9; ++i) {
        result[i] = radiance[i] * bands[i];
    }
    return result;
}

Vec3 sh_evaluate(const Sh9& coefficients, Vec3 direction) noexcept {
    const std::array<f32, 9> basis = sh_basis(direction);
    Vec3 sum{};
    for (usize i = 0; i < 9; ++i) {
        sum += coefficients[i] * basis[i];
    }
    return sum;
}

bool is_sky_pass(std::string_view name) {
    return std::ranges::find(sky_pass_names, name) != sky_pass_names.end();
}

} // namespace ngine::render
