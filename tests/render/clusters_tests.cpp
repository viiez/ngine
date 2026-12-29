#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <random>
#include <span>
#include <vector>

import ngine.core;
import ngine.math;
import ngine.render;
import ngine.reflect;
import ngine.world;
import ngine.scene;

// Lichter im Dunkeln (R6.3): Zellen des Sichtstumpfs, Auswahl und Matrizen der Schatten im Atlas,
// Flackern. Alles ohne GPU; die Bilder prüft lighting_tests.cpp über lavapipe.

using namespace ngine;
using namespace ngine::render;
using namespace ngine::scene;
using Catch::Approx;
using math::DVec3;
using math::Vec3;
using math::Vec4;

namespace {

// Ein Punkt im Raum der Kamera (x rechts, y oben, z Tiefe) und die Zelle, in die er fällt, wie der
// Shader sie aus Pixel und Tiefe rechnet.
struct Cell {
    u32 x = 0;
    u32 y = 0;
    u32 z = 0;
};

Cell cell_of(const ClusterGrid& grid, f32 tan_x, f32 tan_y, Vec3 p) {
    const f32 ndc_x = p.x / (p.z * tan_x);
    const f32 ndc_y = p.y / (p.z * tan_y);
    const f32 u = ndc_x * 0.5f + 0.5f;
    const f32 v = 0.5f - ndc_y * 0.5f;
    const auto clamp_tile = [](f32 t, u32 n) {
        return std::min(static_cast<u32>(std::max(t, 0.0f) * static_cast<f32>(n)), n - 1);
    };
    return {clamp_tile(u, grid.x), clamp_tile(v, grid.y), cluster_slice(grid, p.z)};
}

// Ob ein Licht einen Punkt erreicht (Reichweite, beim Spot der äußere Kegel).
bool reaches(const ViewLight& light, Vec3 p) {
    const Vec3 offset = p - light.position;
    const f32 distance = math::length(offset);
    if (light.range > 0.0f && distance > light.range) {
        return false;
    }
    if (light.type == LightType::Spot && distance > 1e-4f) {
        return math::dot(offset / distance, light.direction) >= light.cos_outer;
    }
    return true;
}

ShadowRequest spot_request(u32 index, Vec3 position, Vec3 direction, f32 range,
                           bool priority = false) {
    return {.light = index,
            .type = LightType::Spot,
            .position = position,
            .direction = math::normalize(direction),
            .range = range,
            .outer_angle = 0.5f,
            .priority = priority};
}

ShadowRequest point_request(u32 index, Vec3 position, f32 range, bool priority = false) {
    return {.light = index,
            .type = LightType::Point,
            .position = position,
            .range = range,
            .priority = priority};
}

// Ebenen eines Stumpfs, der entlang -z blickt (wie die Kamera des Renderers).
std::array<Vec4, 6> camera_planes() {
    const math::Mat4 projection =
        math::perspective(math::radians(60.0f), 16.0f / 9.0f, 0.1f, 500.0f);
    return frustum_planes(projection);
}

} // namespace

TEST_CASE("Cluster slices grow exponentially and cover the depth", "[render][lights]") {
    const ClusterGrid grid{.x = 16, .y = 9, .z = 24, .near = 0.1f, .far = 400.0f};
    CHECK(cluster_slice(grid, 0.01f) == 0);
    CHECK(cluster_slice(grid, 1.0e6f) == grid.z - 1);
    CHECK(slice_depth(grid, 0) == 0.0f);
    f32 previous = 0.0f;
    for (u32 z = 1; z < grid.z; ++z) {
        const f32 depth = slice_depth(grid, z);
        CHECK(depth > previous);
        // Exponentiell: gleiches Verhältnis zwischen benachbarten Grenzen.
        if (z > 1) {
            CHECK(depth / previous ==
                  Approx(slice_depth(grid, 2) / slice_depth(grid, 1)).epsilon(1e-3));
        }
        previous = depth;
    }
    // Jede Tiefe fällt in die Schicht zwischen ihren Grenzen.
    for (f32 depth = 0.05f; depth < 600.0f; depth *= 1.07f) {
        const u32 slice = cluster_slice(grid, depth);
        INFO("Depth " << depth << ", slice " << slice);
        CHECK(slice_depth(grid, slice) <= depth * 1.0001f);
        CHECK(slice_depth(grid, slice + 1) >= depth * 0.9999f);
    }
    CHECK(cluster_index(grid, 1, 2, 3) == 1 + 16 * (2 + 9 * 3));
}

