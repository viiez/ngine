#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <initializer_list>
#include <set>
#include <string>
#include <utility>
#include <vector>

import ngine.core;
import ngine.math;
import ngine.reflect;
import ngine.world;
import ngine.scene;
import ngine.render;

// Bildaufbau ohne GPU (R6.2): Jitter der TAA, Belichtung, halbe Genauigkeit, Farbkorrektur und
// ihre Tabelle, die Komponente PostProcess und die Qualitätsstufen.

using namespace ngine;
using namespace ngine::render;
using Catch::Approx;

namespace {

// Halbe Genauigkeit zurück in f32 (nur für normale Zahlen und 0).
f32 from_half(u16 half) {
    const u32 sign = (half & 0x8000u) != 0 ? 1u : 0u;
    const u32 exponent = (half >> 10) & 0x1Fu;
    const u32 mantissa = half & 0x3FFu;
    if (exponent == 0 && mantissa == 0) {
        return sign != 0 ? -0.0f : 0.0f;
    }
    const u32 bits = (sign << 31) | ((exponent - 15 + 127) << 23) | (mantissa << 13);
    return std::bit_cast<f32>(bits);
}

} // namespace

TEST_CASE("Halton sequence in bases 2 and 3", "[render][post]") {
    CHECK(halton(1, 2) == Approx(0.5f));
    CHECK(halton(2, 2) == Approx(0.25f));
    CHECK(halton(3, 2) == Approx(0.75f));
    CHECK(halton(1, 3) == Approx(1.0f / 3.0f));
    CHECK(halton(2, 3) == Approx(2.0f / 3.0f));
    CHECK(halton(3, 3) == Approx(1.0f / 9.0f));
}

TEST_CASE("TAA jitter stays below a pixel and repeats after eight frames", "[render][post]") {
    constexpr u32 width = 1920;
    constexpr u32 height = 1080;
    constexpr f32 pixel_x = 1.0f / static_cast<f32>(width);
    constexpr f32 pixel_y = 1.0f / static_cast<f32>(height);
    constexpr auto phases = static_cast<f32>(jitter_phases);
    std::set<std::pair<f32, f32>> seen;
    math::Vec2 sum{};
    for (u64 frame = 0; frame < jitter_phases; ++frame) {
        const math::Vec2 jitter = taa_jitter(frame, width, height);
        // Höchstens ein halbes Pixel in jede Richtung: in NDC 1 / Breite bzw. 1 / Höhe.
        CHECK(std::abs(jitter.x) <= pixel_x);
        CHECK(std::abs(jitter.y) <= pixel_y);
        seen.insert({jitter.x, jitter.y});
        sum = sum + jitter;
        // Nach acht Frames dieselben Versätze.
        const math::Vec2 again = taa_jitter(frame + jitter_phases, width, height);
        CHECK(again.x == jitter.x);
        CHECK(again.y == jitter.y);
    }
    // Acht verschiedene Versätze, im Mittel nah an der Pixelmitte.
    CHECK(seen.size() == jitter_phases);
    CHECK(std::abs(sum.x / phases) < 0.25f * pixel_x);
    CHECK(std::abs(sum.y / phases) < 0.25f * pixel_y);
    // Ohne Größe kein Teilen durch 0.
    const math::Vec2 empty = taa_jitter(3, 0, 0);
    CHECK(std::isfinite(empty.x));
    CHECK(std::isfinite(empty.y));
}

TEST_CASE("Exposure in stops doubles per stop", "[render][post]") {
    CHECK(exposure_from_ev(0.0f) == 1.0f);
    CHECK(exposure_from_ev(1.0f) == 2.0f);
    CHECK(exposure_from_ev(-2.0f) == 0.25f);
}

