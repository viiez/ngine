module;

#include <string>
#include <string_view>
#include <vector>

// Angaben zur Hardware und zum Betriebssystem (R7.2): für den Bericht des Benchmarks und später
// für empfohlene Einstellungen (PLAT-08). Dazu der Vorrang des Hauptthreads (R7.4). Plattformcode
// steht in system_linux.cpp bzw. system_windows.cpp; die Grafikkarte beschreibt rhi::Capabilities.
export module ngine.platform:system;

import ngine.core;

export namespace ngine::platform {

struct CpuInfo {
    // Name des Herstellers, z. B. „11th Gen Intel(R) Core(TM) i7-11700F @ 2.50GHz“. Leer, wenn
    // das System ihn nicht nennt.
    std::string model;
    // Kerne und Hardware-Threads; 0, wenn unbekannt.
    u32 physical_cores = 0;
    u32 logical_cores = 0;
    // SIMD-Befehlssätze, die CPU und Betriebssystem bieten, in fester Reihenfolge aus
    // simd_feature_names: sse4.2, avx, avx2, avx512f (x86), neon, sve (ARM).
    std::vector<std::string> simd_features;
};

struct SystemInfo {
    CpuInfo cpu;
    // Arbeitsspeicher insgesamt; 0, wenn unbekannt.
    u64 memory_bytes = 0;
    // Name und Version, z. B. „Ubuntu 24.04.1 LTS, Linux 6.8.0-49-generic“ oder
    // „Windows 11 Pro 24H2, Build 26100“.
    std::string os;
};

// Die SIMD-Befehlssätze, die SystemInfo nennt, in dieser Reihenfolge.
inline constexpr std::string_view simd_feature_names[] = {"sse4.2",  "avx",  "avx2",
                                                          "avx512f", "neon", "sve"};

// Fragt das Betriebssystem; dauert Millisekunden, einmal beim Start aufrufen.
[[nodiscard]] SystemInfo system_info();

// Arbeitsspeicher, den der Prozess belegt (Resident Set bzw. Working Set), und der höchste Wert
// seit dem Start; 0, wenn unbekannt. Kostet einen Aufruf des Betriebssystems (unter Linux eine
// Datei lesen), also nicht in jedem Frame.
struct ProcessMemory {
    u64 resident_bytes = 0;
    u64 peak_resident_bytes = 0;
};
[[nodiscard]] ProcessMemory process_memory();

// Der aufrufende Thread bekommt einen Kern vor allen Threads mit normaler Priorität, auch vor den
// Workern des Job-Systems. Für den Hauptthread, als Erstes in main(): Sind alle Kerne belegt,
// verdrängt Windows ihn sonst für bis zu eine Zeitscheibe (rund 31 ms), mitten im Bild. Liefert
// false, wenn das System es nicht erlaubt; unter Linux immer, weil es dort besondere Rechte
// bräuchte.
bool prioritize_this_thread() noexcept;

// Auswertung der Textdateien unter Linux (/proc/cpuinfo, /proc/meminfo, /etc/os-release). Ohne
// Plattformcode, damit die Tests sie auf jedem System prüfen.
namespace detail {

[[nodiscard]] CpuInfo parse_cpuinfo(std::string_view text);
[[nodiscard]] u64 parse_meminfo_total(std::string_view text);
// PRETTY_NAME, sonst NAME und VERSION; leer, wenn nichts davon steht.
[[nodiscard]] std::string parse_os_release_name(std::string_view text);
// VmRSS und VmHWM aus /proc/self/status.
[[nodiscard]] ProcessMemory parse_process_status(std::string_view text);

} // namespace detail

} // namespace ngine::platform