TEST_CASE("Cluster bounds contain the points of their cell", "[render][lights]") {
    const ClusterGrid grid{.x = 12, .y = 7, .z = 16, .near = 0.1f, .far = 200.0f};
    const f32 tan_y = std::tan(math::radians(30.0f));
    const f32 tan_x = tan_y * 16.0f / 9.0f;
    std::mt19937 random{7};
    std::uniform_real_distribution<f32> unit{-1.0f, 1.0f};
    std::uniform_real_distribution<f32> depth_log{std::log(0.02f), std::log(300.0f)};
    for (int i = 0; i < 2000; ++i) {
        const f32 z = std::exp(depth_log(random));
        const Vec3 p{unit(random) * tan_x * z, unit(random) * tan_y * z, z};
        const Cell cell = cell_of(grid, tan_x, tan_y, p);
        const ClusterBounds bounds = cluster_bounds(grid, tan_x, tan_y, cell.x, cell.y, cell.z);
        INFO("Point " << p.x << ", " << p.y << ", " << p.z);
        const f32 slack = 1e-4f * z + 1e-5f;
        CHECK(p.x >= bounds.min.x - slack);
        CHECK(p.x <= bounds.max.x + slack);
        CHECK(p.y >= bounds.min.y - slack);
        CHECK(p.y <= bounds.max.y + slack);
        CHECK(p.z >= bounds.min.z - slack);
        CHECK(p.z <= bounds.max.z + slack);
    }
}

TEST_CASE("Clustered light lists miss no light that reaches a point", "[render][lights]") {
    // Die Zellen dürfen zu viele Lichter tragen, nie zu wenige: Jedes Licht, das einen Punkt
    // erreicht, steht in der Maske seiner Zelle.
    const ClusterGrid grid{.x = 16, .y = 9, .z = 24, .near = 0.1f, .far = 300.0f};
    const f32 tan_y = std::tan(math::radians(30.0f));
    const f32 tan_x = tan_y * 16.0f / 9.0f;
    std::mt19937 random{42};
    std::uniform_real_distribution<f32> unit{-1.0f, 1.0f};
    std::uniform_real_distribution<f32> range{0.5f, 12.0f};
    std::uniform_real_distribution<f32> depth{0.5f, 60.0f};

    std::vector<ViewLight> lights;
    for (u32 i = 0; i < 96; ++i) {
        const f32 z = depth(random);
        ViewLight light{
            .type = i % 3 == 0 ? LightType::Spot : LightType::Point,
            .position = {unit(random) * tan_x * z * 1.2f, unit(random) * tan_y * z * 1.2f, z},
            .range = range(random)};
        if (light.type == LightType::Spot) {
            light.direction = math::normalize(Vec3{unit(random), unit(random), unit(random)});
            const f32 outer = 0.2f + 0.6f * (unit(random) * 0.5f + 0.5f);
            light.cos_outer = std::cos(outer);
            light.sin_outer = std::sin(outer);
        }
        lights.push_back(light);
    }
    // Ein Licht hinter der Kamera und eines ohne Reichweite.
    lights.push_back({.type = LightType::Point, .position = {0.0f, 0.0f, -3.0f}, .range = 4.0f});
    lights.push_back({.type = LightType::Point, .position = {0.0f, 50.0f, 10.0f}, .range = 0.0f});

    const std::vector<u32> masks = assign_lights(grid, tan_x, tan_y, lights);
    REQUIRE(masks.size() == usize{grid.count()} * cluster_words);

    usize missed = 0;
    for (int i = 0; i < 4000; ++i) {
        const f32 z = depth(random);
        const Vec3 p{unit(random) * tan_x * z, unit(random) * tan_y * z, z};
        const Cell cell = cell_of(grid, tan_x, tan_y, p);
        const usize base = usize{cluster_index(grid, cell.x, cell.y, cell.z)} * cluster_words;
        for (u32 l = 0; l < lights.size(); ++l) {
            const bool in_mask = (masks[base + l / 32] >> (l % 32) & 1u) != 0;
            if (reaches(lights[l], p) && !in_mask) {
                ++missed;
            }
        }
    }
    CHECK(missed == 0);

    // Und die Zellen sind wirklich dünn besetzt: im Mittel weit weniger als alle Lichter.
    usize total = 0;
    for (const u32 word : masks) {
        total += static_cast<usize>(std::popcount(word));
    }
    const f64 mean = static_cast<f64>(total) / static_cast<f64>(grid.count());
    INFO("Lights per cell on average: " << mean);
    CHECK(mean < static_cast<f64>(lights.size()) / 8.0);
    // Das unbegrenzte Licht steht in jeder Zelle.
    const u32 unbounded = static_cast<u32>(lights.size() - 1);
    for (u32 c = 0; c < grid.count(); ++c) {
        CHECK((masks[usize{c} * cluster_words + unbounded / 32] >> (unbounded % 32) & 1u) != 0);
    }
}

