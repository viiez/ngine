#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

import ngine.core;
import ngine.math;
import ngine.render;
import ngine.asset;
import ngine.reflect;
import ngine.world;
import ngine.scene;

// Feuer, Spuren und Kamera (R6.8, REND-21 bis REND-24, ADR 0063) ohne GPU: Budget und Zeitplan der
// Partikel, Decals als Boxen, Lichtmasken und Lichtprofile (IES), Unschärfe der Tiefenschärfe,
// eingebaute Texturen, Komponenten in Reflection und Qualitätsstufen.

using namespace ngine;
using namespace ngine::render;
using namespace ngine::scene;
using Catch::Approx;
using math::DVec3;
using math::Vec3;

namespace {

constexpr f32 pi = 3.14159265f;

// Pixel eines RGBA8-Bilds.
struct Texel {
    u8 r = 0;
    u8 g = 0;
    u8 b = 0;
    u8 a = 0;
};

Texel texel(const asset::Image& image, u32 x, u32 y) {
    const usize at = (usize{y} * image.width + x) * 4;
    return {static_cast<u8>(image.pixels[at]), static_cast<u8>(image.pixels[at + 1]),
            static_cast<u8>(image.pixels[at + 2]), static_cast<u8>(image.pixels[at + 3])};
}

// Kleines Profil nach LM-63-2002: drei vertikale Winkel, zwei horizontale (Viertel).
constexpr const char* sample_ies = R"(IESNA:LM-63-2002
[TEST] Test
[MANUFAC] NGine
TILT=NONE
1 1000 1 3 2 1 2 0.1 0.1 0.0
1.0 1.0 50
0 45 90
0 90
1000 500 0
800 400 0
)";

} // namespace

// --- Partikel -----------------------------------------------------------------------------------

TEST_CASE("Particle capacity covers one lifetime and the burst", "[render][effects]") {
    ParticleEmitter emitter;
    emitter.rate = 20.0f;
    emitter.lifetime = 2.0f;
    emitter.lifetime_spread = 0.5f;
    // 20/s über 3 s (Lebensdauer mit Streuung).
    CHECK(particle_capacity(emitter) == 60);
    emitter.burst = 15;
    CHECK(particle_capacity(emitter) == 75);
    // Nie leer, nie über der Grenze eines Emitters.
    emitter.rate = 0.0f;
    emitter.burst = 0;
    CHECK(particle_capacity(emitter) == 1);
    emitter.rate = 1.0e6f;
    CHECK(particle_capacity(emitter) == max_particles_per_emitter);
}

TEST_CASE("Particle allocator keeps ranges and merges free space", "[render][effects]") {
    ParticleAllocator allocator{100};
    const auto a = allocator.allocate(40);
    const auto b = allocator.allocate(30);
    const auto c = allocator.allocate(30);
    REQUIRE(a);
    REQUIRE(b);
    REQUIRE(c);
    CHECK(a->offset == 0);
    CHECK(b->offset == 40);
    CHECK(c->offset == 70);
    CHECK(allocator.free_slots() == 0);
    CHECK_FALSE(allocator.allocate(1).has_value());

    // Ein freigegebener Bereich in der Mitte; seine Nachbarn behalten ihre Plätze.
    allocator.release(*b);
    CHECK(allocator.free_slots() == 30);
    // Zu groß: der größte freie Bereich, wenn er das Minimum erreicht.
    CHECK_FALSE(allocator.allocate(50, 31).has_value());
    const auto partial = allocator.allocate(50, 20);
    REQUIRE(partial);
    CHECK(partial->offset == 40);
    CHECK(partial->count == 30);
    allocator.release(*partial);

    // Freigeben in beliebiger Reihenfolge verschmilzt alles wieder zu einem Bereich.
    allocator.release(*c);
    allocator.release(*a);
    REQUIRE(allocator.free_ranges().size() == 1);
    CHECK(allocator.free_ranges()[0].offset == 0);
    CHECK(allocator.free_ranges()[0].count == 100);

    allocator.reset(10);
    CHECK(allocator.capacity() == 10);
    CHECK(allocator.free_slots() == 10);
}

