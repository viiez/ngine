#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

import ngine.core;
import ngine.math;
import ngine.reflect;
import ngine.world;
import ngine.scene;
import ngine.render;

// Himmel, Tag-Nacht und Nebel (R6.4): Uhr, Sonne und Mond, Durchlässigkeit der Luft, Nebel,
// Umgebungslicht als sphärische Harmonische und das Glätten der Uhr auf Clients. Alles ohne GPU;
// die Bilder prüft sky_gpu_tests.cpp über lavapipe.

using namespace ngine;
using namespace ngine::render;
using Catch::Approx;
using math::Vec3;

namespace {

constexpr f32 pi = std::numbers::pi_v<f32>;

reflect::TypeRegistry make_types() {
    reflect::TypeRegistry types;
    scene::register_types(types);
    render::register_types(types);
    return types;
}

f32 degrees(f32 radians) {
    return radians * 180.0f / pi;
}

// Richtung, in die ein Licht leuchtet (lokale -z-Achse).
Vec3 shine_direction(const world::Transform& transform) {
    return transform.rotation * Vec3{0.0f, 0.0f, -1.0f};
}

f32 peak(Vec3 v) {
    return std::max({v.x, v.y, v.z});
}

} // namespace

TEST_CASE("Sun rises in the east, stands south at noon and sets in the west", "[render][sky]") {
    // Sommeranfang auf 50 Grad Nord: mittags 90 - 50 + 23,44 = 63,44 Grad hoch.
    const TimeOfDay noon{.hours = 12.0, .day_of_year = 172};
    const Vec3 sun = sun_direction(noon);
    CHECK(math::length(sun) == Approx(1.0f).margin(1e-5f));
    CHECK(degrees(std::asin(sun.y)) == Approx(63.44f).margin(0.3f));
    // Süden ist +z (Norden bei -z), Osten +x.
    CHECK(sun.z > 0.4f);
    CHECK(std::abs(sun.x) < 1e-4f);

    const Vec3 morning = sun_direction(TimeOfDay{.hours = 6.0, .day_of_year = 172});
    const Vec3 evening = sun_direction(TimeOfDay{.hours = 18.0, .day_of_year = 172});
    CHECK(morning.x > 0.5f);
    CHECK(evening.x < -0.5f);
    // Im Sommer geht die Sonne vor 6 Uhr auf und nach 18 Uhr unter.
    CHECK(morning.y > 0.0f);
    CHECK(evening.y > 0.0f);
    CHECK(sun_direction(TimeOfDay{.hours = 0.0, .day_of_year = 172}).y < -0.2f);

    // Im Winter steht sie mittags 47 Grad tiefer.
    const Vec3 winter = sun_direction(TimeOfDay{.hours = 12.0, .day_of_year = 355});
    CHECK(degrees(std::asin(winter.y)) == Approx(16.56f).margin(0.5f));

    // north dreht die Himmelsrichtungen um die Hochachse; die Höhe bleibt.
    const Vec3 turned =
        sun_direction(TimeOfDay{.hours = 12.0, .day_of_year = 172, .north = pi * 0.5f});
    CHECK(turned.y == Approx(sun.y).margin(1e-5f));
    CHECK(std::abs(turned.x * sun.x + turned.z * sun.z) < 1e-4f);
}

TEST_CASE("Moon stands roughly opposite the sun", "[render][sky]") {
    for (const f64 hours : {0.0, 6.0, 12.0, 18.0}) {
        const TimeOfDay time{.hours = hours};
        INFO(hours << " h");
        CHECK(math::dot(sun_direction(time), moon_direction(time)) < -0.7f);
        CHECK(math::length(moon_direction(time)) == Approx(1.0f).margin(1e-5f));
    }
    // Die Sterne drehen sich mit: eine Drehung ohne Verzerrung.
    const math::Mat3 stars = star_rotation(TimeOfDay{.hours = 3.0});
    for (u32 i = 0; i < 3; ++i) {
        CHECK(math::length(stars[i]) == Approx(1.0f).margin(1e-5f));
    }
    CHECK(std::abs(math::dot(stars[0], stars[1])) < 1e-5f);
}

TEST_CASE("Time of day advances, wraps at midnight and counts days", "[render][sky]") {
    TimeOfDay time{.hours = 23.5, .speed = 3600.0f, .day_of_year = 364};
    advance_time_of_day(time, 1.0);
    CHECK(time.hours == Approx(0.5));
    CHECK(time.day_of_year == 365);
    advance_time_of_day(time, 24.0);
    CHECK(time.hours == Approx(0.5));
    CHECK(time.day_of_year == 1);
    // Tempo 0 steht still.
    TimeOfDay still{.hours = 8.0};
    advance_time_of_day(still, 100.0);
    CHECK(still.hours == 8.0);
    CHECK(wrap_hours(-1.0) == Approx(23.0));
    CHECK(wrap_hours(49.0) == Approx(1.0));
}

