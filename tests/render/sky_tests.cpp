#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

import ngine.core;
import ngine.math;
import ngine.render;
import ngine.scene;

// Nebel und Umgebungslicht als sphärische Harmonische (R6.4), ohne GPU; Uhr, Sonne und Mond prüft
// tests/scene/sky_tests.cpp, die Bilder sky_gpu_tests.cpp über lavapipe.

using namespace ngine;
using namespace ngine::render;
using namespace ngine::scene;
using Catch::Approx;
using math::Vec3;

namespace {

constexpr f32 pi = std::numbers::pi_v<f32>;

} // namespace

TEST_CASE("Night fog lies low, peaks at dawn and is gone by noon", "[render][sky]") {
    const Atmosphere air{.fog_density = 0.01f, .fog_height = 20.0f, .fog_falloff = 0.1f};
    CHECK(morning_fog_factor(6.5) == Approx(1.0f));
    CHECK(morning_fog_factor(12.0) == 0.0f);
    CHECK(morning_fog_factor(19.0) == 0.0f);
    CHECK(morning_fog_factor(8.0) > 0.0f);
    // Er wächst über die Nacht, ohne Sprung um Mitternacht.
    CHECK(morning_fog_factor(22.0) > 0.0f);
    CHECK(morning_fog_factor(2.0) > morning_fog_factor(22.0));
    CHECK(morning_fog_factor(2.0) < 1.0f);
    CHECK(morning_fog_factor(23.999) == Approx(morning_fog_factor(0.0)).margin(1e-3f));
    // Unter fog_height gleich dicht, darüber exponentiell dünner.
    CHECK(fog_density(air, 12.0, 0.0f) == Approx(0.01f));
    CHECK(fog_density(air, 12.0, 20.0f) == Approx(0.01f));
    CHECK(fog_density(air, 12.0, 30.0f) == Approx(0.01f * std::exp(-1.0f)));
    // Morgens fünfmal so dicht (morning_fog 4).
    CHECK(fog_density(air, 6.5, 0.0f) == Approx(0.05f));
    // Ausgeschaltet: kein Nebel.
    Atmosphere off = air;
    off.fog = false;
    CHECK(fog_density(off, 6.5, 0.0f) == 0.0f);
}

TEST_CASE("Closed-form fog optical depth matches a numeric integral", "[render][sky]") {
    const Atmosphere air{.fog_density = 0.02f, .fog_height = 0.0f, .fog_falloff = 0.08f};
    struct Path {
        f32 height;
        f32 dir_y;
        f32 length;
    };
    // Wege über fog_height: aufwärts, waagrecht und leicht abwärts.
    for (const Path path : {Path{5.0f, 0.3f, 100.0f}, Path{10.0f, 0.0f, 200.0f},
                            Path{30.0f, -0.1f, 150.0f}, Path{2.0f, 0.9f, 1000.0f}}) {
        constexpr u32 steps = 20000;
        f64 sum = 0.0;
        for (u32 i = 0; i < steps; ++i) {
            const f32 t = (static_cast<f32>(i) + 0.5f) / steps * path.length;
            sum += fog_density(air, 12.0, path.height + path.dir_y * t);
        }
        const auto numeric = static_cast<f32>(sum * path.length / steps);
        INFO("Height " << path.height << ", slope " << path.dir_y);
        CHECK(fog_optical_depth(air, 12.0, path.height, path.dir_y, path.length) ==
              Approx(numeric).epsilon(0.01));
    }
    // Abwärts in den Nebel hinein wächst die Dichte nicht über die unter fog_height hinaus.
    const f32 down = fog_optical_depth(air, 12.0, 20.0f, -0.5f, 200.0f);
    CHECK(down <= fog_density(air, 12.0, 0.0f) * 200.0f + 1e-4f);
}

