#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <string>

import ngine.core;
import ngine.math;
import ngine.reflect;
import ngine.world;
import ngine.scene;

// Tag-Nacht (R6.4): Uhr, Sonne und Mond, Durchlässigkeit der Luft und das Glätten der Uhr auf
// Clients. Nebel und Umgebungslicht prüft tests/render/sky_tests.cpp.

using namespace ngine;
using namespace ngine::scene;
using Catch::Approx;
using math::Vec3;

namespace {

constexpr f32 pi = std::numbers::pi_v<f32>;

reflect::TypeRegistry make_types() {
    reflect::TypeRegistry types;
    scene::register_types(types);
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

TEST_CASE("Sun rises in the east, stands south at noon and sets in the west", "[scene][sky]") {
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

TEST_CASE("Moon stands roughly opposite the sun", "[scene][sky]") {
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

TEST_CASE("Time of day advances, wraps at midnight and counts days", "[scene][sky]") {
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

TEST_CASE("Time of day is parsed from text", "[scene][sky]") {
    CHECK(parse_time_of_day("18:30") == 18.5);
    CHECK(parse_time_of_day("6") == 6.0);
    CHECK(parse_time_of_day("6.5") == 6.5);
    CHECK(parse_time_of_day("0:15") == 0.25);
    CHECK_FALSE(parse_time_of_day("25"));
    CHECK_FALSE(parse_time_of_day("7:75"));
    CHECK_FALSE(parse_time_of_day("in the evening"));
    CHECK_FALSE(parse_time_of_day(""));
}

TEST_CASE("Atmosphere lets less and redder light through at the horizon", "[scene][sky]") {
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

TEST_CASE("Sun and moon never shine together and fade without jumps", "[scene][sky]") {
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

TEST_CASE("Sun and moon lights follow the clock", "[scene][sky]") {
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

TEST_CASE("Clients follow the time of day smoothly between snapshots", "[scene][sky]") {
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

TEST_CASE("Time of day and atmosphere are reflected, replicated and saved", "[scene][sky]") {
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