TEST_CASE("Time of day is parsed from text", "[render][sky]") {
    CHECK(parse_time_of_day("18:30") == 18.5);
    CHECK(parse_time_of_day("6") == 6.0);
    CHECK(parse_time_of_day("6.5") == 6.5);
    CHECK(parse_time_of_day("0:15") == 0.25);
    CHECK_FALSE(parse_time_of_day("25"));
    CHECK_FALSE(parse_time_of_day("7:75"));
    CHECK_FALSE(parse_time_of_day("in the evening"));
    CHECK_FALSE(parse_time_of_day(""));
}

TEST_CASE("Atmosphere lets less and redder light through at the horizon", "[render][sky]") {
    const Atmosphere air;
    const Vec3 zenith = atmosphere_transmittance(air, 0.0f, {0.0f, 1.0f, 0.0f});
    const Vec3 horizon =
        atmosphere_transmittance(air, 0.0f, math::normalize(Vec3{1.0f, 0.02f, 0.0f}));
    for (const Vec3 t : {zenith, horizon}) {
        CHECK(t.x > 0.0f);
        CHECK(t.x <= 1.0f);
        CHECK(t.z <= t.x);
    }
    CHECK(horizon.x < zenith.x);
    CHECK(horizon.z / horizon.x < zenith.z / zenith.x);
    // Mittags kommt der größte Teil durch (Rot gut 90 %).
    CHECK(zenith.x > 0.85f);
    // Weiter oben ist weniger Luft im Weg.
    const Vec3 high = atmosphere_transmittance(air, 5.0f, math::normalize(Vec3{1.0f, 0.02f, 0.0f}));
    CHECK(high.z > horizon.z);
}

TEST_CASE("Sun and moon never shine together and fade without jumps", "[render][sky]") {
    const Atmosphere air;
    // Ein Tag in Schritten von 30 Sekunden.
    constexpr u32 steps = 24 * 120;
    std::optional<SkyLights> previous;
    f32 sun_peak = 0.0f;
    f32 largest_step = 0.0f;
    bool sun_seen = false;
    bool moon_seen = false;
    for (u32 i = 0; i <= steps; ++i) {
        const TimeOfDay time{.hours = 24.0 * static_cast<f64>(i) / steps};
        const SkyLights lights = sky_lights(time, air);
        CHECK_FALSE((lights.sun_active && lights.moon_active));
        sun_seen = sun_seen || lights.sun_active;
        moon_seen = moon_seen || lights.moon_active;
        if (!lights.sun_active) {
            CHECK(peak(lights.sun_radiance) == 0.0f);
        }
        if (!lights.moon_active) {
            CHECK(peak(lights.moon_radiance) == 0.0f);
        }
        sun_peak = std::max(sun_peak, peak(lights.sun_radiance));
        if (previous) {
            largest_step = std::max(
                {largest_step, peak(math::abs(lights.sun_radiance - previous->sun_radiance)),
                 peak(math::abs(lights.moon_radiance - previous->moon_radiance))});
        }
        previous = lights;
    }
    CHECK(sun_seen);
    CHECK(moon_seen);
    // Kein Sprung: höchstens 2 % der hellsten Sonne in 30 Sekunden.
    INFO("Largest step " << largest_step << " at maximum " << sun_peak);
    CHECK(largest_step < sun_peak * 0.02f);
    // Mittags ist die Sonne an und fast so hell wie über der Luft, nachts nur der Mond.
    const SkyLights noon = sky_lights(TimeOfDay{.hours = 12.0}, air);
    CHECK(noon.sun_active);
    CHECK(peak(noon.sun_radiance) > air.sun_intensity * 0.8f);
    const SkyLights night = sky_lights(TimeOfDay{.hours = 0.5}, air);
    CHECK(night.moon_active);
    CHECK(peak(night.moon_radiance) <= air.moon_intensity);
}

TEST_CASE("Sun and moon lights follow the clock", "[render][sky]") {
    const auto types = make_types();
    world::World world{types};
    const world::Entity sky = create_sky(world, TimeOfDay{.hours = 12.0});
    world::Entity sun;
    world::Entity moon;
    world.each<const Celestial>([&](world::Entity entity, const Celestial& celestial) {
        (celestial.body == CelestialBody::Sun ? sun : moon) = entity;
    });
    REQUIRE(sun);
    REQUIRE(moon);
    CHECK(sun.get<DirectionalLight>()->active);
    CHECK_FALSE(moon.get<DirectionalLight>()->active);
    const Vec3 to_sun = sun_direction(*sky.get<TimeOfDay>());
    CHECK(math::near(shine_direction(*sun.get<world::Transform>()), -to_sun, 1e-4f));
    CHECK(sun.get<DirectionalLight>()->intensity > 2.0f);

    // Nachts leuchtet der Mond, die Sonne ist aus.
    CHECK(set_time_of_day(world, 0.5));
    CHECK_FALSE(sun.get<DirectionalLight>()->active);
    CHECK(moon.get<DirectionalLight>()->active);
    CHECK(moon.get<DirectionalLight>()->intensity < 0.1f);
    CHECK(math::near(shine_direction(*moon.get<world::Transform>()),
                     -moon_direction(*sky.get<TimeOfDay>()), 1e-4f));

    // Das Tempo allein ändert die Uhrzeit nicht.
    CHECK(set_time_of_day(world, std::nullopt, 60.0f));
    CHECK(sky.get<TimeOfDay>()->hours == 0.5);
    CHECK(sky.get<TimeOfDay>()->speed == 60.0f);

    // Ohne Himmel gibt es nichts zu stellen.
    world::World empty{types};
    CHECK_FALSE(set_time_of_day(empty, 12.0));
    CHECK_FALSE(find_sky(empty));
}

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

