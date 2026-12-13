#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <set>
#include <vector>

import ngine.core;
import ngine.math;
import ngine.rhi;
import ngine.render;

// Raytracing und globale Beleuchtung (R6.6, ADR 0061) ohne GPU: Tabelle der BLAS mit Budget und
// alten Fassungen, Gitter der Probes, Blöcke der Instanztabelle und Stufen.

using namespace ngine;
using namespace ngine::render;

namespace {

RayGeometry geometry(u64 key, u32 triangles, f32 priority = 0.0f, bool every_frame = false) {
    return {.key = key,
            .triangles = {.vertex_address = 0x1000 * key,
                          .vertex_stride = 48,
                          .max_vertex = triangles * 3,
                          .index_address = 0x2000 * key,
                          .triangle_count = triangles},
            .mask = ray_mask_shadow | ray_mask_light,
            .kind = ray_kind_mesh,
            .every_frame = every_frame,
            .priority = priority};
}

std::vector<u64> keys(const std::vector<BlasBuild>& builds) {
    std::vector<u64> result;
    for (const BlasBuild& build : builds) {
        result.push_back(build.key);
    }
    return result;
}

GpuInstance instance(f32 x) {
    GpuInstance result{};
    result.model[0] = {1.0f, 0.0f, 0.0f, x};
    result.model[1] = {0.0f, 1.0f, 0.0f, 0.0f};
    result.model[2] = {0.0f, 0.0f, 1.0f, 0.0f};
    result.meshlet_count = 1;
    return result;
}

} // namespace

TEST_CASE("Ray table builds the closest structures first within the budget", "[render][rays]") {
    RayTable table;
    table.bind(0, geometry(1, 1000, 30.0f));
    table.bind(1, geometry(2, 1000, 5.0f));
    table.bind(2, geometry(3, 1000, 10.0f));
    // Zwei Plätze mit derselben Geometrie: ein Bau, der dringendere Vorrang zählt.
    table.bind(3, geometry(3, 1000, 50.0f));
    CHECK(table.records()[0].blas == 0);

    // 2 500 Dreiecke: die zwei nächsten, der dritte wartet.
    const std::vector<BlasBuild> first = table.take_builds(2500);
    CHECK(keys(first) == std::vector<u64>{2, 3});
    CHECK(table.stats().builds == 2);
    CHECK(table.stats().triangles_built == 2000);
    CHECK(table.stats().pending == 1);
    table.built(2, nullptr, 0x20000);
    table.built(3, nullptr, 0x30000);
    CHECK(table.records()[1].blas == 0x20000);
    CHECK(table.records()[2].blas == 0x30000);
    CHECK(table.records()[3].blas == 0x30000);
    CHECK(table.records()[0].blas == 0);
    CHECK(table.records()[1].indices == 0x4000);
    CHECK(table.records()[1].mask == (ray_mask_shadow | ray_mask_light));

    // Auch über dem Budget baut jedes Bild mindestens eine Struktur.
    CHECK(keys(table.take_builds(10)) == std::vector<u64>{1});
    table.built(1, nullptr, 0x10000);
    CHECK(table.records()[0].blas == 0x10000);
    CHECK(table.take_builds(10).empty());
    table.end_frame(0);
    CHECK(table.stats().structures == 3);
    CHECK(table.stats().records == 4);

    // Geänderte Plätze, aufsteigend und je einmal.
    const std::vector<u32> dirty = table.take_dirty();
    CHECK(dirty == std::vector<u32>{0, 1, 2, 3});
    CHECK(table.take_dirty().empty());
}

TEST_CASE("A slot shows its old structure until the new one is built", "[render][rays]") {
    RayTable table;
    table.bind(0, geometry(1, 100));
    (void)table.take_builds(1000);
    table.built(1, nullptr, 0x10000);
    table.end_frame(0);
    (void)table.take_dirty();

    // Gegraben: neue Fassung des Chunks, die alte bleibt sichtbar und ist als alt markiert.
    table.bind(0, geometry(2, 100));
    CHECK(table.records()[0].blas == 0x10000);
    CHECK((table.records()[0].flags & ray_record_stale) != 0);
    table.end_frame(1);
    CHECK(table.stats().stale == 1);
    CHECK(table.take_dirty() == std::vector<u32>{0});

    // Der Bau kommt (hier mit Budget 0, mindestens einer): dann die neue, ohne Markierung.
    CHECK(keys(table.take_builds(0)) == std::vector<u64>{2});
    table.built(2, nullptr, 0x20000);
    CHECK(table.records()[0].blas == 0x20000);
    CHECK((table.records()[0].flags & ray_record_stale) == 0);

    // Die alte nutzt niemand mehr: Sie fällt nach einigen Bildern weg.
    table.end_frame(2);
    CHECK(table.stats().structures == 2);
    table.end_frame(10);
    CHECK(table.stats().structures == 1);
    CHECK(table.structure(1) == nullptr);
}

