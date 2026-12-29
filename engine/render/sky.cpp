module;

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <string_view>

// Himmel und Nebel ohne GPU (R6.4): Dichte des Nebels, sein Gitter, sphärische Harmonische.
module ngine.render;

import ngine.core;
import ngine.math;
import ngine.scene;

namespace ngine::render {

namespace {

using math::Vec3;

constexpr f32 pi = std::numbers::pi_v<f32>;

f32 smoothstep(f32 edge0, f32 edge1, f32 x) noexcept {
    const f32 t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

} // namespace

f32 morning_fog_factor(f64 hours) noexcept {
    // Nebel der Nacht: wächst ab 20 Uhr, ist um 6:30 Uhr am dichtesten und gegen 10 Uhr fort.
    // Gezählt ab 20 Uhr, damit Mitternacht kein Sonderfall ist.
    const auto t = static_cast<f32>(scene::wrap_hours(hours - 20.0));
    const f32 rise = smoothstep(0.0f, 10.5f, t);
    const f32 fall = 1.0f - smoothstep(10.5f, 14.0f, t);
    return rise * fall;
}

f32 fog_density(const scene::Atmosphere& atmosphere, f64 hours, f32 height) noexcept {
    if (!atmosphere.fog) {
        return 0.0f;
    }
    const f32 base = std::max(atmosphere.fog_density, 0.0f) *
                     (1.0f + std::max(atmosphere.morning_fog, 0.0f) * morning_fog_factor(hours));
    const f32 above = std::max(height - atmosphere.fog_height, 0.0f);
    return base * std::exp(-std::max(atmosphere.fog_falloff, 0.0f) * above);
}

f32 fog_optical_depth(const scene::Atmosphere& atmosphere, f64 hours, f32 height, f32 dir_y,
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

math::Vec3 fog_noise_offset(const scene::Atmosphere& atmosphere, math::DVec3 camera,
                            f64 time) noexcept {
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
