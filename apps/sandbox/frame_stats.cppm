module;

#include <array>

// Werte, die die Sandbox in jedem Frame an den Profiler meldet.
export module sandbox.frame_stats;

import ngine.core;
import ngine.memory;
import ngine.profile;

namespace sandbox {

namespace {

using ngine::memory::Category;

// Tracy verlangt Plot-Namen, die statisch leben. Reihenfolge wie in memory::Category.
constexpr std::array<const char*, ngine::memory::category_count> plot_names{
    "Memory general (bytes)", "Memory rendering (bytes)", "Memory world (bytes)",
    "Memory jobs (bytes)",    "Memory scripting (bytes)", "Memory network (bytes)",
    "Memory audio (bytes)",   "Memory tools (bytes)",
};
static_assert(static_cast<ngine::usize>(Category::Tools) + 1 == plot_names.size());

} // namespace

// Meldet den aktuellen Verbrauch jeder Speicherkategorie als Tracy-Plot. Einmal pro Frame aufrufen.
export void report_memory() noexcept {
    if constexpr (ngine::profile::enabled) {
        for (ngine::usize i = 0; i < plot_names.size(); ++i) {
            const auto stats = ngine::memory::stats(static_cast<Category>(i));
            ngine::profile::plot(plot_names[i], static_cast<ngine::f64>(stats.current));
        }
    }
}

} // namespace sandbox
