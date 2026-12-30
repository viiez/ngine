module;

#include <bit>

export module ngine.memory:align;

import ngine.core;

export namespace ngine::memory {

[[nodiscard]] constexpr bool is_power_of_two(usize value) noexcept {
    return std::has_single_bit(value);
}

// Rundet value auf das nächste Vielfache von alignment auf (Zweierpotenz).
[[nodiscard]] constexpr usize align_up(usize value, usize alignment) noexcept {
    return (value + alignment - 1) & ~(alignment - 1);
}

} // namespace ngine::memory
