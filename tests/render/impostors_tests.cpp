#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <vector>

import ngine.core;
import ngine.math;
import ngine.asset;
import ngine.jobs;
import ngine.world;
import ngine.terrain;
import ngine.render;

// Impostors (R6.7, REND-20, ADR 0062) ohne GPU: oktaedrische Ansichten der oberen Halbkugel und
// der auf der CPU gebackene Atlas.

using namespace ngine;
using namespace ngine::render;
using Catch::Approx;

namespace {

// Würfel mit Kantenlänge size um center, Normalen nach außen, gegen den Uhrzeigersinn.
struct Cube {
    std::vector<asset::Vertex> vertices;
    std::vector<u32> indices;
};

Cube cube(math::Vec3 center, f32 size) {
    Cube result;
    const f32 h = size * 0.5f;
    constexpr std::array<math::Vec3, 6> normals{
        {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}}};
    for (const math::Vec3 n : normals) {
        // Zwei Achsen in der Fläche, so dass u × v = n.
        const math::Vec3 u = std::abs(n.y) > 0.5f ? math::Vec3{0, 0, n.y} : math::Vec3{0, 1, 0};
        const math::Vec3 v = math::cross(n, u);
        const auto base = static_cast<u32>(result.vertices.size());
        for (const auto [a, b] : std::array<std::array<f32, 2>, 4>{
                 {{-1.0f, -1.0f}, {1.0f, -1.0f}, {1.0f, 1.0f}, {-1.0f, 1.0f}}}) {
            asset::Vertex vertex{};
            vertex.position = center + (n + u * a + v * b) * h;
            vertex.normal = n;
            result.vertices.push_back(vertex);
        }
        const math::Vec3 face =
            math::cross(result.vertices[base + 1].position - result.vertices[base].position,
                        result.vertices[base + 2].position - result.vertices[base].position);
        if (math::dot(face, n) > 0.0f) {
            result.indices.insert(result.indices.end(),
                                  {base, base + 1, base + 2, base, base + 2, base + 3});
        } else {
            result.indices.insert(result.indices.end(),
                                  {base, base + 2, base + 1, base, base + 3, base + 2});
        }
    }
    return result;
}

usize texel(const ImpostorAtlas& atlas, u32 frame_x, u32 frame_y, u32 x, u32 y) {
    return (usize{frame_y * atlas.tile + y} * atlas.size() + (frame_x * atlas.tile + x)) * 4;
}

} // namespace

TEST_CASE("Hemi-octahedral directions cover the upper half and round-trip", "[render]") {
    for (f32 y = -1.0f; y <= 1.0f; y += 0.125f) {
        for (f32 x = -1.0f; x <= 1.0f; x += 0.125f) {
            const math::Vec3 d = hemi_octahedral_decode({x, y});
            CHECK(math::length(d) == Approx(1.0f).margin(1e-5));
            CHECK(d.y >= 0.0f);
            const math::Vec2 back = hemi_octahedral_encode(d);
            CHECK(back.x == Approx(x).margin(1e-4));
            CHECK(back.y == Approx(y).margin(1e-4));
        }
    }
    // Die Mitte schaut von oben, die Ränder von der Seite.
    CHECK(hemi_octahedral_decode({0.0f, 0.0f}).y == Approx(1.0f));
    CHECK(hemi_octahedral_decode({1.0f, 0.0f}).y == Approx(0.0f).margin(1e-6));
    // Richtungen von unten zählen wie waagerecht.
    const math::Vec2 below = hemi_octahedral_encode(math::normalize(math::Vec3{1.0f, -1.0f, 0.0f}));
    CHECK(hemi_octahedral_decode(below).y == Approx(0.0f).margin(1e-6));

    // Jede Kachel des Atlas hat ihre eigene Richtung, und ihre Richtung führt zu ihr zurück.
    constexpr u32 frames = 8;
    for (u32 fy = 0; fy < frames; ++fy) {
        for (u32 fx = 0; fx < frames; ++fx) {
            const math::Vec3 d = impostor_frame_direction(fx, fy, frames);
            const math::Vec2 p = hemi_octahedral_encode(d);
            CHECK(static_cast<u32>((p.x * 0.5f + 0.5f) * frames) == fx);
            CHECK(static_cast<u32>((p.y * 0.5f + 0.5f) * frames) == fy);
            const ImpostorBasis basis = impostor_basis(d);
            CHECK(math::length(basis.right) == Approx(1.0f).margin(1e-5));
            CHECK(math::length(basis.up) == Approx(1.0f).margin(1e-5));
            CHECK(math::dot(basis.right, d) == Approx(0.0f).margin(1e-5));
            CHECK(math::dot(basis.up, d) == Approx(0.0f).margin(1e-5));
            CHECK(math::dot(basis.right, basis.up) == Approx(0.0f).margin(1e-5));
            // Rechts bleibt waagerecht, oben zeigt nach oben.
            CHECK(basis.right.y == Approx(0.0f).margin(1e-5));
            CHECK(basis.up.y >= -1e-5f);
        }
    }
}

