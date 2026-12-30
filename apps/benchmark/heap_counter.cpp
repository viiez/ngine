// Zählt Anforderungen auf dem Heap (R7.4, Befund S5): ersetzt operator new für das ganze Programm.
// Nur in ngine_benchmark, damit Spiel, Editor und Tests den gewöhnlichen Heap behalten. Keine
// Moduleinheit, weil die ersetzbaren Funktionen zum globalen Modul gehören; benchmark.heap macht
// die Zähler zugänglich.
//
// Die übrigen Formen (new[], nothrow, delete[]) rufen nach dem Standard diese hier auf. malloc() in
// C-Bibliotheken und in DLLs bleibt ungezählt.
//
// Mit einem Sanitizer (NGINE_COUNT_HEAP=0) ersetzt schon dessen Laufzeit operator new und prüft
// damit; die Zähler bleiben dann bei null.
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <new>
#if defined(_WIN32)
#include <malloc.h>
#endif

namespace {

// Ein Zähler je Thread auf eigener Cache-Zeile, damit das Zählen die Messung nicht stört. Threads
// jenseits der Plätze teilen sich den letzten.
struct alignas(64) Counter {
    std::atomic<std::uint64_t> value{0};
};
constinit std::array<Counter, 256> counters;
constinit std::atomic<std::size_t> threads{0};
constinit thread_local Counter* own_counter = nullptr;

Counter& counter() noexcept {
    if (own_counter == nullptr) {
        const std::size_t slot = threads.fetch_add(1, std::memory_order_relaxed);
        own_counter = &counters[std::min(slot, counters.size() - 1)];
    }
    return *own_counter;
}

} // namespace

extern "C" std::uint64_t ngine_thread_allocations() noexcept {
    return counter().value.load(std::memory_order_relaxed);
}

extern "C" std::uint64_t ngine_process_allocations() noexcept {
    std::uint64_t sum = 0;
    const std::size_t used = std::min(threads.load(std::memory_order_relaxed), counters.size());
    for (std::size_t i = 0; i < used; ++i) {
        sum += counters[i].value.load(std::memory_order_relaxed);
    }
    return sum;
}

#if NGINE_COUNT_HEAP

namespace {

void* checked(void* memory) {
    if (memory == nullptr) {
        throw std::bad_alloc{};
    }
    return memory;
}

} // namespace

void* operator new(std::size_t size) {
    counter().value.fetch_add(1, std::memory_order_relaxed);
    return checked(std::malloc(std::max<std::size_t>(size, 1)));
}

void operator delete(void* memory) noexcept {
    std::free(memory);
}

void operator delete(void* memory, std::size_t /*size*/) noexcept {
    std::free(memory);
}

void* operator new(std::size_t size, std::align_val_t alignment) {
    counter().value.fetch_add(1, std::memory_order_relaxed);
    const auto align = static_cast<std::size_t>(alignment);
    // aligned_alloc() verlangt ein Vielfaches der Ausrichtung.
    const std::size_t rounded = (std::max<std::size_t>(size, 1) + align - 1) / align * align;
#if defined(_WIN32)
    return checked(_aligned_malloc(rounded, align));
#else
    return checked(std::aligned_alloc(align, rounded));
#endif
}

void operator delete(void* memory, std::align_val_t /*alignment*/) noexcept {
#if defined(_WIN32)
    _aligned_free(memory);
#else
    std::free(memory);
#endif
}

void operator delete(void* memory, std::size_t /*size*/, std::align_val_t alignment) noexcept {
    operator delete(memory, alignment);
}

#endif