TEST_CASE("Spot lights only touch cells inside their cone", "[render][lights]") {
    const ClusterGrid grid{.x = 8, .y = 8, .z = 16, .near = 0.1f, .far = 100.0f};
    // Nach vorn gerichteter schmaler Spot vor der Kamera: Zellen weit seitlich bleiben frei.
    ViewLight spot{.type = LightType::Spot,
                   .position = {0.0f, 0.0f, 1.0f},
                   .range = 30.0f,
                   .direction = {0.0f, 0.0f, 1.0f},
                   .cos_outer = std::cos(0.15f),
                   .sin_outer = std::sin(0.15f)};
    const f32 tan = 1.0f;
    const ClusterBounds center = cluster_bounds(grid, tan, tan, 4, 4, cluster_slice(grid, 10.0f));
    const ClusterBounds side = cluster_bounds(grid, tan, tan, 0, 0, cluster_slice(grid, 10.0f));
    CHECK(light_touches(spot, center));
    CHECK_FALSE(light_touches(spot, side));
    // Derselbe Ort als Punktlicht erreicht auch die seitliche Zelle.
    ViewLight point = spot;
    point.type = LightType::Point;
    CHECK(light_touches(point, side));
    // Rückwärts gerichtet erreicht der Spot nichts vor sich.
    spot.direction = {0.0f, 0.0f, -1.0f};
    CHECK_FALSE(light_touches(spot, center));
}

TEST_CASE("View lights keep position, range and cone of the light", "[render][lights]") {
    const GpuLight light{.position_range = {1.0f, 2.0f, -5.0f, 7.0f},
                         .color_type = {1.0f, 1.0f, 1.0f, static_cast<f32>(LightType::Spot)},
                         .direction = {0.0f, 0.0f, -1.0f, 0.0f},
                         // Kegel mit innerem Winkel 0.2 und äußerem 0.4 (wie collect_lights()).
                         .spot = {1.0f / (std::cos(0.2f) - std::cos(0.4f)),
                                  -std::cos(0.4f) / (std::cos(0.2f) - std::cos(0.4f)), -1.0f,
                                  0.0f}};
    // Kamera blickt entlang -z: forward = (0, 0, -1).
    const ViewLight view =
        view_light(light, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, -1.0f});
    CHECK(view.type == LightType::Spot);
    CHECK(math::near(view.position, {1.0f, 2.0f, 5.0f}, 1e-5f));
    CHECK(view.range == 7.0f);
    CHECK(math::near(view.direction, {0.0f, 0.0f, 1.0f}, 1e-5f));
    CHECK(view.cos_outer == Approx(std::cos(0.4f)).epsilon(1e-4));
    CHECK(view.sin_outer == Approx(std::sin(0.4f)).epsilon(1e-3));
}