TEST_CASE("Impostor atlas shows the shape from every view", "[render]") {
    const Cube box = cube({1.0f, 2.0f, -1.0f}, 1.0f);
    const std::array<ImpostorPart, 1> parts{
        {{.vertices = box.vertices, .indices = box.indices, .color = {0.5f, 0.25f, 0.0f}}}};
    const ImpostorAtlas atlas = bake_impostor(parts, {.frames = 4, .tile = 32});
    REQUIRE(atlas.frames == 4);
    REQUIRE(atlas.tile == 32);
    REQUIRE(atlas.albedo.size() == usize{128} * 128 * 4);
    REQUIRE(atlas.normal.size() == atlas.albedo.size());
    // Kugel um den Würfel: Mitte der Box, bis zu den Ecken.
    CHECK(atlas.center.x == Approx(1.0f));
    CHECK(atlas.center.y == Approx(2.0f));
    CHECK(atlas.center.z == Approx(-1.0f));
    CHECK(atlas.radius == Approx(std::sqrt(0.75f)).margin(1e-4));

    for (u32 fy = 0; fy < atlas.frames; ++fy) {
        for (u32 fx = 0; fx < atlas.frames; ++fx) {
            const math::Vec3 direction = impostor_frame_direction(fx, fy, atlas.frames);
            // Die Mitte der Ansicht ist gedeckt, mit der Farbe in sRGB und einer Normalen zur
            // Ansicht hin, vor der Mitte des Würfels.
            const usize middle = texel(atlas, fx, fy, atlas.tile / 2, atlas.tile / 2);
            CHECK(atlas.albedo[middle + 3] == 255);
            CHECK(atlas.albedo[middle + 0] == 188);
            CHECK(atlas.albedo[middle + 1] == 137);
            CHECK(atlas.albedo[middle + 2] == 0);
            const math::Vec3 normal{static_cast<f32>(atlas.normal[middle + 0]) / 127.5f - 1.0f,
                                    static_cast<f32>(atlas.normal[middle + 1]) / 127.5f - 1.0f,
                                    static_cast<f32>(atlas.normal[middle + 2]) / 127.5f - 1.0f};
            CHECK(math::dot(normal, direction) > 0.5f);
            CHECK(atlas.normal[middle + 3] > 128);
            // Die Ecken der Kachel liegen außerhalb des Würfels: keine Deckung.
            for (const auto [x, y] :
                 std::array<std::array<u32, 2>, 4>{{{0, 0},
                                                    {atlas.tile - 1, 0},
                                                    {0, atlas.tile - 1},
                                                    {atlas.tile - 1, atlas.tile - 1}}}) {
                CHECK(atlas.albedo[texel(atlas, fx, fy, x, y) + 3] == 0);
            }
            // Gedeckt ist etwa die Fläche des Umrisses: mehr als ein Viertel, weniger als die
            // ganze Kachel.
            u32 covered = 0;
            u32 bled = 0;
            for (u32 y = 0; y < atlas.tile; ++y) {
                for (u32 x = 0; x < atlas.tile; ++x) {
                    const usize i = texel(atlas, fx, fy, x, y);
                    covered += atlas.albedo[i + 3] > 127 ? 1u : 0u;
                    // Ungedeckte Texel am Rand tragen die Farbe des Nachbarn (keine Säume).
                    bled += atlas.albedo[i + 3] == 0 && atlas.albedo[i] == 188 ? 1u : 0u;
                }
            }
            const u32 area = atlas.tile * atlas.tile;
            CHECK(covered > area / 4);
            CHECK(covered < area * 3 / 4);
            CHECK(bled > 0);
        }
    }
}

