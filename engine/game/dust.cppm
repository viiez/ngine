module;

#include <utility>
#include <vector>

// Staub beim Graben (R6.8, REND-21): Jeder Pinselstrich wirbelt eine Wolke auf, eine Entity mit
// ParticleEmitter (Ausbruch beim Erscheinen) an der getroffenen Stelle, die nach einigen Sekunden
// wieder verschwindet. Wie PlayerController.cs für Figuren ohne Skript; im Netz auf dem Server,
// die Clients bekommen die Wolke repliziert.
export module ngine.game:dust;

import ngine.core;
import ngine.math;
import ngine.scene;
import ngine.world;

export namespace ngine::game {

// Emitter einer Staubwolke: count erdfarbene Partikel auf einmal, kein Dauerstrom.
[[nodiscard]] scene::ParticleEmitter dust_emitter(u32 count = 24);

// Wie lange eine Staubwolke lebt, bevor DustPuffs sie entfernt (Sekunden).
inline constexpr f64 dust_lifetime = 3.0;

// Wolken, die noch entstehen bzw. leben. add() merkt sich nur die Stelle; update() legt die
// Entities an und entfernt alte, außerhalb von Abfragen über die Welt.
class DustPuffs {
public:
    void add(math::DVec3 point) {
        pending_.push_back(point);
    }
    void update(world::World& world, f64 dt);
    [[nodiscard]] usize alive() const noexcept {
        return clouds_.size();
    }

private:
    std::vector<math::DVec3> pending_;
    // Entity und Zeit ihres Endes.
    std::vector<std::pair<u64, f64>> clouds_;
    f64 clock_ = 0.0;
};

} // namespace ngine::game
