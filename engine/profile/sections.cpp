module;

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <mutex>
#include <span>
#include <string>
#include <string_view>

module ngine.profile;

import ngine.core;

namespace ngine::profile {

namespace {

struct Slot {
    std::atomic<u64> ns{0};
    std::atomic<u32> calls{0};
    std::atomic<u64> allocations{0};
};

// Feste Plätze statt Container, die wachsen: Messen und Lesen laufen ohne Sperre. Namen werden
// unter der Sperre geschrieben, bevor count sie freigibt (release), und nur bis count gelesen.
struct Registry {
    std::array<Slot, max_sections> slots;
    std::array<std::string, max_sections> names;
    std::atomic<u32> count{0};
    std::atomic<bool> enabled{false};
    std::mutex mutex;
};

Registry& registry() {
    static Registry instance;
    return instance;
}

std::atomic<AllocationCounter> allocation_counter{nullptr};

} // namespace

SectionId register_section(std::string_view name) {
    Registry& r = registry();
    const std::scoped_lock lock{r.mutex};
    const u32 count = r.count.load(std::memory_order_relaxed);
    for (u32 i = 0; i < count; ++i) {
        if (r.names[i] == name) {
            return static_cast<SectionId>(i);
        }
    }
    if (count >= overflow_section) {
        if (count == overflow_section) {
            r.names[overflow_section] = "(others)";
            r.count.store(max_sections, std::memory_order_release);
        }
        return overflow_section;
    }
    r.names[count] = std::string{name};
    r.count.store(count + 1, std::memory_order_release);
    return static_cast<SectionId>(count);
}

u32 section_count() noexcept {
    return registry().count.load(std::memory_order_acquire);
}

std::string_view section_name(SectionId id) noexcept {
    const Registry& r = registry();
    return id < r.count.load(std::memory_order_acquire) ? std::string_view{r.names[id]}
                                                        : std::string_view{};
}

void set_sections_enabled(bool on) noexcept {
    registry().enabled.store(on, std::memory_order_relaxed);
}

bool sections_enabled() noexcept {
    return registry().enabled.load(std::memory_order_relaxed);
}

u64 now_ns() noexcept {
    return static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                std::chrono::steady_clock::now().time_since_epoch())
                                .count());
}

void set_allocation_counter(AllocationCounter counter) noexcept {
    allocation_counter.store(counter, std::memory_order_relaxed);
}

u64 thread_allocations() noexcept {
    const AllocationCounter counter = allocation_counter.load(std::memory_order_relaxed);
    return counter != nullptr ? counter() : 0;
}

void add_section_time(SectionId id, u64 ns, u64 allocations) noexcept {
    if (id >= max_sections) {
        return;
    }
    Slot& slot = registry().slots[id];
    slot.ns.fetch_add(ns, std::memory_order_relaxed);
    slot.calls.fetch_add(1, std::memory_order_relaxed);
    slot.allocations.fetch_add(allocations, std::memory_order_relaxed);
}

u32 take_section_times(std::span<SectionTime> out) noexcept {
    Registry& r = registry();
    const u32 count =
        std::min<u32>(r.count.load(std::memory_order_acquire), static_cast<u32>(out.size()));
    for (u32 i = 0; i < count; ++i) {
        out[i].ns = r.slots[i].ns.exchange(0, std::memory_order_relaxed);
        out[i].calls = r.slots[i].calls.exchange(0, std::memory_order_relaxed);
        out[i].allocations = r.slots[i].allocations.exchange(0, std::memory_order_relaxed);
    }
    return count;
}

} // namespace ngine::profile