TEST_CASE("Particles emitted follow the world clock", "[render][effects]") {
    CHECK(particles_emitted(10.0f, 0.0) == 0);
    CHECK(particles_emitted(10.0f, 0.95) == 9);
    CHECK(particles_emitted(10.0f, 1.0) == 10);
    CHECK(particles_emitted(0.0f, 100.0) == 0);
    // Zwei Clients, die verschieden oft zeichnen, kommen auf dieselbe Zahl.
    u64 fine = 0;
    u64 coarse = 0;
    f64 last = 0.0;
    for (int frame = 1; frame <= 144; ++frame) {
        const f64 now = frame / 144.0;
        fine += particles_emitted(37.0f, now) - particles_emitted(37.0f, last);
        last = now;
    }
    last = 0.0;
    for (int frame = 1; frame <= 30; ++frame) {
        const f64 now = frame / 30.0;
        coarse += particles_emitted(37.0f, now) - particles_emitted(37.0f, last);
        last = now;
    }
    CHECK(fine == coarse);
    CHECK(fine == 37);
}

TEST_CASE("Particle depth bins put far particles first", "[render][effects]") {
    CHECK(particle_depth_bin(particle_far * 2.0f) == 0);
    CHECK(particle_depth_bin(0.0f) == particle_sort_bins - 1);
    CHECK(particle_depth_bin(-3.0f) == particle_sort_bins - 1);
    u32 previous = particle_sort_bins;
    for (f32 depth = 0.1f; depth < 1500.0f; depth *= 1.5f) {
        const u32 bin = particle_depth_bin(depth);
        CHECK(bin < particle_sort_bins);
        CHECK(bin <= previous);
        previous = bin;
    }
}

TEST_CASE("Particle random numbers are stable and spread", "[render][effects]") {
    // Fest über Plattformen (wie particles.slang): dieselben Zahlen für denselben Seed.
    CHECK(particle_random(1, 2) == particle_random(1, 2));
    CHECK(particle_random(1, 2) != particle_random(2, 1));
    f64 sum = 0.0;
    f32 low = 1.0f;
    f32 high = 0.0f;
    for (u32 i = 0; i < 4096; ++i) {
        const f32 value = particle_random(12345, i);
        REQUIRE(value >= 0.0f);
        REQUIRE(value < 1.0f);
        sum += value;
        low = std::min(low, value);
        high = std::max(high, value);
    }
    CHECK(sum / 4096.0 == Approx(0.5).margin(0.02));
    CHECK(low < 0.01f);
    CHECK(high > 0.99f);
}

TEST_CASE("Particle atlas has a flipbook per shape", "[render][effects]") {
    const asset::Image atlas = make_particle_atlas(16);
    REQUIRE(atlas.width == 16 * flipbook_columns * particle_shape_count);
    REQUIRE(atlas.height == 16 * flipbook_columns);
    REQUIRE(atlas.pixels.size() == usize{atlas.width} * atlas.height * 4);
    // Jede Form ist um die Mitte ihres ersten Bilds dicht (Staub in Klumpen) und am Rand leer.
    for (u32 shape = 0; shape < particle_shape_count; ++shape) {
        INFO("Form " << shape);
        const u32 x0 = shape * 16 * flipbook_columns;
        u8 densest = 0;
        for (u32 y = 4; y < 12; ++y) {
            for (u32 x = 4; x < 12; ++x) {
                densest = std::max(densest, texel(atlas, x0 + x, y).a);
            }
        }
        CHECK(densest > 32);
        CHECK(texel(atlas, x0, 0).a < 8);
    }
}

// --- Decals -------------------------------------------------------------------------------------