TEST_CASE("Henyey-Greenstein phase integrates to one and scatters forward", "[render][sky]") {
    for (const f32 g : {0.0f, 0.5f, 0.8f}) {
        constexpr u32 steps = 4000;
        f64 sum = 0.0;
        for (u32 i = 0; i < steps; ++i) {
            const f32 mu = -1.0f + 2.0f * (static_cast<f32>(i) + 0.5f) / steps;
            sum += henyey_greenstein(mu, g) * 2.0 * pi * (2.0 / steps);
        }
        INFO("g = " << g);
        CHECK(sum == Approx(1.0).epsilon(0.01));
    }
    CHECK(henyey_greenstein(1.0f, 0.5f) > henyey_greenstein(-1.0f, 0.5f));
    CHECK(henyey_greenstein(0.3f, 0.0f) == Approx(1.0f / (4.0f * pi)));
}

TEST_CASE("Fog wisps stay in the world and drift with the wind", "[render][sky]") {
    Atmosphere atmosphere;
    atmosphere.fog_noise_size = 20.0f;
    atmosphere.fog_wind = {2.0f, 0.0f, -1.0f};
    const f64 period = 20.0 * 256.0;
    // Abstand zweier Versätze auf der Periode des Rauschens (kürzester Weg).
    const auto delta = [period](f32 a, f32 b) {
        f64 d = static_cast<f64>(a) - static_cast<f64>(b);
        d -= std::round(d / period) * period;
        return d;
    };
    const math::DVec3 camera{1.0e6 + 3.25, 120.0, -4.0e6};
    const Vec3 start = fog_noise_offset(atmosphere, camera, 100.0);
    // Die Kamera bewegt sich, die Schwaden nicht: Der Versatz wächst mit der Kamera, damit
    // kamerarelativ + Versatz für jeden Punkt der Welt gleich bleibt.
    const Vec3 moved = fog_noise_offset(atmosphere, camera + math::DVec3{5.0, -2.0, 7.5}, 100.0);
    CHECK(delta(moved.x, start.x) == Approx(5.0).margin(2e-3));
    CHECK(delta(moved.y, start.y) == Approx(-2.0).margin(2e-3));
    CHECK(delta(moved.z, start.z) == Approx(7.5).margin(2e-3));
    // Eine Sekunde später: Was an einem Punkt der Welt lag, liegt nun einen Windweg weiter. Der
    // Versatz rückt also gegen den Wind.
    const Vec3 later = fog_noise_offset(atmosphere, camera, 101.0);
    CHECK(delta(later.x, start.x) == Approx(-2.0).margin(2e-3));
    CHECK(delta(later.y, start.y) == Approx(0.0).margin(2e-3));
    CHECK(delta(later.z, start.z) == Approx(1.0).margin(2e-3));
    // Klein genug für f32 im Shader, auch nach langer Zeit fern vom Ursprung.
    const Vec3 late = fog_noise_offset(atmosphere, camera, 1.0e7);
    for (const f32 v : {late.x, late.y, late.z}) {
        CHECK(v >= 0.0f);
        CHECK(v <= static_cast<f32>(period));
    }
}

TEST_CASE("Fog grid spans one meter to the fog distance", "[render][sky]") {
    const ClusterGrid grid = fog_grid(160, 90, 64, 300.0f);
    CHECK(grid.x == 160);
    CHECK(grid.y == 90);
    CHECK(grid.z == 64);
    CHECK(grid.near == 1.0f);
    CHECK(grid.far == 300.0f);
    // Unsinnige Werte werden begrenzt.
    const ClusterGrid tiny = fog_grid(0, 0, 0, 0.5f);
    CHECK(tiny.x >= 1);
    CHECK(tiny.z >= 2);
    CHECK(tiny.far > tiny.near);

    // Lesen: nah die Mitte der ersten Schicht, fern die der letzten, dazwischen steigend.
    const f32 z = static_cast<f32>(grid.z);
    CHECK(fog_lookup_w(grid, 0.1f) == Approx(0.5f / z));
    CHECK(fog_lookup_w(grid, 1000.0f) == Approx(1.0f - 0.5f / z));
    f32 last = 0.0f;
    for (f32 depth = 1.0f; depth < 300.0f; depth *= 1.3f) {
        const f32 w = fog_lookup_w(grid, depth);
        CHECK(w >= last);
        last = w;
    }
    // Am Ende der Schicht k liest man Texel k (die Mitte seiner Koordinate).
    const f32 end_of_slice_10 = grid.near * std::pow(grid.far / grid.near, 11.0f / z);
    CHECK(fog_lookup_w(grid, end_of_slice_10) == Approx(10.5f / z).margin(1e-4f));
}

