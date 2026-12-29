module;

#include <chrono>
#include <thread>

module ngine.game;

import ngine.core;
import ngine.profile;

namespace ngine::game {

bool TickClock::wait() {
    next_ += std::chrono::microseconds{16'667};
    const auto now = std::chrono::steady_clock::now();
    const bool on_time = now <= next_;
    if (now > next_ + std::chrono::milliseconds{250}) {
        next_ = now;
        ++resets_;
    } else if (now < next_) {
        std::this_thread::sleep_until(next_);
    }
    profile::frame_mark();
    return on_time;
}

} // namespace ngine::game