TEST_CASE("Impostors of the built-in plants are filled", "[render]") {
    for (const terrain::VegetationKind& kind : terrain::standard_vegetation().kinds) {
        const PlantModel model = build_plant_model(kind);
        const std::array<ImpostorPart, 2> parts{{{.vertices = model.trunk.vertices,
                                                  .indices = model.trunk.indices,
                                                  .color = {0.3f, 0.2f, 0.1f}},
                                                 {.vertices = model.crown.vertices,
                                                  .indices = model.crown.indices,
                                                  .color = {0.1f, 0.4f, 0.1f}}}};
        const ImpostorAtlas atlas = bake_impostor(parts);
        CHECK(atlas.frames == ImpostorDesc{}.frames);
        CHECK(atlas.radius >= model.height * 0.5f);
        CHECK(atlas.radius <= model.height);
        // Aus jeder Richtung ist ein guter Teil der Kachel gedeckt.
        u32 frames_covered = 0;
        for (u32 fy = 0; fy < atlas.frames; ++fy) {
            for (u32 fx = 0; fx < atlas.frames; ++fx) {
                u32 count = 0;
                for (u32 y = 0; y < atlas.tile; ++y) {
                    for (u32 x = 0; x < atlas.tile; ++x) {
                        count += atlas.albedo[texel(atlas, fx, fy, x, y) + 3] > 127 ? 1u : 0u;
                    }
                }
                frames_covered += count > atlas.tile * atlas.tile / 16 ? 1u : 0u;
            }
        }
        CHECK(frames_covered == atlas.frames * atlas.frames);
    }
}

TEST_CASE("Impostor views baked in parallel jobs match the whole atlas", "[render][jobs]") {
    // Der Renderer backt die Ansichten in einzelnen Jobs (R6.7): Jede schreibt nur ihre Kachel,
    // samt Rand. In beliebiger Reihenfolge und gleichzeitig entsteht derselbe Atlas wie am Stück.
    const PlantModel model = build_plant_model(terrain::standard_vegetation().kinds[1]);
    const std::array<ImpostorPart, 2> parts{{{.vertices = model.trunk.vertices,
                                              .indices = model.trunk.indices,
                                              .color = {0.3f, 0.2f, 0.1f}},
                                             {.vertices = model.crown.vertices,
                                              .indices = model.crown.indices,
                                              .color = {0.1f, 0.4f, 0.1f}}}};
    const ImpostorDesc desc{.frames = 4, .tile = 32};
    const ImpostorAtlas whole = bake_impostor(parts, desc);

    ImpostorAtlas reversed = begin_impostor(parts, desc);
    CHECK(reversed.radius == whole.radius);
    for (u32 view = reversed.frames * reversed.frames; view-- > 0;) {
        bake_impostor_view(reversed, parts, view);
    }
    CHECK(reversed.albedo == whole.albedo);
    CHECK(reversed.normal == whole.normal);

    jobs::JobSystem jobs{{.worker_count = 3}};
    ImpostorAtlas parallel = begin_impostor(parts, desc);
    jobs.parallel_for(parallel.frames * parallel.frames, 1, [&](usize begin, usize end) {
        for (usize view = begin; view < end; ++view) {
            bake_impostor_view(parallel, parts, static_cast<u32>(view));
        }
    });
    CHECK(parallel.albedo == whole.albedo);
    CHECK(parallel.normal == whole.normal);
    // Ansichten außerhalb des Atlas ändern nichts.
    bake_impostor_view(parallel, parts, parallel.frames * parallel.frames);
    CHECK(parallel.albedo == whole.albedo);
}

TEST_CASE("An empty impostor has no texels covered", "[render]") {
    const ImpostorAtlas atlas = bake_impostor({}, {.frames = 2, .tile = 8});
    CHECK(atlas.radius == 0.0f);
    REQUIRE(atlas.albedo.size() == usize{16} * 16 * 4);
    for (usize i = 3; i < atlas.albedo.size(); i += 4) {
        CHECK(atlas.albedo[i] == 0);
    }
}