TEST_CASE("Clients follow the time of day smoothly between snapshots", "[render][sky]") {
    const auto types = make_types();
    world::World world{types};
    // Zeitraffer: eine Spielstunde je echter Sekunde, 30 Schnappschüsse je Sekunde.
    world::Entity sky = world.create("Sky");
    sky.set(TimeOfDay{.hours = 10.0, .speed = 3600.0f});
    constexpr f64 rate = 30.0;
    TimeOfDayFollower follower;
    // Der Server stand bei Tick 30 auf 10 Uhr; gezeichnet wird 3 Ticks dahinter.
    follower.follow(world, 30, 27.0, rate);
    CHECK(sky.get<TimeOfDay>()->hours == Approx(10.0 - 0.1));
    // Ein Bild später ohne neuen Schnappschuss: die Uhr läuft weiter.
    follower.follow(world, 30, 28.0, rate);
    const f64 before = sky.get<TimeOfDay>()->hours;
    CHECK(before == Approx(10.0 - 2.0 / 30.0));
    // Ein neuer Stand kommt (Tick 31, eine dreißigstel Stunde später): kein Sprung.
    TimeOfDay update = *sky.get<TimeOfDay>();
    update.hours = 10.0 + 1.0 / 30.0;
    sky.set(update);
    follower.follow(world, 31, 28.5, rate);
    CHECK(sky.get<TimeOfDay>()->hours == Approx(before + 0.5 / 30.0));

    // Über Mitternacht bleibt die Uhr in [0, 24).
    update.hours = 23.999;
    sky.set(update);
    follower.follow(world, 40, 41.0, rate);
    const f64 wrapped = sky.get<TimeOfDay>()->hours;
    CHECK(wrapped >= 0.0);
    CHECK(wrapped < 24.0);
    CHECK(wrapped == Approx(1.0 / 30.0 - 0.001).margin(1e-6));

    // Steht die Uhr still, zeigt der Client genau den Stand des Servers.
    update.hours = 15.5;
    update.speed = 0.0f;
    sky.set(update);
    follower.follow(world, 50, 47.0, rate);
    CHECK(sky.get<TimeOfDay>()->hours == 15.5);
}

TEST_CASE("Time of day and atmosphere are reflected, replicated and saved", "[render][sky]") {
    const auto types = make_types();
    for (const char* name : {"TimeOfDay", "Atmosphere", "Celestial"}) {
        const reflect::TypeInfo* info = types.find(name);
        REQUIRE(info != nullptr);
        CHECK(info->replicated);
    }
    const reflect::TypeInfo& time = types.get<TimeOfDay>();
    CHECK(std::ranges::any_of(time.fields,
                              [](const reflect::Field& f) { return f.name == "hours"; }));
    const reflect::TypeInfo& atmosphere = types.get<Atmosphere>();
    for (const char* field : {"fog_density", "fog_height", "rayleigh_scattering", "sun_intensity",
                              "min_ambient", "aerial_perspective"}) {
        INFO(field);
        CHECK(std::ranges::any_of(atmosphere.fields,
                                  [&](const reflect::Field& f) { return f.name == field; }));
    }

    // Szene speichern und laden: Uhrzeit, Nebel und Himmelskörper bleiben.
    world::World world{types};
    create_sky(world, TimeOfDay{.hours = 6.25, .speed = 60.0f, .day_of_year = 100},
               Atmosphere{.fog_density = 0.03f, .fog_height = 12.0f});
    const std::string saved = scene::save_scene(world);
    world::World loaded{types};
    REQUIRE(scene::load_scene(loaded, saved));
    const std::optional<SkySetup> sky = find_sky(loaded);
    REQUIRE(sky);
    CHECK(sky->time.hours == 6.25);
    CHECK(sky->time.speed == 60.0f);
    CHECK(sky->time.day_of_year == 100);
    CHECK(sky->atmosphere.fog_density == 0.03f);
    CHECK(sky->atmosphere.fog_height == 12.0f);
    u32 moons = 0;
    loaded.each<const Celestial>([&](const Celestial& celestial) {
        moons += celestial.body == CelestialBody::Moon ? 1 : 0;
    });
    CHECK(moons == 1);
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