TEST_CASE("Decal box maps points to its image", "[render][effects]") {
    Decal decal;
    decal.size = {2.0f, 1.0f, 4.0f};
    const DVec3 origin{1000.0, 0.0, -500.0};
    const math::Affine at = math::Affine::from(origin + DVec3{3.0, 1.0, 0.0}, math::quat_identity(),
                                               {1.0f, 1.0f, 1.0f});
    const GpuDecal gpu = make_gpu_decal(at, decal, origin).value();
    // Mitte der Box, kamerarelativ.
    const auto center = decal_uv(gpu, {3.0f, 1.0f, 0.0f});
    REQUIRE(center);
    CHECK(center->x == Approx(0.5f));
    CHECK(center->y == Approx(0.5f));
    // x reicht ±1 m, z ±2 m.
    const auto corner = decal_uv(gpu, {3.9f, 1.0f, -1.8f});
    REQUIRE(corner);
    CHECK(corner->x == Approx(0.95f));
    CHECK(corner->y == Approx(0.05f));
    // Außerhalb der Box (zu tief, zu weit) nichts.
    CHECK_FALSE(decal_uv(gpu, {3.0f, 1.6f, 0.0f}).has_value());
    CHECK_FALSE(decal_uv(gpu, {4.2f, 1.0f, 0.0f}).has_value());
    // Kugel um die Box für die Zellen.
    CHECK(gpu.bounds.x == Approx(3.0f));
    CHECK(gpu.bounds.w == Approx(0.5f * std::sqrt(4.0f + 1.0f + 16.0f)));
    CHECK(gpu.axis.y == Approx(1.0f));
    CHECK(gpu.axis.w == Approx(std::cos(decal.angle_fade)));
}

TEST_CASE("Decal follows rotation and scale of its entity", "[render][effects]") {
    Decal decal;
    decal.size = {1.0f, 1.0f, 1.0f};
    // An einer Wand: +y der Box zeigt nach +z (um x gedreht), doppelt so groß.
    const math::Quat rotation = math::angle_axis(pi * 0.5f, {1.0f, 0.0f, 0.0f});
    const math::Affine at = math::Affine::from({0.0, 0.0, -2.0}, rotation, {2.0f, 2.0f, 2.0f});
    const GpuDecal gpu = make_gpu_decal(at, decal, {}).value();
    CHECK(gpu.axis.z == Approx(1.0f).margin(1e-5));
    CHECK(decal_uv(gpu, {0.0f, 0.0f, -2.0f}).has_value());
    CHECK(decal_uv(gpu, {0.9f, 0.0f, -2.0f}).has_value());
    CHECK_FALSE(decal_uv(gpu, {1.1f, 0.0f, -2.0f}).has_value());
    // Gedrehtes Bild: 90 Grad tauschen die Achsen des Bilds.
    decal.rotation = pi * 0.5f;
    const GpuDecal turned =
        make_gpu_decal(math::Affine::from({}, math::quat_identity(), {1.0f, 1.0f, 1.0f}), decal, {})
            .value();
    const auto uv = decal_uv(turned, {0.25f, 0.0f, 0.0f});
    REQUIRE(uv);
    CHECK(uv->x == Approx(0.5f).margin(1e-5));
    CHECK(uv->y == Approx(0.75f).margin(1e-5));
}

TEST_CASE("Decal with a scale of zero covers nothing", "[render][effects]") {
    const Decal decal;
    CHECK_FALSE(
        make_gpu_decal(math::Affine::from({}, math::quat_identity(), {1.0f, 0.0f, 1.0f}), decal, {})
            .has_value());
}

TEST_CASE("Decal atlas has an opaque middle per shape", "[render][effects]") {
    const asset::Image atlas = make_decal_atlas(32);
    REQUIRE(atlas.width == 32 * decal_shape_count);
    REQUIRE(atlas.height == 32);
    u32 covered = 0;
    for (u32 shape = 0; shape < decal_shape_count; ++shape) {
        u32 opaque = 0;
        for (u32 y = 0; y < 32; ++y) {
            for (u32 x = 0; x < 32; ++x) {
                opaque += texel(atlas, shape * 32 + x, y).a > 128 ? 1u : 0u;
            }
        }
        // Jede Form deckt etwas, aber nie die ganze Kachel (Rand frei für Mip-Stufen).
        CHECK(opaque > 8);
        CHECK(opaque < 32 * 32);
        covered += opaque;
        CHECK(texel(atlas, shape * 32, 0).a < 8);
    }
    CHECK(covered > 0);
}

// --- Lichtmasken --------------------------------------------------------------------------------