TEST_CASE("Shadow atlas tiles do not overlap", "[render][lights]") {
    for (const u32 resolution : {2048u, 4096u}) {
        std::vector<AtlasTile> tiles;
        for (u32 i = 0; i < atlas_spot_tiles; ++i) {
            tiles.push_back(spot_tile(resolution, i));
            CHECK(tiles.back().size == resolution / 4);
        }
        for (u32 i = 0; i < atlas_point_lights; ++i) {
            for (u32 face = 0; face < 6; ++face) {
                tiles.push_back(point_tile(resolution, i, face));
                CHECK(tiles.back().size == resolution / 8);
            }
        }
        for (usize a = 0; a < tiles.size(); ++a) {
            CHECK(tiles[a].x + tiles[a].size <= resolution);
            CHECK(tiles[a].y + tiles[a].size <= resolution);
            for (usize b = a + 1; b < tiles.size(); ++b) {
                const bool apart = tiles[a].x + tiles[a].size <= tiles[b].x ||
                                   tiles[b].x + tiles[b].size <= tiles[a].x ||
                                   tiles[a].y + tiles[a].size <= tiles[b].y ||
                                   tiles[b].y + tiles[b].size <= tiles[a].y;
                INFO("Tiles " << a << " and " << b);
                CHECK(apart);
            }
        }
    }
}

TEST_CASE("Shadowed lights follow budget, priority and screen size", "[render][lights]") {
    const auto planes = camera_planes();
    std::vector<ShadowRequest> requests;
    // Zehn Spots vor der Kamera, je weiter weg desto kleiner auf dem Bild.
    for (u32 i = 0; i < 10; ++i) {
        requests.push_back(spot_request(i, {0.0f, 0.0f, -2.0f - 3.0f * static_cast<f32>(i)},
                                        {0.0f, -1.0f, 0.0f}, 6.0f));
    }
    // Weit weg, aber mit Vorrang (Taschenlampe).
    requests.push_back(spot_request(10, {0.0f, 0.0f, -80.0f}, {0.0f, 0.0f, -1.0f}, 6.0f, true));
    // Hinter der Kamera und außer Reichweite des Stumpfs.
    requests.push_back(spot_request(11, {0.0f, 0.0f, 30.0f}, {0.0f, 0.0f, 1.0f}, 5.0f));
    // Drei Punktlichter.
    requests.push_back(point_request(12, {0.0f, 1.0f, -20.0f}, 5.0f));
    requests.push_back(point_request(13, {0.0f, 1.0f, -4.0f}, 5.0f));
    requests.push_back(point_request(14, {0.0f, 1.0f, -10.0f}, 5.0f));

    const LocalShadowSettings settings{.max_spot = 8, .max_point = 2};
    const auto chosen = select_shadow_lights(requests, planes, settings);
    std::vector<u32> spots;
    std::vector<u32> points;
    for (const ShadowAssignment& a : chosen) {
        (a.type == LightType::Spot ? spots : points).push_back(a.light);
        // Die Plätze zählen je Art von 0 an hoch.
        CHECK(a.slot == (a.type == LightType::Spot ? spots.size() : points.size()) - 1);
    }
    REQUIRE(spots.size() == 8);
    CHECK(spots.front() == 10);
    CHECK(std::ranges::find(spots, 11u) == spots.end());
    // Die nächsten sieben ohne Vorrang, die beiden fernsten fallen heraus.
    for (u32 i = 0; i < 7; ++i) {
        CHECK(spots[i + 1] == i);
    }
    CHECK(points == std::vector<u32>{13, 14});

    // Niedrige Stufe: weniger Schatten; abgeschaltet: keine Spots.
    const auto low = select_shadow_lights(requests, planes, {.max_spot = 2, .max_point = 1});
    CHECK(low.size() == 3);
    const auto none = select_shadow_lights(requests, planes, {.max_spot = 0, .max_point = 0});
    CHECK(none.empty());
    // Mehr, als der Atlas fasst, gibt es nicht.
    const auto many = select_shadow_lights(requests, planes, {.max_spot = 99, .max_point = 99});
    CHECK(static_cast<u32>(std::ranges::count(many, LightType::Spot, &ShadowAssignment::type)) <=
          atlas_spot_tiles);
}

