module;

#include <chrono>

// Takt der Bilder ohne Fenster: dedizierter Server, Clients und Bots ohne Bild.
export module ngine.game:tick_clock;

import ngine.core;

export namespace ngine::game {

// Taktet Bilder mit 60 Hz. Wer mehr als eine Viertelsekunde zurückliegt (Laden, Haltepunkt),
// fängt neu an, statt hunderte Bilder nachzuholen.
class TickClock {
public:
    // Wartet bis zum nächsten Bild; false, wenn dessen Zeit schon vorbei ist.
    bool wait();
    [[nodiscard]] u64 resets() const noexcept {
        return resets_;
    }

private:
    std::chrono::steady_clock::time_point next_ = std::chrono::steady_clock::now();
    u64 resets_ = 0;
};

} // namespace ngine::game
