#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <thread>
#include <vector>

import ngine.core;
import ngine.platform;

using namespace ngine;

namespace {

// Auszug aus /proc/cpuinfo eines i7-11700F: 2 Kerne mit je 2 Threads.
constexpr const char* x86_cpuinfo = R"(processor	: 0
vendor_id	: GenuineIntel
model name	: 11th Gen Intel(R) Core(TM) i7-11700F @ 2.50GHz
physical id	: 0
core id		: 0
flags		: fpu sse4_1 sse4_2 avx avx2 fma avx512f avx512vl

processor	: 1
model name	: 11th Gen Intel(R) Core(TM) i7-11700F @ 2.50GHz
physical id	: 0
core id		: 1
flags		: fpu sse4_1 sse4_2 avx avx2 fma avx512f avx512vl

processor	: 2
physical id	: 0
core id		: 0

processor	: 3
physical id	: 0
core id		: 1
)";

// ARM ohne Kern-IDs (Raspberry Pi 5).
constexpr const char* arm_cpuinfo = R"(processor	: 0
Features	: fp asimd evtstrm aes pmull sha1 sha2 crc32 atomics fphp asimdhp cpuid asimdrdm
processor	: 1
Features	: fp asimd evtstrm aes pmull sha1 sha2 crc32 atomics fphp asimdhp cpuid asimdrdm
Model		: Raspberry Pi 5 Model B Rev 1.0
)";

} // namespace

TEST_CASE("Linux cpuinfo yields model, cores and SIMD features", "[platform]") {
    const auto x86 = platform::detail::parse_cpuinfo(x86_cpuinfo);
    CHECK(x86.model == "11th Gen Intel(R) Core(TM) i7-11700F @ 2.50GHz");
    CHECK(x86.logical_cores == 4);
    CHECK(x86.physical_cores == 2);
    // Feste Reihenfolge; avx512vl zählt nicht als avx512f, sse4_1 nicht als sse4.2.
    CHECK(x86.simd_features == std::vector<std::string>{"sse4.2", "avx", "avx2", "avx512f"});

    const auto arm = platform::detail::parse_cpuinfo(arm_cpuinfo);
    CHECK(arm.model == "Raspberry Pi 5 Model B Rev 1.0");
    CHECK(arm.logical_cores == 2);
    CHECK(arm.physical_cores == 2);
    // asimdhp und asimdrdm sind nicht asimd; sve fehlt.
    CHECK(arm.simd_features == std::vector<std::string>{"neon"});

    const auto empty = platform::detail::parse_cpuinfo("");
    CHECK(empty.model.empty());
    CHECK(empty.logical_cores == 0);
    CHECK(empty.simd_features.empty());
}

TEST_CASE("Linux meminfo and os-release are parsed", "[platform]") {
    CHECK(platform::detail::parse_meminfo_total("MemTotal:       16303856 kB\nMemFree: 1 kB\n") ==
          u64{16303856} * 1024);
    CHECK(platform::detail::parse_meminfo_total("MemFree: 1 kB\n") == 0);

    CHECK(platform::detail::parse_os_release_name(
              "NAME=\"Ubuntu\"\nVERSION=\"24.04.1 LTS (Noble Numbat)\"\n"
              "PRETTY_NAME=\"Ubuntu 24.04.1 LTS\"\nID=ubuntu\n") == "Ubuntu 24.04.1 LTS");
    CHECK(platform::detail::parse_os_release_name("NAME=Arch\nVERSION='rolling'\n") ==
          "Arch rolling");
    CHECK(platform::detail::parse_os_release_name("ID=empty\n").empty());
}

// Auf jedem Rechner der Tests gibt es mindestens einen Thread, Speicher und einen Namen des
// Betriebssystems; das Modell der CPU nennen manche virtuelle Maschinen nicht.
TEST_CASE("System info of the running machine is plausible", "[platform]") {
    const auto info = platform::system_info();
    CHECK(info.cpu.logical_cores >= 1);
    CHECK(info.cpu.physical_cores >= 1);
    CHECK(info.cpu.physical_cores <= info.cpu.logical_cores);
    CHECK(info.memory_bytes > u64{256} * 1024 * 1024);
    CHECK_FALSE(info.os.empty());
    for (const std::string& feature : info.cpu.simd_features) {
        CHECK(std::ranges::find(platform::simd_feature_names, feature) !=
              std::ranges::end(platform::simd_feature_names));
    }
}

TEST_CASE("Process memory is parsed and plausible", "[platform]") {
    const platform::ProcessMemory parsed = platform::detail::parse_process_status(
        "Name:\tngine\nVmPeak:\t  900000 kB\nVmHWM:\t    8192 kB\nVmRSS:\t    4096 kB\n");
    CHECK(parsed.resident_bytes == u64{4096} * 1024);
    CHECK(parsed.peak_resident_bytes == u64{8192} * 1024);
    // Der laufende Prozess belegt Speicher, höchstens so viel wie der Rechner hat.
    const platform::ProcessMemory memory = platform::process_memory();
    CHECK(memory.resident_bytes > 0);
    CHECK(memory.peak_resident_bytes >= memory.resident_bytes);
    CHECK(memory.resident_bytes < platform::system_info().memory_bytes);
}

TEST_CASE("Only Windows gives a thread priority without special rights", "[platform]") {
    // In einem eigenen Thread, damit die anderen Tests normal weiterlaufen.
    bool granted = false;
    std::thread{[&] { granted = platform::prioritize_this_thread(); }}.join();
#ifdef _WIN32
    CHECK(granted);
#else
    CHECK_FALSE(granted);
#endif
}
