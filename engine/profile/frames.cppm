module;

#include <span>
#include <vector>

// Statistik über die Zeiten vieler Frames (R7.2): Bilder pro Sekunde, Lows und Perzentile, wie sie
// der Benchmark und die Messläufe der Sandbox ausgeben. Reine Rechnung ohne Zustand.
export module ngine.profile:frames;

import ngine.core;

export namespace ngine::profile {

// Kennzahlen einer Folge von Bildzeiten. Alle Zeiten in Millisekunden.
struct FrameTimeSummary {
    u64 frames = 0;
    // Summe aller Bildzeiten.
    f64 total_ms = 0.0;
    // Frames durch Zeit, nicht das Mittel der Einzelwerte von 1000 / Bildzeit.
    f64 average_fps = 0.0;
    // 1000 durch das Mittel der langsamsten 1 % bzw. 0,1 % der Frames, mindestens eines Frames
    // („low average“ wie bei Gamers Nexus, Hardware Unboxed und CapFrameX).
    f64 low_1_fps = 0.0;
    f64 low_01_fps = 0.0;
    // Perzentile der Bildzeit (lineare Interpolation zwischen den Rängen).
    f64 p50_ms = 0.0;
    f64 p95_ms = 0.0;
    f64 p99_ms = 0.0;
    f64 p999_ms = 0.0;
    f64 max_ms = 0.0;
};

// Perzentil p (0 bis 1) einer aufsteigend sortierten Folge, linear zwischen den benachbarten
// Rängen interpoliert (wie R Typ 7 und NumPy): Rang (n - 1) * p. Leere Folge: 0.
[[nodiscard]] f64 percentile_of_sorted(std::span<const f64> sorted, f64 p) noexcept;

// Dasselbe für eine Folge in beliebiger Reihenfolge (sortiert eine Kopie).
[[nodiscard]] f64 percentile(std::span<const f64> values, f64 p);

// Mittel des langsamsten Anteils fraction (0 bis 1) einer aufsteigend sortierten Folge, mindestens
// eines Werts. Leere Folge: 0.
[[nodiscard]] f64 slowest_mean_of_sorted(std::span<const f64> sorted, f64 fraction) noexcept;

// Alle Kennzahlen einer Folge von Bildzeiten in beliebiger Reihenfolge. Leere Folge: alles 0.
[[nodiscard]] FrameTimeSummary summarize_frame_times(std::span<const f64> frame_ms);

// Indizes der count langsamsten Frames, der langsamste zuerst; bei gleicher Zeit der frühere.
[[nodiscard]] std::vector<u32> slowest_frames(std::span<const f64> frame_ms, u32 count);

} // namespace ngine::profile
