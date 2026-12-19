#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <set>
#include <utility>

import ngine.core;
import ngine.math;
import ngine.rhi;
import ngine.render;

// Ruhiges Bild und Auflösung (R6.7, ADR 0062) ohne GPU: Jitter und Größe beim Hochskalieren,
// Regler der dynamischen Auflösung, geschichtete Strahlen der Probes, Stufen und Namen der Pässe.

using namespace ngine;
using namespace ngine::render;
using Catch::Approx;

namespace {

// GPU, deren Zeit mit der Fläche der Szene wächst: full_ms bei voller Größe, dazu ein Wechsel um
// ±wobble (Anteil) von Bild zu Bild wie bei echten Messungen.
f32 gpu_model(f32 full_ms, f32 scale, u32 frame, f32 wobble = 0.0f) {
    const f32 noise = (frame % 2 == 0 ? 1.0f : -1.0f) * wobble;
    return full_ms * scale * scale * (1.0f + noise);
}

// Lässt den Regler frames Bilder lang laufen; die Messung hinkt wie auf der GPU zwei Bilder
// hinterher. Gibt die Zahl der Wechsel zurück.
u32 run(DynamicResolution& control, f32 full_ms, f32 target_ms, u32 frames, f32 wobble = 0.0f,
        f32 min_scale = 0.5f, f32 max_scale = 1.0f) {
    std::array<f32, 3> lag{control.scale(), control.scale(), control.scale()};
    u32 changes = 0;
    for (u32 frame = 0; frame < frames; ++frame) {
        const f32 measured = gpu_model(full_ms, lag[0], frame, wobble);
        const f32 before = control.scale();
        const f32 scale = control.update(measured, target_ms, min_scale, max_scale);
        changes += scale != before ? 1u : 0u;
        lag = {lag[1], lag[2], scale};
    }
    return changes;
}

} // namespace

TEST_CASE("Upscaling jitters in more phases so that every target pixel is hit", "[render][post]") {
    CHECK(upscale_jitter_phases(1.0f) == jitter_phases);
    CHECK(upscale_jitter_phases(0.5f) == 32);
    CHECK(upscale_jitter_phases(0.67f) == 18);
    // Höchstens 64, auch für kleinere Faktoren, und nie weniger als ohne Hochskalieren.
    CHECK(upscale_jitter_phases(0.25f) == 64);
    CHECK(upscale_jitter_phases(0.1f) == 64);
    CHECK(upscale_jitter_phases(2.0f) == jitter_phases);
    u32 previous = 0;
    for (f32 scale = 1.0f; scale >= 0.25f; scale -= 0.05f) {
        const u32 phases = upscale_jitter_phases(scale);
        CHECK(phases >= previous);
        previous = phases;
    }

    // Halber Faktor: Je Pixel der Szene liegen 2 × 2 Pixel des Ziels; jedes bekommt in der Folge
    // etwa ein Viertel der Versätze.
    constexpr u32 width = 640;
    constexpr u32 height = 360;
    const u32 phases = upscale_jitter_phases(0.5f);
    std::array<u32, 4> quadrants{};
    std::set<std::pair<f32, f32>> seen;
    for (u64 frame = 0; frame < phases; ++frame) {
        const math::Vec2 jitter = taa_jitter(frame, width, height, phases);
        // In Pixeln der Szene (-0,5 bis 0,5).
        const f32 x = jitter.x * static_cast<f32>(width) * 0.5f;
        const f32 y = jitter.y * static_cast<f32>(height) * 0.5f;
        CHECK(std::abs(x) < 0.5f);
        CHECK(std::abs(y) < 0.5f);
        quadrants[(x >= 0.0f ? 1u : 0u) + (y >= 0.0f ? 2u : 0u)] += 1;
        seen.insert({jitter.x, jitter.y});
        const math::Vec2 again = taa_jitter(frame + phases, width, height, phases);
        CHECK(again.x == jitter.x);
        CHECK(again.y == jitter.y);
    }
    CHECK(seen.size() == phases);
    for (const u32 count : quadrants) {
        CHECK(count >= phases / 4 - 1);
        CHECK(count <= phases / 4 + 1);
    }
}