TEST_CASE("Cookie coordinates span the cone of a spot", "[render][effects]") {
    const Vec3 axis = math::normalize(Vec3{0.2f, -1.0f, 0.1f});
    const f32 outer = 0.4f;
    const auto center = cookie_uv(axis, outer, axis);
    REQUIRE(center);
    CHECK(center->x == Approx(0.5f).margin(1e-5));
    CHECK(center->y == Approx(0.5f).margin(1e-5));
    // Am Rand des Kegels auf der rechten Achse: u = 1.
    const LightBasis basis = light_basis(axis);
    CHECK(math::dot(basis.right, axis) == Approx(0.0f).margin(1e-5));
    CHECK(math::dot(basis.up, axis) == Approx(0.0f).margin(1e-5));
    CHECK(math::length(basis.right) == Approx(1.0f));
    // Knapp im Kegel (genau am Rand entscheidet die Rundung).
    const f32 inside = outer * 0.999f;
    const Vec3 edge = axis * std::cos(inside) + basis.right * std::sin(inside);
    const auto right = cookie_uv(axis, outer, edge);
    REQUIRE(right);
    CHECK(right->x == Approx(1.0f).margin(2e-3));
    CHECK(right->y == Approx(0.5f).margin(1e-4));
    const auto up = cookie_uv(axis, outer, axis * std::cos(inside) + basis.up * std::sin(inside));
    REQUIRE(up);
    CHECK(up->y == Approx(0.0f).margin(2e-3));
    // Knapp außerhalb nichts.
    CHECK_FALSE(cookie_uv(axis, outer,
                          axis * std::cos(outer * 1.01f) + basis.right * std::sin(outer * 1.01f))
                    .has_value());
    // Hinter dem Licht nichts.
    CHECK_FALSE(cookie_uv(axis, outer, -axis).has_value());
    // Gerade nach unten (Achse fast parallel zu y) bleibt die Basis stabil.
    const LightBasis down = light_basis({0.0f, -1.0f, 0.0f});
    CHECK(math::length(down.right) == Approx(1.0f));
    CHECK(math::dot(down.right, down.up) == Approx(0.0f).margin(1e-5));
}

TEST_CASE("Built-in light cookies are dark outside the circle", "[render][effects]") {
    for (u32 i = 1; i < light_cookie_count; ++i) {
        const asset::Image cookie = make_light_cookie(static_cast<LightCookie>(i), 64);
        REQUIRE(cookie.width == 64);
        REQUIRE(cookie.height == 64);
        const Texel corner = texel(cookie, 0, 0);
        CHECK(corner.r + corner.g + corner.b == 0);
        u32 bright = 0;
        for (u32 y = 16; y < 48; ++y) {
            for (u32 x = 16; x < 48; ++x) {
                bright += texel(cookie, x, y).r > 64 ? 1u : 0u;
            }
        }
        CHECK(bright > 32);
    }
}

TEST_CASE("IES profiles parse and interpolate", "[render][effects]") {
    const auto profile = parse_ies(sample_ies);
    REQUIRE(profile);
    REQUIRE(profile->vertical.size() == 3);
    REQUIRE(profile->horizontal.size() == 2);
    REQUIRE(profile->candela.size() == 6);
    CHECK(profile->peak == Approx(1000.0f));
    CHECK(ies_candela(*profile, 0.0f, 0.0f) == Approx(1000.0f));
    CHECK(ies_candela(*profile, 22.5f, 0.0f) == Approx(750.0f));
    CHECK(ies_candela(*profile, 45.0f, 45.0f) == Approx(450.0f));
    // Viertel-Symmetrie: 180 Grad wie 0, 270 wie 90.
    CHECK(ies_candela(*profile, 0.0f, 180.0f) == Approx(1000.0f));
    CHECK(ies_candela(*profile, 0.0f, 270.0f) == Approx(800.0f));
    // Unter 90 Grad hinaus dunkel.
    CHECK(ies_candela(*profile, 120.0f, 0.0f) == Approx(0.0f));

    const asset::Image baked = bake_ies(*profile, 8, 16);
    REQUIRE(baked.width == 8);
    REQUIRE(baked.height == 16);
    // Oben (entlang der Achse) hell, unten (nach hinten) dunkel.
    CHECK(texel(baked, 0, 0).r > 200);
    CHECK(texel(baked, 0, 15).r == 0);
}

