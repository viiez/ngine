module;

#include <cstddef>
#include <span>
#include <string_view>

export module ngine.core:hash;

import :types;

export namespace ngine {

// Prüfsumme FNV-1a mit 64 Bit: für kurze Texte, Kennungen und den Vergleich zweier Stände. Gleich
// auf allen Plattformen, deshalb darf sie in Dateien und im Netz stehen. Kein Schutz gegen
// absichtlich gleiche Prüfsummen.
//
// ngine.voxel rechnet seine Prüfsummen selbst (ADR 0039).
class Fnv1a {
public:
    constexpr Fnv1a() noexcept = default;
    // Setzt eine Prüfsumme fort.
    constexpr explicit Fnv1a(u64 value) noexcept : value_{value} {}

    // Ein Schritt mit einem ganzen Wert; das ist nur für Werte unter 256 dasselbe wie sein Byte.
    constexpr Fnv1a& step(u64 value) noexcept {
        value_ = (value_ ^ value) * 1099511628211ull;
        return *this;
    }
    constexpr Fnv1a& add(std::string_view text) noexcept {
        for (const char c : text) {
            step(static_cast<u8>(c));
        }
        return *this;
    }
    constexpr Fnv1a& add(std::span<const std::byte> bytes) noexcept {
        for (const std::byte b : bytes) {
            step(static_cast<u8>(b));
        }
        return *this;
    }
    // Die acht Bytes des Werts, das niedrigste zuerst.
    constexpr Fnv1a& add(u64 value) noexcept {
        for (u32 i = 0; i < 8; ++i) {
            step((value >> (i * 8)) & 0xFFu);
        }
        return *this;
    }

    [[nodiscard]] constexpr u64 value() const noexcept {
        return value_;
    }

private:
    u64 value_ = 14695981039346656037ull;
};

} // namespace ngine
