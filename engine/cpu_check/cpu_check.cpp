// Prüft vor allem anderen, ob die CPU den Befehlssatz der Engine kann (x86-64-v3, ADR 0067). Ohne
// diese Prüfung endete das Programm auf einer älteren CPU wortlos mit „Illegal instruction“, oft
// schon in einem Konstruktor vor main().
//
// Diese Datei ist als einzige für jede x86-64-CPU übersetzt. Deshalb keine Module, keine
// Standardbibliothek und keine Inline-Funktionen anderer Header: Der Linker behält von ihnen nur
// eine Fassung, und das könnte die mit AVX2 aus einer anderen Datei sein.
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <intrin.h>
#include <windows.h>
#else
#include <cpuid.h>
#include <unistd.h>
#endif

namespace {

constexpr unsigned bit(unsigned index) {
    return 1u << index;
}

constexpr char message[] =
    "NGine needs a CPU with AVX2, FMA and BMI2 (x86-64-v3: Intel Haswell from 2013, AMD Zen from "
    "2017 or newer). This CPU, or the virtual machine, does not offer them.\n";

} // namespace

// Was zu x86-64-v3 fehlt, ein Bit je Gruppe; 0 heißt, alles ist da. Eingaben sind die Register von
// CPUID (Blatt 1 ECX, Blatt 7 EBX, Blatt 0x80000001 ECX) und XCR0. Ohne Zustand, für
// tests/core/cpu_check_tests.cpp.
extern "C" unsigned ngine_missing_cpu_features(unsigned leaf1_ecx, unsigned leaf7_ebx,
                                               unsigned extended_ecx, unsigned xcr0) {
    // Das Betriebssystem muss die YMM-Register beim Threadwechsel sichern (OSXSAVE, dann XCR0).
    const bool ymm = (leaf1_ecx & bit(27)) != 0 && (xcr0 & 6u) == 6u;
    unsigned missing = 0;
    if (!ymm || (leaf1_ecx & bit(28)) == 0 || (leaf7_ebx & bit(5)) == 0) {
        missing |= bit(0); // AVX, AVX2
    }
    if (!ymm || (leaf1_ecx & bit(12)) == 0) {
        missing |= bit(1); // FMA
    }
    if ((leaf7_ebx & bit(3)) == 0 || (leaf7_ebx & bit(8)) == 0) {
        missing |= bit(2); // BMI1, BMI2
    }
    if ((leaf1_ecx & bit(29)) == 0) {
        missing |= bit(3); // F16C
    }
    if ((extended_ecx & bit(5)) == 0) {
        missing |= bit(4); // LZCNT
    }
    if ((leaf1_ecx & bit(22)) == 0) {
        missing |= bit(5); // MOVBE
    }
    return missing;
}

#if defined(_WIN32)

namespace {

int __cdecl check_cpu() {
    int leaf0[4] = {};
    int leaf1[4] = {};
    int leaf7[4] = {};
    int extended[4] = {};
    __cpuid(leaf0, 0);
    __cpuid(leaf1, 1);
    if (leaf0[0] >= 7) {
        __cpuidex(leaf7, 7, 0);
    }
    __cpuid(extended, static_cast<int>(0x80000001u));
    const unsigned leaf1_ecx = static_cast<unsigned>(leaf1[2]);
    const unsigned xcr0 =
        (leaf1_ecx & bit(27)) != 0 ? static_cast<unsigned>(_xgetbv(0) & 0xFFFFFFFFu) : 0u;
    if (ngine_missing_cpu_features(leaf1_ecx, static_cast<unsigned>(leaf7[1]),
                                   static_cast<unsigned>(extended[2]), xcr0) != 0) {
        DWORD written = 0;
        WriteFile(GetStdHandle(STD_ERROR_HANDLE), message, sizeof(message) - 1, &written, nullptr);
        ExitProcess(1);
    }
    return 0;
}

} // namespace

// Die Laufzeitbibliothek ruft die Funktionen in .CRT$XI* vor den Konstruktoren (.CRT$XC*) auf.
#pragma section(".CRT$XIB", long, read)
extern "C" __declspec(allocate(".CRT$XIB")) int(__cdecl* const ngine_check_cpu_entry)() = check_cpu;
#pragma comment(linker, "/INCLUDE:ngine_check_cpu_entry")

#else

namespace {

#if defined(__clang__)
__attribute__((no_sanitize("address", "thread", "undefined")))
#endif
void check_cpu(int /*argc*/, char** /*argv*/, char** /*environment*/) {
    unsigned a = 0;
    unsigned b = 0;
    unsigned c = 0;
    unsigned d = 0;
    unsigned leaf1_ecx = 0;
    unsigned leaf7_ebx = 0;
    unsigned extended_ecx = 0;
    unsigned xcr0 = 0;
    unsigned high = 0;
    __get_cpuid(1, &a, &b, &leaf1_ecx, &d);
    __get_cpuid_count(7, 0, &a, &leaf7_ebx, &c, &d);
    __get_cpuid(0x80000001u, &a, &b, &extended_ecx, &d);
    if ((leaf1_ecx & bit(27)) != 0) {
        __asm__("xgetbv" : "=a"(xcr0), "=d"(high) : "c"(0));
    }
    if (ngine_missing_cpu_features(leaf1_ecx, leaf7_ebx, extended_ecx, xcr0) != 0) {
        [[maybe_unused]] const auto written = write(STDERR_FILENO, message, sizeof(message) - 1);
        _exit(1);
    }
}

// Der Lader ruft .preinit_array vor allen Konstruktoren auf, auch vor denen der Bibliotheken.
__attribute__((section(".preinit_array"), used)) void (*const check_cpu_entry)(int, char**,
                                                                               char**) = check_cpu;

} // namespace

#endif
