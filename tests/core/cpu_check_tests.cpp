#include <catch2/catch_test_macros.hpp>

// Auswertung der CPU-Prüfung beim Start (engine/cpu_check, ADR 0067). Dass sie vor allen
// Konstruktoren läuft, zeigt nur ein Lauf auf einer älteren CPU (docs/setup.md).

extern "C" unsigned ngine_missing_cpu_features(unsigned leaf1_ecx, unsigned leaf7_ebx,
                                               unsigned extended_ecx, unsigned xcr0);

namespace {

struct Registers {
    unsigned leaf1_ecx = 0;
    unsigned leaf7_ebx = 0;
    unsigned extended_ecx = 0;
    unsigned xcr0 = 0;
};

unsigned missing(const Registers& r) {
    return ngine_missing_cpu_features(r.leaf1_ecx, r.leaf7_ebx, r.extended_ecx, r.xcr0);
}

unsigned without(unsigned value, unsigned index) {
    return value & ~(1u << index);
}

// Werte eines Intel Core i5-4590 (Haswell, 2013), der ersten CPU mit x86-64-v3.
constexpr Registers haswell{
    .leaf1_ecx = 0x7FFAFBFF, .leaf7_ebx = 0x000027AB, .extended_ecx = 0x00000021, .xcr0 = 7};

} // namespace

TEST_CASE("CPUs with x86-64-v3 pass the check at start", "[core]") {
    CHECK(missing(haswell) == 0);
    // Mit AVX-512 stehen in XCR0 weitere Bits.
    Registers newer = haswell;
    newer.leaf7_ebx = 0xFFFFFFFF;
    newer.xcr0 = 0xE7;
    CHECK(missing(newer) == 0);
}

TEST_CASE("Older CPUs fail the check at start", "[core]") {
    // Ivy Bridge (2012): AVX und F16C, aber weder AVX2 noch FMA, BMI, LZCNT und MOVBE.
    CHECK(missing({.leaf1_ecx = 0x7FBAE3FF, .leaf7_ebx = 0x281, .extended_ecx = 1, .xcr0 = 7}) ==
          0b110111);
    CHECK(missing({}) == 0b111111);
}

TEST_CASE("Each instruction group counts on its own", "[core]") {
    Registers r = haswell;
    r.leaf7_ebx = without(haswell.leaf7_ebx, 5); // AVX2
    CHECK(missing(r) == 0b000001);
    r = haswell;
    r.leaf1_ecx = without(haswell.leaf1_ecx, 12); // FMA
    CHECK(missing(r) == 0b000010);
    for (const unsigned index : {3u, 8u}) { // BMI1, BMI2
        r = haswell;
        r.leaf7_ebx = without(haswell.leaf7_ebx, index);
        CHECK(missing(r) == 0b000100);
    }
    r = haswell;
    r.leaf1_ecx = without(haswell.leaf1_ecx, 29); // F16C
    CHECK(missing(r) == 0b001000);
    r = haswell;
    r.extended_ecx = without(haswell.extended_ecx, 5); // LZCNT
    CHECK(missing(r) == 0b010000);
    r = haswell;
    r.leaf1_ecx = without(haswell.leaf1_ecx, 22); // MOVBE
    CHECK(missing(r) == 0b100000);
}

TEST_CASE("AVX needs support from the operating system", "[core]") {
    // Virtuelle Maschinen und alte Systeme sichern die YMM-Register nicht: Dann meldet die CPU
    // AVX2, die Befehle stürzen aber ab.
    Registers r = haswell;
    r.xcr0 = 3;
    CHECK(missing(r) == 0b000011);
    r = haswell;
    r.leaf1_ecx = without(haswell.leaf1_ecx, 27); // OSXSAVE
    CHECK(missing(r) == 0b000011);
}