TEST_CASE("Half precision rounds like the GPU format", "[render][post]") {
    CHECK(to_half(0.0f) == 0x0000);
    CHECK(to_half(-0.0f) == 0x8000);
    CHECK(to_half(1.0f) == 0x3C00);
    CHECK(to_half(0.5f) == 0x3800);
    CHECK(to_half(-2.0f) == 0xC000);
    CHECK(to_half(65504.0f) == 0x7BFF);
    // Über dem größten Wert: unendlich; keine Zahl bleibt keine Zahl.
    CHECK(to_half(70000.0f) == 0x7C00);
    CHECK(to_half(std::bit_cast<f32>(0x7FC00000u)) == 0x7E00);
    // Kleinste subnormale Zahl 2^-24, die Hälfte davon rundet zur geraden 0.
    CHECK(to_half(std::ldexp(1.0f, -24)) == 0x0001);
    CHECK(to_half(std::ldexp(1.0f, -25)) == 0x0000);
    // 1 + 2^-11 liegt genau zwischen zwei Werten und rundet zur geraden Mantisse.
    CHECK(to_half(1.0f + std::ldexp(1.0f, -11)) == 0x3C00);
    CHECK(to_half(1.0f + 3.0f * std::ldexp(1.0f, -11)) == 0x3C02);
    for (const f32 value : {0.1f, 0.18f, 0.333f, 2.5f, 1000.0f}) {
        CHECK(from_half(to_half(value)) == Approx(value).epsilon(1e-3));
    }
}

TEST_CASE("Default color grading changes nothing", "[render][post]") {
    const PostProcess post;
    CHECK(grading_is_identity(post));
    for (const math::Vec3 color : {math::Vec3{0.0f, 0.0f, 0.0f}, math::Vec3{0.2f, 0.5f, 0.9f},
                                   math::Vec3{1.0f, 1.0f, 1.0f}}) {
        const math::Vec3 graded = grade_color(color, post);
        CHECK(graded.x == Approx(color.x).margin(1e-5f));
        CHECK(graded.y == Approx(color.y).margin(1e-5f));
        CHECK(graded.z == Approx(color.z).margin(1e-5f));
    }
    // Die Tabelle ist dann die Einheit: Schicht b, Spalte r, Zeile g.
    const std::vector<u16> lut = make_lut(post);
    REQUIRE(lut.size() == usize{lut_size} * lut_size * lut_size * 4);
    const f32 step = 1.0f / static_cast<f32>(lut_size - 1);
    for (const u32 r : {0u, 7u, 31u}) {
        for (const u32 g : {0u, 16u, 31u}) {
            for (const u32 b : {0u, 20u, 31u}) {
                const usize i = (usize{g} * lut_size * lut_size + usize{b} * lut_size + r) * 4;
                CHECK(from_half(lut[i]) == Approx(static_cast<f32>(r) * step).margin(1e-3f));
                CHECK(from_half(lut[i + 1]) == Approx(static_cast<f32>(g) * step).margin(1e-3f));
                CHECK(from_half(lut[i + 2]) == Approx(static_cast<f32>(b) * step).margin(1e-3f));
                CHECK(from_half(lut[i + 3]) == 1.0f);
            }
        }
    }
}