TEST_CASE("Spherical harmonics turn sky radiance into irradiance", "[render][sky]") {
    // Projektion einer Strahldichte auf die Basis, numerisch über die Kugel.
    const auto project = [](auto&& radiance) {
        Sh9 sh{};
        constexpr u32 n = 256;
        for (u32 j = 0; j < n; ++j) {
            const f32 theta = pi * (static_cast<f32>(j) + 0.5f) / n;
            for (u32 i = 0; i < 2 * n; ++i) {
                const f32 phi = 2.0f * pi * (static_cast<f32>(i) + 0.5f) / (2 * n);
                const Vec3 d{std::sin(theta) * std::cos(phi), std::cos(theta),
                             std::sin(theta) * std::sin(phi)};
                const f32 weight = std::sin(theta) * (pi / n) * (pi / n);
                const std::array<f32, 9> basis = sh_basis(d);
                const Vec3 value = radiance(d);
                for (usize k = 0; k < 9; ++k) {
                    sh[k] += value * (basis[k] * weight);
                }
            }
        }
        return sh;
    };
    // Gleichmäßiger Himmel mit Strahldichte L: Bestrahlung π·L in jeder Richtung.
    const Vec3 radiance{0.2f, 0.4f, 0.8f};
    const Sh9 constant = irradiance_sh(project([&](Vec3) { return radiance; }));
    for (const Vec3 n : {Vec3{0, 1, 0}, Vec3{0, -1, 0}, Vec3{1, 0, 0}, Vec3{0, 0.6f, 0.8f}}) {
        const Vec3 e = sh_evaluate(constant, n);
        CHECK(e.x == Approx(pi * radiance.x).epsilon(0.01));
        CHECK(e.z == Approx(pi * radiance.z).epsilon(0.01));
    }
    // Nur von oben (Strahldichte cos θ): oben 2π/3, unten fast nichts, auf der Seite dazwischen.
    const Sh9 above =
        irradiance_sh(project([](Vec3 d) { return Vec3{1.0f, 1.0f, 1.0f} * std::max(d.y, 0.0f); }));
    CHECK(sh_evaluate(above, {0, 1, 0}).x == Approx(2.0f * pi / 3.0f).epsilon(0.05));
    CHECK(std::abs(sh_evaluate(above, {0, -1, 0}).x) < 0.1f);
    const f32 side = sh_evaluate(above, {1, 0, 0}).x;
    CHECK(side > 0.5f);
    CHECK(side < 2.0f * pi / 3.0f);
}

TEST_CASE("Quality levels scale the fog grid", "[render][sky]") {
    const RenderSettings low = quality_settings(Quality::Low);
    const RenderSettings high = quality_settings(Quality::High);
    const RenderSettings ultra = quality_settings(Quality::Ultra);
    CHECK(high.fog_x == 160);
    CHECK(high.fog_y == 90);
    CHECK(high.fog_z == 64);
    CHECK(low.fog_x * low.fog_y * low.fog_z < high.fog_x * high.fog_y * high.fog_z);
    CHECK(ultra.fog_x * ultra.fog_y * ultra.fog_z > high.fog_x * high.fog_y * high.fog_z);
    CHECK(low.fog);
    CHECK(low.sky);
    CHECK(is_sky_pass("Fog Scatter"));
    CHECK(is_sky_pass("Fog Filter"));
    CHECK(is_sky_pass("Sky"));
    CHECK_FALSE(is_sky_pass("Bloom"));
}