TEST_CASE("Removed slots leave the table and unused structures are freed", "[render][rays]") {
    RayTable table;
    table.bind(4, geometry(7, 10));
    (void)table.take_builds(100);
    table.built(7, nullptr, 0x70000);
    table.end_frame(0);
    CHECK(table.records().size() == 5);
    CHECK(table.stats().records == 1);

    table.bind(4, RayGeometry{});
    CHECK(table.records()[4].blas == 0);
    table.end_frame(1);
    CHECK(table.stats().records == 0);
    // Wird die Geometrie kurz darauf wieder gebraucht, steht sie noch.
    table.bind(5, geometry(7, 10));
    CHECK(table.records()[5].blas == 0x70000);
    CHECK(table.take_builds(100).empty());
    table.bind(5, RayGeometry{});
    for (u64 frame = 2; frame < 10; ++frame) {
        table.end_frame(frame);
    }
    CHECK(table.stats().structures == 0);

    // Ein gescheiterter Bau (Adresse 0) lässt den Platz leer.
    table.bind(1, geometry(9, 10));
    (void)table.take_builds(100);
    table.built(9, nullptr, 0);
    CHECK(table.records()[1].blas == 0);
}

TEST_CASE("Deformed meshes are rebuilt every frame outside the budget", "[render][rays]") {
    RayTable table;
    table.bind(0, geometry(1, 5000, 0.0f, true));
    table.bind(1, geometry(2, 100, 1.0f));
    for (u64 frame = 0; frame < 3; ++frame) {
        const std::vector<BlasBuild> builds = table.take_builds(100);
        REQUIRE_FALSE(builds.empty());
        CHECK(builds.front().key == 1);
        CHECK(builds.front().every_frame);
        table.built(1, nullptr, 0x10000 + frame);
        if (frame == 0) {
            // Das Budget gilt nur für die übrigen.
            CHECK(keys(builds) == std::vector<u64>{1, 2});
            table.built(2, nullptr, 0x20000);
        } else {
            CHECK(keys(builds) == std::vector<u64>{1});
        }
        CHECK(table.records()[0].blas == 0x10000 + frame);
        table.end_frame(frame);
    }
    // Ohne Platz wird nichts mehr gebaut.
    table.bind(0, RayGeometry{});
    CHECK(table.take_builds(100).empty());
}

TEST_CASE("Alpha-tested geometry is marked in its ray record", "[render][rays]") {
    RayTable table;
    RayGeometry masked = geometry(3, 12);
    masked.alpha_test = true;
    table.bind(0, masked);
    table.bind(1, geometry(3, 12));
    (void)table.take_builds(100);
    table.built(3, nullptr, 0x30000);
    // Dieselbe BLAS, nur der Eintrag sagt, dass das Material entscheidet.
    CHECK(table.records()[0].blas == table.records()[1].blas);
    CHECK((table.records()[0].flags & ray_record_alpha) != 0);
    CHECK((table.records()[1].flags & ray_record_alpha) == 0);
    CHECK((table.records()[0].flags & 0xFF) == ray_kind_mesh);
}