TEST_CASE("Scene extent follows the resolution scale", "[render][post]") {
    const rhi::Extent2D window{1280, 720};
    const rhi::Extent2D half = scene_extent(window, 0.5f);
    CHECK(half.width == 640);
    CHECK(half.height == 360);
    const rhi::Extent2D low = scene_extent(window, 0.67f);
    CHECK(low.width == 858);
    CHECK(low.height == 482);
    const rhi::Extent2D full = scene_extent(window, 1.0f);
    CHECK(full.width == window.width);
    CHECK(full.height == window.height);
    // Geklemmt auf 0,25 bis 1, mindestens ein Pixel.
    const rhi::Extent2D tiny = scene_extent(window, 0.05f);
    CHECK(tiny.width == 320);
    CHECK(tiny.height == 180);
    const rhi::Extent2D large = scene_extent(window, 3.0f);
    CHECK(large.width == window.width);
    CHECK(large.height == window.height);
    const rhi::Extent2D pixel = scene_extent({1, 2}, 0.25f);
    CHECK(pixel.width == 1);
    CHECK(pixel.height == 1);
}

TEST_CASE("Dynamic resolution lowers the scale when the GPU is too slow", "[render][post]") {
    DynamicResolution control;
    control.reset(1.0f);
    // 25 ms bei voller Größe, Ziel 16,6 ms (60 fps): kleiner, bis die Zeit unter dem Ziel liegt.
    const u32 changes = run(control, 25.0f, 16.6f, 300);
    CHECK(changes >= 1);
    CHECK(control.scale() < 1.0f);
    CHECK(gpu_model(25.0f, control.scale(), 0) <= 16.6f * 1.02f);
    // Nicht kleiner als nötig: eine Stufe größer wäre zu langsam.
    const f32 larger = control.scale() + DynamicResolution::scale_step;
    CHECK(gpu_model(25.0f, larger, 0) > 16.6f * 0.95f);
    // Auf Schritten von 5 %.
    const f32 steps = control.scale() / DynamicResolution::scale_step;
    CHECK(std::abs(steps - std::round(steps)) < 1e-3f);
}

TEST_CASE("Dynamic resolution grows back with time to spare and stays in its bounds",
          "[render][post]") {
    DynamicResolution control;
    control.reset(0.5f);
    // Schnelle GPU: zurück zur vollen Größe.
    (void)run(control, 8.0f, 16.6f, 400);
    CHECK(control.scale() == Approx(1.0f));
    // Obergrenze: der Faktor der Stufe (z. B. 0,85 auf mittel).
    (void)run(control, 8.0f, 16.6f, 100, 0.0f, 0.5f, 0.85f);
    CHECK(control.scale() <= 0.85f);
    // Viel zu langsam: nicht unter die Untergrenze.
    (void)run(control, 200.0f, 16.6f, 400, 0.0f, 0.6f, 1.0f);
    CHECK(control.scale() == Approx(0.6f));
    // Ohne gültige Messung bleibt der Faktor.
    const f32 before = control.scale();
    CHECK(control.update(0.0f, 16.6f, 0.6f, 1.0f) == before);
    CHECK(control.update(10.0f, 0.0f, 0.6f, 1.0f) == before);
}

TEST_CASE("Dynamic resolution does not swing with noisy measurements", "[render][post]") {
    DynamicResolution control;
    control.reset(1.0f);
    // Ziel 33,3 ms (30 fps), Messungen schwanken um ±8 %: wenige Wechsel, dann Ruhe.
    const u32 settle = run(control, 50.0f, 33.3f, 200, 0.08f);
    CHECK(settle >= 1);
    CHECK(settle <= 3);
    const u32 later = run(control, 50.0f, 33.3f, 600, 0.08f);
    CHECK(later == 0);
}

