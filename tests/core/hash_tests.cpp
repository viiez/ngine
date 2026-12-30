#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <string_view>

import ngine.core;

using namespace ngine;

// Prüfwerte aus der Beschreibung des Verfahrens (Fowler, Noll, Vo): Die Summe steht in Dateien und
// im Netz und darf sich deshalb nie ändern.
TEST_CASE("Fnv1a matches the published values", "[core]") {
    STATIC_CHECK(Fnv1a{}.value() == 0xcbf29ce484222325ull);
    STATIC_CHECK(Fnv1a{}.add("a").value() == 0xaf63dc4c8601ec8cull);
    STATIC_CHECK(Fnv1a{}.add("foobar").value() == 0x85944171f73967e8ull);
}

TEST_CASE("Fnv1a gives the same sum for text, bytes and steps", "[core]") {
    constexpr std::string_view text = "foobar";
    const u64 expected = Fnv1a{}.add(text).value();
    CHECK(Fnv1a{}.add(std::as_bytes(std::span{text})).value() == expected);
    CHECK(Fnv1a{Fnv1a{}.add("foo").value()}.add("bar").value() == expected);

    // Zahlen gehen mit dem niedrigsten Byte zuerst ein, unabhängig von der Plattform.
    constexpr std::array bytes{std::byte{0x34}, std::byte{0x12}, std::byte{0}, std::byte{0},
                               std::byte{0},    std::byte{0},    std::byte{0}, std::byte{0x80}};
    CHECK(Fnv1a{}.add(u64{0x8000000000001234ull}).value() == Fnv1a{}.add(bytes).value());
}