TEST_CASE("Color grading desaturates, warms and adds contrast", "[render][post]") {
    const math::Vec3 red{0.8f, 0.2f, 0.1f};
    const math::Vec3 gray{0.5f, 0.5f, 0.5f};

    PostProcess gray_world;
    gray_world.saturation = 0.0f;
    CHECK_FALSE(grading_is_identity(gray_world));
    const math::Vec3 desaturated = grade_color(red, gray_world);
    CHECK(desaturated.x == Approx(desaturated.y).margin(1e-5f));
    CHECK(desaturated.y == Approx(desaturated.z).margin(1e-5f));

    PostProcess warm;
    warm.temperature = 1.0f;
    const math::Vec3 warmer = grade_color(gray, warm);
    CHECK(warmer.x > gray.x);
    CHECK(warmer.z < gray.z);

    PostProcess strong;
    strong.contrast = 1.5f;
    // Mittelgrau in Gamma 2.2 bleibt, Dunkles wird dunkler, Helles heller.
    const f32 middle = std::pow(0.5f, 2.2f);
    CHECK(grade_color({middle, middle, middle}, strong).x == Approx(middle).margin(1e-4f));
    CHECK(grade_color({0.05f, 0.05f, 0.05f}, strong).x < 0.05f);
    CHECK(grade_color({0.7f, 0.7f, 0.7f}, strong).x > 0.7f);

    PostProcess filtered;
    filtered.color_filter = {1.0f, 0.5f, 0.0f};
    const math::Vec3 orange = grade_color({1.0f, 1.0f, 1.0f}, filtered);
    CHECK(orange.x == Approx(1.0f));
    CHECK(orange.y == Approx(0.5f));
    CHECK(orange.z == Approx(0.0f));
    // Ergebnisse bleiben in [0, 1].
    PostProcess extreme;
    extreme.contrast = 3.0f;
    extreme.saturation = 3.0f;
    extreme.temperature = 1.0f;
    for (const math::Vec3 color : {red, gray, math::Vec3{1.0f, 0.0f, 1.0f}}) {
        const math::Vec3 graded = grade_color(color, extreme);
        for (const f32 v : {graded.x, graded.y, graded.z}) {
            CHECK(v >= 0.0f);
            CHECK(v <= 1.0f);
        }
    }
}

TEST_CASE("PostProcess is saved with the camera", "[render][post]") {
    reflect::TypeRegistry types;
    scene::register_types(types);
    render::register_types(types);
    CHECK_FALSE(types.get<PostProcess>().transient);

    world::World world{types};
    world.create("Camera")
        .set(world::Transform{})
        .set(Camera{})
        .set(PostProcess{.auto_exposure = false,
                         .exposure_min = -1.5f,
                         .exposure_max = 0.5f,
                         .exposure_compensation = 0.25f,
                         .bloom_intensity = 0.1f,
                         .saturation = 0.5f,
                         .color_filter = {1.0f, 0.9f, 0.8f}});
    const std::string text = scene::save_scene(world);
    world::World loaded{types};
    REQUIRE(scene::load_scene(loaded, text));
    world::update_transforms(loaded);
    const auto camera = find_camera(loaded);
    REQUIRE(camera);
    REQUIRE(camera->post);
    CHECK_FALSE(camera->post->auto_exposure);
    CHECK(camera->post->exposure_min == -1.5f);
    CHECK(camera->post->exposure_max == 0.5f);
    CHECK(camera->post->exposure_compensation == 0.25f);
    CHECK(camera->post->bloom_intensity == 0.1f);
    CHECK(camera->post->saturation == 0.5f);
    CHECK(camera->post->color_filter.z == 0.8f);
    CHECK(scene::save_scene(loaded) == text);

    // Ohne die Komponente hat die Kamera keine Nachbearbeitung.
    world::World plain{types};
    plain.create("Camera").set(world::Transform{}).set(Camera{});
    world::update_transforms(plain);
    const auto bare = find_camera(plain);
    REQUIRE(bare);
    CHECK_FALSE(bare->post);
}

TEST_CASE("Quality levels keep the image pipeline and scale bloom", "[render][post]") {
    for (u32 i = 0; i < quality_count; ++i) {
        const RenderSettings settings = quality_settings(static_cast<Quality>(i));
        CHECK(settings.temporal_aa);
        CHECK(settings.auto_exposure);
        CHECK(settings.bloom);
        CHECK(settings.bloom_levels >= 4);
    }
    CHECK(quality_settings(Quality::Low).bloom_levels <
          quality_settings(Quality::Ultra).bloom_levels);
}

TEST_CASE("Post pass names are known to the editor", "[render][post]") {
    CHECK(is_post_pass("TAA"));
    CHECK(is_post_pass("Bloom Downsample"));
    CHECK(is_post_pass("Tone Mapping"));
    CHECK_FALSE(is_post_pass("Forward"));
    CHECK_FALSE(is_post_pass(""));
}