TEST_CASE("Stratified probe rays stay in their band and move every frame", "[render][rays]") {
    constexpr u32 n = 64;
    for (const math::Vec2 offset :
         {math::Vec2{0.0f, 0.0f}, math::Vec2{0.5f, 0.25f}, math::Vec2{0.999f, 0.75f}}) {
        math::Vec3 sum{};
        for (u32 i = 0; i < n; ++i) {
            const math::Vec3 d = stratified_direction(i, n, offset.x, offset.y);
            CHECK(math::length(d) == Approx(1.0f).margin(1e-5));
            // Band gleicher Fläche: y zwischen 1 − 2(i + 1)/n und 1 − 2i/n.
            const f32 top = 1.0f - 2.0f * static_cast<f32>(i) / static_cast<f32>(n);
            const f32 bottom = 1.0f - 2.0f * static_cast<f32>(i + 1) / static_cast<f32>(n);
            CHECK(d.y <= top + 1e-5f);
            CHECK(d.y >= bottom - 1e-5f);
            sum = sum + d;
        }
        // Gleichmäßig über die Kugel.
        CHECK(math::length(sum) / static_cast<f32>(n) < 0.05f);
    }
    // Versätze je Bild in [0, 1), verschieden von Bild zu Bild, im Mittel in der Mitte.
    math::Vec2 mean{};
    constexpr u32 frames = 1000;
    math::Vec2 previous = stratified_offset(0);
    for (u64 frame = 1; frame <= frames; ++frame) {
        const math::Vec2 offset = stratified_offset(frame);
        CHECK(offset.x >= 0.0f);
        CHECK(offset.x < 1.0f);
        CHECK(offset.y >= 0.0f);
        CHECK(offset.y < 1.0f);
        CHECK(offset.x != previous.x);
        previous = offset;
        mean = mean + offset;
    }
    CHECK(mean.x / static_cast<f32>(frames) == Approx(0.5f).margin(0.02));
    CHECK(mean.y / static_cast<f32>(frames) == Approx(0.5f).margin(0.02));
    // Große Nummern bleiben genau.
    const math::Vec2 late = stratified_offset(1'000'000'000'000ull);
    CHECK(late.x >= 0.0f);
    CHECK(late.x < 1.0f);
}

TEST_CASE("Quality levels set denoiser, resolution and impostors", "[render][settings]") {
    const RenderSettings low = quality_settings(Quality::Low);
    const RenderSettings medium = quality_settings(Quality::Medium);
    const RenderSettings high = quality_settings(Quality::High);
    const RenderSettings ultra = quality_settings(Quality::Ultra);
    for (const RenderSettings* settings : {&low, &medium, &high, &ultra}) {
        CHECK(settings->denoise);
        CHECK(settings->denoise_passes >= 1);
        CHECK(settings->denoise_passes <= 5);
        CHECK(settings->impostors);
        // Impostors beginnen vor dem Ende der Bäume, sonst sähe man sie nie.
        CHECK(settings->impostor_distance < settings->vegetation_distance);
        CHECK(settings->min_resolution_scale <= settings->resolution_scale);
        CHECK_FALSE(settings->dynamic_resolution);
    }
    // Niedrig und mittel rechnen kleiner und skalieren hoch, hoch und ultra in voller Größe.
    CHECK(low.resolution_scale < medium.resolution_scale);
    CHECK(medium.resolution_scale < 1.0f);
    CHECK(high.resolution_scale == 1.0f);
    CHECK(ultra.resolution_scale == 1.0f);
    // Auf niedrig auch die Büsche (bis 40 % der Weite).
    CHECK(low.impostor_distance < low.vegetation_distance * 0.4f);
    CHECK(low.impostor_distance < medium.impostor_distance);
    CHECK(medium.impostor_distance < high.impostor_distance);
    CHECK(high.impostor_distance < ultra.impostor_distance);
    CHECK(low.denoise_passes <= high.denoise_passes);
    CHECK(high.denoise_passes < ultra.denoise_passes);
}

TEST_CASE("Denoiser and impostor passes are known to the editor", "[render][post]") {
    for (const std::string_view name : denoise_pass_names) {
        CHECK(is_denoise_pass(name));
        CHECK_FALSE(is_post_pass(name));
        CHECK_FALSE(is_ray_pass(name));
    }
    CHECK_FALSE(is_denoise_pass(taa_pass_name));
    CHECK(is_post_pass(taa_pass_name));
    CHECK_FALSE(is_denoise_pass(impostor_pass_name));
}