TEST_CASE("IES parser rejects broken files", "[render][effects]") {
    CHECK_FALSE(parse_ies("").has_value());
    CHECK_FALSE(parse_ies("IESNA:LM-63-2002\nTILT=NONE\n1 1000 1 3").has_value());
    // Typ A wird nicht unterstützt.
    CHECK_FALSE(parse_ies("IESNA:LM-63-2002\nTILT=NONE\n1 1000 1 1 1 3 2 0 0 0\n1 1 50\n0\n0\n1\n")
                    .has_value());
}

// --- Kamera -------------------------------------------------------------------------------------

TEST_CASE("Circle of confusion is zero in focus and grows outside", "[render][effects]") {
    PostProcess post;
    CHECK_FALSE(has_depth_of_field(post));
    CHECK_FALSE(has_motion_blur(post));
    CHECK(circle_of_confusion(1.0f, post) == 0.0f);
    post.dof_blur = 0.01f;
    post.focus_distance = 10.0f;
    post.focus_range = 2.0f;
    CHECK(has_depth_of_field(post));
    CHECK(circle_of_confusion(10.0f, post) == 0.0f);
    CHECK(circle_of_confusion(8.5f, post) == 0.0f);
    CHECK(circle_of_confusion(11.9f, post) == 0.0f);
    // Davor und dahinter wächst sie bis dahin, wo sie aufhört zu wachsen.
    CHECK(circle_of_confusion(6.0f, post) > 0.0f);
    CHECK(circle_of_confusion(2.0f, post) > circle_of_confusion(6.0f, post));
    CHECK(circle_of_confusion(0.1f, post) == Approx(0.01f));
    CHECK(circle_of_confusion(20.0f, post) > 0.0f);
    CHECK(circle_of_confusion(1000.0f, post) == Approx(0.01f));
    post.motion_blur = 0.5f;
    CHECK(has_motion_blur(post));
}

TEST_CASE("Lens dirt has spots on a dark lens", "[render][effects]") {
    const asset::Image dirt = make_lens_dirt(64);
    REQUIRE(dirt.width == 64);
    REQUIRE(dirt.height == 64);
    u32 dark = 0;
    u32 lit = 0;
    for (u32 y = 0; y < 64; ++y) {
        for (u32 x = 0; x < 64; ++x) {
            const u8 r = texel(dirt, x, y).r;
            dark += r < 16 ? 1u : 0u;
            lit += r > 48 ? 1u : 0u;
        }
    }
    CHECK(dark > 64 * 64 / 4);
    CHECK(lit > 16);
    // Derselbe Seed, dasselbe Bild.
    CHECK(make_lens_dirt(64).pixels == dirt.pixels);
}

// --- Komponenten, Lichter und Stufen ------------------------------------------------------------

TEST_CASE("Lens flare ghosts mirror bright spots through the center", "[render][effects]") {
    PostProcess post;
    CHECK_FALSE(has_lens_flare(post));
    post.lens_flare = 0.5f;
    CHECK(has_lens_flare(post));
    // Nur mit Bloom: Die Reflexe kommen aus seiner Stufe in einem Viertel der Größe.
    post.bloom_intensity = 0.0f;
    CHECK_FALSE(has_lens_flare(post));

    // Das erste Geisterbild liegt genau gespiegelt durch die Mitte.
    const math::Vec2 spot{0.2f, 0.3f};
    const math::Vec2 first = lens_flare_ghost(spot, 0);
    CHECK(first.x == Approx(0.8f));
    CHECK(first.y == Approx(0.7f));
    // Alle liegen auf der Geraden durch die Stelle und die Mitte und lesen weiter außen als das
    // Pixel: Kein Geist ist größer als seine Quelle.
    for (u32 i = 0; i < lens_flare_ghosts; ++i) {
        CHECK(std::abs(lens_flare_scale(i)) >= 1.0f);
        const math::Vec2 ghost = lens_flare_ghost(spot, i);
        const f32 cross = (ghost.x - 0.5f) * (spot.y - 0.5f) - (ghost.y - 0.5f) * (spot.x - 0.5f);
        CHECK(std::abs(cross) < 1.0e-5f);
    }
    // Einer liegt auf der Seite der Stelle selbst.
    const math::Vec2 last = lens_flare_ghost(spot, lens_flare_ghosts - 1);
    CHECK((last.x - 0.5f) * (spot.x - 0.5f) > 0.0f);
    // Die Mitte spiegelt sich in sich selbst.
    const math::Vec2 center = lens_flare_ghost({0.5f, 0.5f}, 3);
    CHECK(center.x == Approx(0.5f));
    CHECK(center.y == Approx(0.5f));
}