TEST_CASE("Spot shadow matrix maps the cone into its atlas tile", "[render][lights]") {
    const ShadowRequest spot = spot_request(0, {1.0f, 3.0f, -2.0f}, {0.2f, -1.0f, -0.3f}, 10.0f);
    const math::Mat4 matrix = spot_shadow_matrix(spot);
    constexpr u32 resolution = 4096;
    const AtlasTile tile = spot_tile(resolution, 5);
    const GpuShadowView view =
        shadow_view(matrix, tile, resolution, spot_shadow_fov(spot), shadow_near(spot));
    const Vec3 direction = math::normalize(spot.direction);
    const Vec3 side = math::normalize(math::cross(direction, {0.0f, 0.0f, 1.0f}));
    const Vec3 other = math::cross(direction, side);
    for (const f32 distance : {0.5f, 3.0f, 9.9f}) {
        for (const f32 angle : {0.0f, 0.3f, 0.5f}) {
            for (const Vec3 axis : {side, other, -side}) {
                const Vec3 d = direction * std::cos(angle) + axis * std::sin(angle);
                const Vec3 p = spot.position + d * distance;
                const Vec4 clip = matrix * math::extend(p, 1.0f);
                INFO("Distance " << distance << ", angle " << angle);
                REQUIRE(clip.w > 0.0f);
                CHECK(std::abs(clip.x / clip.w) <= 1.0f);
                CHECK(std::abs(clip.y / clip.w) <= 1.0f);
                CHECK(clip.z / clip.w >= 0.0f);
                CHECK(clip.z / clip.w <= 1.0f);
                // Über die Zeilen der Kachel landet der Punkt im Rechteck der Kachel.
                const Vec4 h{math::dot(view.rows[0], math::extend(p, 1.0f)),
                             math::dot(view.rows[1], math::extend(p, 1.0f)),
                             math::dot(view.rows[2], math::extend(p, 1.0f)),
                             math::dot(view.rows[3], math::extend(p, 1.0f))};
                const f32 u = h.x / h.w * 0.5f + 0.5f;
                const f32 v = 0.5f - h.y / h.w * 0.5f;
                CHECK(u >= view.rect.x);
                CHECK(u <= view.rect.z);
                CHECK(v >= view.rect.y);
                CHECK(v <= view.rect.w);
                CHECK(h.z / h.w == Approx(clip.z / clip.w).margin(1e-5f));
            }
        }
    }
    CHECK(view.rect.z - view.rect.x == Approx(0.25f));
    CHECK(view.params.y == shadow_near(spot));
    CHECK(view.params.x > 0.0f);
}

