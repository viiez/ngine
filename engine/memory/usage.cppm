module;

#include <string_view>

export module ngine.memory:usage;

import ngine.core;

export namespace ngine::memory {

// Wofür Speicher gebraucht wird. Wer selbst Speicher verwaltet (ObjectPool, die Welt für flecs),
// verbucht ihn in genau einer Kategorie; so sehen wir, welches System wie viel verbraucht.
enum class Category : u8 {
    General,
    Rendering,
    World,
    Jobs,
    Scripting,
    Network,
    Audio,
    Tools,
};
inline constexpr usize category_count = 8;

[[nodiscard]] std::string_view to_string(Category category) noexcept;

struct Stats {
    // Belegte Bytes jetzt und höchstens seit dem Start.
    usize current = 0;
    usize peak = 0;
    // Anzahl der Allokationen seit dem Start.
    u64 allocations = 0;
};

[[nodiscard]] Stats stats(Category category) noexcept;

// Für Allokatoren: verbuchen belegten bzw. freigegebenen Speicher. Threadsicher.
void record_allocation(Category category, usize bytes) noexcept;
void record_deallocation(Category category, usize bytes) noexcept;

} // namespace ngine::memory
