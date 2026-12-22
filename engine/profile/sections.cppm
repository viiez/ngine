module;

#include <span>
#include <string_view>

// CPU-Zeit je Abschnitt ohne Tracy (R7.2): benannte Abschnitte, deren Zeiten sich über einen Frame
// aufsummieren, auch aus mehreren Threads. Der Benchmark liest sie einmal je Frame und setzt sie
// zurück. Ausgeschaltet (Vorgabe) kostet ein Abschnitt nur das Lesen eines Schalters. Setzen mit
// NGINE_PROFILE_SECTION bzw. NGINE_PROFILE_SYSTEM aus <ngine/profile.hpp>.
export module ngine.profile:sections;

import ngine.core;

export namespace ngine::profile {

// Nummer eines Abschnitts (register_section()).
using SectionId = u16;
inline constexpr u32 max_sections = 256;

// Sammelt alle Namen, für die kein eigener Platz mehr frei ist.
inline constexpr SectionId overflow_section = max_sections - 1;

// Meldet einen Abschnitt an; derselbe Name liefert dieselbe Nummer. Threadsicher. Ab dem
// max_sections-ten Namen landen alle weiteren gemeinsam in overflow_section („(weitere)“):
// Messen darf ein Programm nicht abbrechen.
[[nodiscard]] SectionId register_section(std::string_view name);
// Zahl der angemeldeten Abschnitte; Nummern laufen von 0 bis section_count() - 1.
[[nodiscard]] u32 section_count() noexcept;
// Name eines angemeldeten Abschnitts, lebt bis zum Ende des Programms. Unbekannt: leer.
[[nodiscard]] std::string_view section_name(SectionId id) noexcept;

// Schaltet die Messung ein oder aus (Vorgabe: aus).
void set_sections_enabled(bool on) noexcept;
[[nodiscard]] bool sections_enabled() noexcept;

// Monotone Zeit in Nanosekunden (steady_clock).
[[nodiscard]] u64 now_ns() noexcept;
// Zählt ns und einen Aufruf zum Abschnitt id.
void add_section_time(SectionId id, u64 ns) noexcept;

struct SectionTime {
    // Summe über alle Threads.
    u64 ns = 0;
    u32 calls = 0;
};

// Schreibt die Summen je Abschnitt seit dem letzten Aufruf nach out (Index = Nummer) und setzt
// sie auf null; einmal je Frame aufrufen. Liefert, wie viele Plätze geschrieben wurden
// (höchstens out.size() und section_count()).
u32 take_section_times(std::span<SectionTime> out) noexcept;

// Misst die Zeit von der Erzeugung bis zum Ende des Blocks, wenn die Messung beim Betreten an ist.
class SectionScope {
public:
    explicit SectionScope(SectionId id) noexcept : id_{id}, active_{sections_enabled()} {
        if (active_) {
            start_ = now_ns();
        }
    }
    ~SectionScope() {
        if (active_) {
            add_section_time(id_, now_ns() - start_);
        }
    }
    SectionScope(const SectionScope&) = delete;
    SectionScope& operator=(const SectionScope&) = delete;

private:
    SectionId id_;
    bool active_;
    u64 start_ = 0;
};

} // namespace ngine::profile