TEST_CASE("Effect components are reflected and replicated", "[render][effects]") {
    reflect::TypeRegistry types;
    scene::register_types(types);
    const reflect::TypeInfo* emitter = types.find("ParticleEmitter");
    const reflect::TypeInfo* decal = types.find("Decal");
    REQUIRE(emitter != nullptr);
    REQUIRE(decal != nullptr);
    CHECK(emitter->replicated);
    CHECK(decal->replicated);
    CHECK(emitter->find_field("light_intensity") != nullptr);
    CHECK(decal->find_field("angle_fade") != nullptr);
    const reflect::TypeInfo* spot = types.find("SpotLight");
    REQUIRE(spot != nullptr);
    CHECK(spot->find_field("cookie") != nullptr);
    CHECK(spot->find_field("ies") != nullptr);
    const reflect::TypeInfo* post = types.find("PostProcess");
    REQUIRE(post != nullptr);
    for (const char* name : {"focus_distance", "dof_blur", "motion_blur", "vignette", "film_grain",
                             "chromatic_aberration", "lens_dirt", "lens_flare"}) {
        CHECK(post->find_field(name) != nullptr);
    }
}

TEST_CASE("Spot cookies and emitter lights reach the light list", "[render][effects]") {
    reflect::TypeRegistry types;
    scene::register_types(types);
    world::World world{types};
    world.create("Lamp")
        .set(world::Transform{.position = {0.0, 3.0, 0.0}})
        .set(SpotLight{.cookie = LightCookie::Window});
    world.create("Fire")
        .set(world::Transform{.position = {5.0, 0.0, 0.0}})
        .set(ParticleEmitter{.light_intensity = 4.0f, .light_flicker = 0.0f});
    world.create("Off")
        .set(world::Transform{.position = {9.0, 0.0, 0.0}})
        .set(ParticleEmitter{.active = false, .light_intensity = 4.0f});
    (void)world::update_transforms(world);
    const LightList lights = collect_lights(world, {}, 0.0);
    REQUIRE(lights.lights.size() == 2);
    REQUIRE(lights.masks.size() == 1);
    CHECK(lights.masks[0].cookie == LightCookie::Window);
    // Ohne aufgelöste Maske tragen die Lichter keine Textur.
    for (const GpuLight& light : lights.lights) {
        CHECK(std::bit_cast<u32>(light.direction.w) == no_light_mask);
        CHECK(std::bit_cast<u32>(light.spot.w) == no_light_mask);
    }
    CHECK(light_mask_index(light_mask_bits(42)) == 42);
}

TEST_CASE("Quality levels scale particles and camera samples", "[render][effects][settings]") {
    u32 budget = 0;
    u32 dof = 0;
    for (u32 i = 0; i < quality_count; ++i) {
        const RenderSettings settings = quality_settings(static_cast<Quality>(i));
        CHECK(settings.particle_budget > budget);
        CHECK(settings.dof_samples > dof);
        budget = settings.particle_budget;
        dof = settings.dof_samples;
    }
    CHECK(quality_settings(Quality::High).particle_budget == RenderSettings{}.particle_budget);
}

TEST_CASE("Effect passes are named for the editor", "[render][effects]") {
    CHECK(is_effect_pass(particle_simulate_pass_name));
    CHECK(is_effect_pass(particle_draw_pass_name));
    CHECK(is_effect_pass(depth_of_field_pass_name));
    CHECK(is_effect_pass(motion_blur_pass_name));
    CHECK(is_effect_pass(lens_flare_pass_name));
    CHECK_FALSE(is_effect_pass("Forward"));
}
