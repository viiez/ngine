#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <vector>

import ngine.core;
import ngine.math;
import ngine.render;

// Instanzen dauerhaft auf der GPU (R6.1, TD-46): feste Plätze, Änderungen je Frame-Platz und der
// Anker der Lage, ohne GPU geprüft.

using namespace ngine;
using namespace ngine::render;

namespace {

GpuInstance instance(f32 x, u32 meshlets = 4) {
    GpuInstance result{};
    result.model[0] = {1.0f, 0.0f, 0.0f, x};
    result.model[1] = {0.0f, 1.0f, 0.0f, 0.0f};
    result.model[2] = {0.0f, 0.0f, 1.0f, 0.0f};
    result.meshlet_count = meshlets;
    return result;
}

} // namespace

TEST_CASE("Instances keep their place while they exist", "[render][instances]") {
    InstanceTable table{2};
    table.begin_frame();
    const u32 a = table.set({.owner = 1}, instance(1.0f), {});
    const u32 b = table.set({.owner = 2}, instance(2.0f), {});
    const u32 c = table.set({.owner = 2, .part = 1}, instance(3.0f), {});
    table.end_frame();
    CHECK(table.size() == 3);
    CHECK(a != b);
    CHECK(b != c);

    // Nächster Frame: b fehlt, a und c behalten ihren Platz; ein neuer nimmt den freien von b.
    table.begin_frame();
    CHECK(table.set({.owner = 2, .part = 1}, instance(3.0f), {}) == c);
    CHECK(table.set({.owner = 1}, instance(1.0f), {}) == a);
    table.end_frame();
    CHECK(table.size() == 2);
    CHECK_FALSE(table.live(b));
    CHECK(table.data()[b].meshlet_count == 0);

    table.begin_frame();
    (void)table.set({.owner = 1}, instance(1.0f), {});
    (void)table.set({.owner = 2, .part = 1}, instance(3.0f), {});
    CHECK(table.set({.owner = 7}, instance(7.0f), {}) == b);
    table.end_frame();
    CHECK(table.capacity() == 3);
}

TEST_CASE("Each frame slot writes only what changed since its last use", "[render][instances]") {
    InstanceTable table{2};
    table.begin_frame();
    (void)table.set({.owner = 1}, instance(1.0f), {});
    const u32 moving = table.set({.owner = 2}, instance(2.0f), {});
    table.end_frame();
    // Am Anfang schreibt jeder Platz alles.
    CHECK(table.take_dirty(0).all);
    CHECK(table.take_dirty(1).all);

    // Ruhende Instanzen ändern nichts.
    table.begin_frame();
    (void)table.set({.owner = 1}, instance(1.0f), {});
    (void)table.set({.owner = 2}, instance(2.0f), {});
    table.end_frame();
    CHECK(table.changed_last_frame() == 0);
    const InstanceTable::Dirty none = table.take_dirty(0);
    CHECK_FALSE(none.all);
    CHECK(none.indices.empty());

    // Eine bewegte Instanz: Platz 1 schreibt sie, Platz 0 auch (er war nach der Änderung noch
    // nicht dran).
    table.begin_frame();
    (void)table.set({.owner = 1}, instance(1.0f), {});
    (void)table.set({.owner = 2}, instance(2.5f), {});
    table.end_frame();
    CHECK(table.changed_last_frame() == 1);
    CHECK(table.take_dirty(1).indices == std::vector<u32>{moving});
    CHECK(table.take_dirty(0).indices == std::vector<u32>{moving});
    CHECK(table.take_dirty(1).indices.empty());

    // Ein neuer Puffer für einen Platz braucht wieder alles.
    table.invalidate(0);
    CHECK(table.take_dirty(0).all);
}

TEST_CASE("The structure changes only when groups must be rebuilt", "[render][instances]") {
    InstanceTable table{1};
    table.begin_frame();
    (void)table.set({.owner = 1}, instance(1.0f), {.category = 1, .block = 0});
    table.end_frame();
    const u64 first = table.structure();

    // Nur bewegt: gleiche Struktur.
    table.begin_frame();
    (void)table.set({.owner = 1}, instance(5.0f), {.category = 1, .block = 0});
    table.end_frame();
    CHECK(table.structure() == first);

    // Andere Zahl an Meshlets, anderer Block, neue oder entfernte Instanz: neue Struktur.
    table.begin_frame();
    (void)table.set({.owner = 1}, instance(5.0f, 8), {.category = 1, .block = 0});
    table.end_frame();
    const u64 second = table.structure();
    CHECK(second != first);
    table.begin_frame();
    (void)table.set({.owner = 1}, instance(5.0f, 8), {.category = 1, .block = 2});
    table.end_frame();
    const u64 third = table.structure();
    CHECK(third != second);
    table.begin_frame();
    table.end_frame();
    CHECK(table.structure() != third);
    CHECK(table.size() == 0);
}

TEST_CASE("The anchor follows the camera only in steps", "[render][instances]") {
    const math::DVec3 start = next_anchor(std::nullopt, {10.0, 2.0, -100.0});
    CHECK(start.x == 0.0);
    CHECK(start.y == 0.0);
    CHECK(start.z == -128.0);
    // Innerhalb der Reichweite bleibt er.
    CHECK(next_anchor(start, {900.0, 0.0, 800.0}).x == start.x);
    // Darüber hinaus springt er auf das Raster bei der Kamera, auch 10 000 km vom Ursprung.
    const math::DVec3 far = next_anchor(start, {1.0e7 + 30.0, 5.0, 0.0});
    CHECK(far.x == 1.0e7 + 0.0);
    CHECK(far.y == 0.0);
    CHECK(far.z == 0.0);
}