TEST_CASE("Point light shadow faces cover every direction", "[render][lights]") {
    const ShadowRequest point = point_request(0, {-2.0f, 1.0f, 4.0f}, 8.0f);
    constexpr u32 tile_size = 512;
    std::mt19937 random{3};
    std::normal_distribution<f32> normal;
    for (int i = 0; i < 500; ++i) {
        const Vec3 d = math::normalize(Vec3{normal(random), normal(random), normal(random)});
        const Vec3 p = point.position + d * 5.0f;
        // Seite wie im Shader: größte Komponente der Richtung.
        const Vec3 a{std::abs(d.x), std::abs(d.y), std::abs(d.z)};
        u32 face = 0;
        if (a.x >= a.y && a.x >= a.z) {
            face = d.x >= 0.0f ? 0 : 1;
        } else if (a.y >= a.z) {
            face = d.y >= 0.0f ? 2 : 3;
        } else {
            face = d.z >= 0.0f ? 4 : 5;
        }
        const Vec4 clip = point_shadow_matrix(point, face, tile_size) * math::extend(p, 1.0f);
        INFO("Direction " << d.x << ", " << d.y << ", " << d.z << ", face " << face);
        REQUIRE(clip.w > 0.0f);
        // Etwas Rand bleibt für den PCF-Kernel.
        CHECK(std::abs(clip.x / clip.w) < 1.0f - 2.0f / tile_size);
        CHECK(std::abs(clip.y / clip.w) < 1.0f - 2.0f / tile_size);
        CHECK(clip.z / clip.w >= 0.0f);
        CHECK(clip.z / clip.w <= 1.0f);
    }
    CHECK(point_shadow_fov(tile_size) > math::radians(90.0f));
    CHECK(point_shadow_fov(tile_size) < math::radians(92.0f));
}

TEST_CASE("Flicker stays bounded and is the same for the same lamp", "[render][lights]") {
    CHECK(flicker_factor(0.0f, 12.3, 0.4f) == 1.0f);
    const DVec3 a{1.0e6, 3.15, -2.0e5};
    const DVec3 b{1.0e6 + 4.0, 3.15, -2.0e5};
    CHECK(flicker_phase(a) == flicker_phase(a));
    CHECK(flicker_phase(a) != flicker_phase(b));
    CHECK(flicker_phase(a) >= 0.0f);
    CHECK(flicker_phase(a) < 10.0f);
    // Weniger als ein halber Zentimeter verschiebt die Phase nicht.
    CHECK(flicker_phase(a) == flicker_phase(a + DVec3{0.001, 0.0, 0.0}));
    // Fern vom Ursprung flackert derselbe Ausschnitt der Welt gleich (--far: 9 984 km).
    const DVec3 lamp{-12.345, 0.0, 7.5};
    CHECK(flicker_phase(lamp) == flicker_phase(lamp + DVec3{9.984e6, 0.0, -9.984e6}));
    CHECK(place_cell(lamp, 4) == place_cell(lamp + DVec3{9.984e6, 0.0, -9.984e6}, 4));
    CHECK(place_cell(DVec3{-1.0e-9, 0.0, 0.0}, 4) == place_cell(DVec3{}, 4));

    f32 lowest = 2.0f;
    f32 highest = 0.0f;
    bool differs = false;
    for (int i = 0; i < 1000; ++i) {
        const f64 time = 0.01 * i;
        const f32 f = flicker_factor(0.15f, time, flicker_phase(a));
        lowest = std::min(lowest, f);
        highest = std::max(highest, f);
        differs = differs || f != flicker_factor(0.15f, time, flicker_phase(b));
        // Dieselbe Zeit, dieselbe Helligkeit: So sehen zwei Clients dasselbe Flackern.
        CHECK(f == flicker_factor(0.15f, time, flicker_phase(a)));
    }
    CHECK(lowest >= 0.85f);
    CHECK(highest <= 1.15f);
    CHECK(highest - lowest > 0.1f);
    CHECK(differs);
    // Volles Flackern wird nie negativ.
    for (int i = 0; i < 200; ++i) {
        CHECK(flicker_factor(5.0f, 0.05 * i, 0.0f) >= 0.0f);
    }
}

