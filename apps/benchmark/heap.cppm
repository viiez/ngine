module;

#include <cstdint>

// Anforderungen auf dem Heap seit dem Start (R7.4), gezählt in heap_counter.cpp.
export module benchmark.heap;

import ngine.core;
import ngine.memory;

// Deklarationen mit extern "C" gehören zum globalen Modul, auch hier.
extern "C" std::uint64_t ngine_thread_allocations() noexcept;
extern "C" std::uint64_t ngine_process_allocations() noexcept;

namespace benchmark {

using namespace ngine;

// Des aufrufenden Threads, für profile::set_allocation_counter().
export [[nodiscard]] u64 thread_allocations() noexcept {
    return ngine_thread_allocations();
}

// Aller Threads, samt denen von flecs: Es holt seinen Speicher mit malloc(), und ngine.world
// verbucht ihn.
export [[nodiscard]] u64 process_allocations() noexcept {
    return ngine_process_allocations() + memory::stats(memory::Category::World).allocations;
}

} // namespace benchmark