TEST_CASE("Probe cascades follow the camera in whole cells", "[render][rays]") {
    const ProbeGridDesc desc{
        .counts = {8, 4, 8}, .spacing = 2.0f, .cascades = 2, .cascade_scale = 4.0f};
    const std::vector<ProbeCascade> cascades = probe_cascades(desc, {1.0, 1.0, 1.0});
    REQUIRE(cascades.size() == 2);
    CHECK(cascades[0].spacing == 2.0);
    CHECK(cascades[1].spacing == 8.0);
    // Die Kamera liegt in der mittleren Zelle; die Probes in der Mitte ihrer Zellen.
    CHECK(cascades[0].cell == std::array<i64, 3>{-4, -2, -4});
    CHECK(cascades[0].origin.x == -7.0);
    CHECK(cascades[0].origin.y == -3.0);

    // Innerhalb einer Zelle bewegt sich nichts, eine Zelle weiter rückt das Gitter um eine.
    CHECK(probe_cascades(desc, {1.9, 1.5, 0.1})[0].cell == cascades[0].cell);
    const std::vector<ProbeCascade> moved = probe_cascades(desc, {3.0, 1.0, -1.0});
    CHECK(moved[0].cell == std::array<i64, 3>{-3, -2, -5});
    // Weit draußen (64-Bit-Welt) bleibt das Raster exakt.
    const std::vector<ProbeCascade> far = probe_cascades(desc, {4.0e6 + 0.5, 10.0, -7.0e6});
    CHECK(far[0].origin.x == static_cast<f64>(far[0].cell[0]) * 2.0 + 1.0);
    CHECK(far[0].cell[0] == 2000000 - 4);

    // Höchstens zwei Kaskaden.
    CHECK(probe_cascades({.cascades = 5}, {}).size() == max_probe_cascades);
}

TEST_CASE("Probe storage wraps around so that moved probes keep their place", "[render][rays]") {
    const std::array<u32, 3> counts{4, 3, 5};
    // Alle Zellen eines Fensters des Gitters haben verschiedene Plätze, egal wo es liegt.
    for (const i64 shift : {0, -7, 13, 1000001}) {
        std::set<u32> used;
        for (i64 z = 0; z < 5; ++z) {
            for (i64 y = 0; y < 3; ++y) {
                for (i64 x = 0; x < 4; ++x) {
                    const u32 slot = probe_storage({x + shift, y - shift, z + shift}, counts);
                    CHECK(slot < 60);
                    used.insert(slot);
                }
            }
        }
        CHECK(used.size() == 60);
    }
    // Eine Zelle, die beim Bewegen bleibt, behält ihren Platz; eine ganze Breite weiter ist es
    // derselbe Platz (die Zelle, die dafür herausfiel).
    CHECK(probe_storage({2, 1, 3}, counts) == probe_storage({2 + 4, 1 - 3, 3 + 5}, counts));
    CHECK(probe_storage({-1, -1, -1}, counts) == probe_storage({3, 2, 4}, counts));
}

TEST_CASE("Every probe is updated once per period", "[render][rays]") {
    const ProbeGridDesc desc{.counts = {5, 3, 4}, .cascades = 2, .update_period = 7};
    const u32 total = probes_per_cascade(desc) * desc.cascades;
    CHECK(probes_per_cascade(desc) == 60);
    std::vector<u32> updates(total, 0);
    u32 sum = 0;
    for (u64 frame = 100; frame < 107; ++frame) {
        const ProbeUpdate update = probe_update(desc, frame);
        CHECK(update.phase == frame % 7);
        for (u32 i = 0; i < update.count; ++i) {
            const u32 probe = update.phase + i * desc.update_period;
            REQUIRE(probe < total);
            ++updates[probe];
        }
        sum += update.count;
    }
    CHECK(sum == total);
    CHECK(std::ranges::all_of(updates, [](u32 count) { return count == 1; }));

    // Texturen: je Zeile x und y aller Probes, je Spalte z und Kaskade.
    const rhi::Extent2D extent = probe_texture_extent(desc, probe_irradiance_texels);
    CHECK(extent.width == 5 * 3 * probe_irradiance_texels);
    CHECK(extent.height == 4 * 2 * probe_irradiance_texels);
}

TEST_CASE("Probe rays are spread evenly over the sphere", "[render][rays]") {
    constexpr u32 n = 96;
    math::Vec3 sum{};
    u32 up = 0;
    for (u32 i = 0; i < n; ++i) {
        const math::Vec3 d = fibonacci_direction(i, n);
        CHECK(math::length(d) == Catch::Approx(1.0f).margin(1e-5));
        sum = sum + d;
        up += d.y > 0.0f ? 1u : 0u;
    }
    CHECK(math::length(sum) / static_cast<f32>(n) < 0.02f);
    CHECK(up == n / 2);
}