TEST_CASE("Collected lights flicker and ask for shadows", "[render][lights]") {
    reflect::TypeRegistry types;
    scene::register_types(types);
    world::World world{types};
    const DVec3 origin{5.0e5, 0.0, 0.0};
    const DVec3 lamp_at = origin + DVec3{0.0, 3.0, -4.0};
    world.create("Lantern")
        .set(world::Transform{.position = lamp_at})
        .set(PointLight{.intensity = 6.0f, .range = 7.0f, .cast_shadows = true, .flicker = 0.15f});
    world.create("Flashlight")
        .set(world::Transform{.position = origin + DVec3{0.0, 1.5, 0.0},
                              .rotation = math::look_rotation({0, 0, -1}, {0, 1, 0})})
        .set(SpotLight{.intensity = 60.0f,
                       .range = 18.0f,
                       .inner_angle = 0.2f,
                       .outer_angle = 0.4f,
                       .cast_shadows = true,
                       .shadow_priority = true});
    world.create("Without shadow")
        .set(world::Transform{.position = origin})
        .set(PointLight{.range = 3.0f});
    world::update_transforms(world);

    const f64 time = 17.25;
    const LightList list = collect_lights(world, origin, time);
    REQUIRE(list.lights.size() == 3);
    REQUIRE(list.shadows.size() == 2);
    for (const GpuLight& light : list.lights) {
        // Noch ohne Kachel im Atlas.
        CHECK(light.spot.z == -1.0f);
    }
    const ShadowRequest* lantern = nullptr;
    const ShadowRequest* flashlight = nullptr;
    for (const ShadowRequest& request : list.shadows) {
        (request.type == LightType::Point ? lantern : flashlight) = &request;
    }
    REQUIRE(lantern != nullptr);
    REQUIRE(flashlight != nullptr);
    CHECK_FALSE(lantern->priority);
    CHECK(flashlight->priority);
    CHECK(math::near(lantern->position, {0.0f, 3.0f, -4.0f}, 1e-4f));
    CHECK(lantern->range == 7.0f);
    CHECK(math::near(flashlight->direction, {0.0f, 0.0f, -1.0f}, 1e-4f));
    CHECK(flashlight->outer_angle == 0.4f);
    // Die Laterne flackert mit der Zeit der Welt und ihrer Phase.
    const GpuLight& lantern_light = list.lights[lantern->light];
    const f32 expected = 6.0f * flicker_factor(0.15f, time, flicker_phase(lamp_at));
    CHECK(lantern_light.color_type.x == Approx(expected));
    CHECK(collect_lights(world, origin, time).lights[lantern->light].color_type.x ==
          lantern_light.color_type.x);
}

TEST_CASE("Quality levels scale clusters and local shadows", "[render][lights]") {
    const RenderSettings low = quality_settings(Quality::Low);
    const RenderSettings high = quality_settings(Quality::High);
    const RenderSettings ultra = quality_settings(Quality::Ultra);
    CHECK(low.cluster_x * low.cluster_y * low.cluster_z <
          high.cluster_x * high.cluster_y * high.cluster_z);
    CHECK(high.cluster_x * high.cluster_y * high.cluster_z <=
          ultra.cluster_x * ultra.cluster_y * ultra.cluster_z);
    CHECK(low.shadow_atlas == 2048);
    CHECK(high.shadow_atlas == 4096);
    CHECK(low.spot_shadows < high.spot_shadows);
    CHECK(high.spot_shadows == 8);
    CHECK(high.point_shadows == 2);
    for (u32 i = 0; i < quality_count; ++i) {
        const RenderSettings settings = quality_settings(static_cast<Quality>(i));
        CHECK(settings.local_shadows);
        CHECK(settings.spot_shadows <= atlas_spot_tiles);
        CHECK(settings.point_shadows <= atlas_point_lights);
    }
    CHECK(is_light_pass("Light Binning"));
    CHECK(is_light_pass("Shadows (Lights)"));
    CHECK_FALSE(is_light_pass("Bloom"));
}