TEST_CASE("Instance blocks come and go together", "[render][instances][rays]") {
    InstanceTable table{1};
    // Erstes Bild: Block 9 entsteht mit zwei Pflanzen und Geometrie für Strahlen.
    table.begin_frame();
    CHECK_FALSE(table.keep_block(9, 1));
    table.begin_block(9, 1);
    const u32 a = table.set({.owner = 1}, instance(1.0f), {}, geometry(5, 10));
    const u32 b = table.set({.owner = 2}, instance(2.0f), {}, geometry(5, 10));
    table.end_block();
    const u32 other = table.set({.owner = 3}, instance(3.0f), {});
    table.end_frame();
    CHECK(table.block_size(9) == 2);
    CHECK(table.take_ray_changes() == std::vector<u32>{a, b});

    // Dieselbe Fassung: Der Block bleibt, ohne dass seine Instanzen gesetzt werden.
    table.begin_frame();
    CHECK(table.keep_block(9, 1));
    (void)table.set({.owner = 3}, instance(3.0f), {});
    table.end_frame();
    CHECK(table.live(a));
    CHECK(table.live(b));
    CHECK(table.take_ray_changes().empty());
    CHECK(table.changed_last_frame() == 0);

    // Neue Fassung mit einer Pflanze weniger: Die fehlende fällt weg, ihre Strahlen auch.
    table.begin_frame();
    CHECK_FALSE(table.keep_block(9, 2));
    table.begin_block(9, 2);
    CHECK(table.set({.owner = 1}, instance(1.0f), {}, geometry(5, 10)) == a);
    table.end_block();
    (void)table.set({.owner = 3}, instance(3.0f), {});
    table.end_frame();
    CHECK(table.block_size(9) == 1);
    CHECK_FALSE(table.live(b));
    CHECK(table.take_ray_changes() == std::vector<u32>{b});

    // Niemand fragt nach dem Block: Er fällt mit allen Instanzen weg.
    table.begin_frame();
    (void)table.set({.owner = 3}, instance(3.0f), {});
    table.end_frame();
    CHECK(table.block_size(9) == 0);
    CHECK_FALSE(table.live(a));
    CHECK(table.live(other));
    CHECK(table.take_ray_changes() == std::vector<u32>{a});
}

TEST_CASE("Changed ray geometry is reported once, a new priority is not", "[render][rays]") {
    InstanceTable table{1};
    table.begin_frame();
    const u32 slot = table.set({.owner = 1}, instance(1.0f), {}, geometry(5, 10, 3.0f));
    table.end_frame();
    CHECK(table.take_ray_changes() == std::vector<u32>{slot});

    table.begin_frame();
    (void)table.set({.owner = 1}, instance(1.0f), {}, geometry(5, 10, 8.0f));
    table.end_frame();
    CHECK(table.take_ray_changes().empty());
    CHECK(table.rays()[slot].priority == 8.0f);

    RayGeometry masked = geometry(5, 10, 8.0f);
    masked.alpha_test = true;
    table.begin_frame();
    (void)table.set({.owner = 1}, instance(1.0f), {}, masked);
    table.end_frame();
    CHECK(table.take_ray_changes() == std::vector<u32>{slot});
}

TEST_CASE("Ray tracing follows the quality level", "[render][settings][rays]") {
    const RenderSettings low = quality_settings(Quality::Low);
    const RenderSettings medium = quality_settings(Quality::Medium);
    const RenderSettings high = quality_settings(Quality::High);
    const RenderSettings ultra = quality_settings(Quality::Ultra);
    // Niedrig: kein Raytracing, Verdeckung im Bildraum.
    CHECK_FALSE(low.ray_tracing);
    CHECK_FALSE(low.global_illumination);
    CHECK(low.ambient_occlusion);
    for (const RenderSettings* settings : {&medium, &high, &ultra}) {
        CHECK(settings->ray_tracing);
        CHECK(settings->soft_shadows);
        CHECK(settings->global_illumination);
        CHECK(settings->soft_shadow_distance <= settings->ray_distance);
    }
    CHECK(medium.ray_distance < high.ray_distance);
    CHECK(high.ray_distance < ultra.ray_distance);
    CHECK(medium.blas_budget < high.blas_budget);
    CHECK(high.blas_budget < ultra.blas_budget);
    CHECK(medium.gi_rays <= high.gi_rays);
    CHECK(medium.gi_cascades <= high.gi_cascades);
    // Mehr Strahlen je Pixel für weiche Schatten auf höheren Stufen (weniger Korn).
    CHECK(medium.soft_shadow_rays < high.soft_shadow_rays);
    CHECK(high.soft_shadow_rays < ultra.soft_shadow_rays);
}
