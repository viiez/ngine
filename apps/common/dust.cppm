module;

#include <utility>
#include <vector>

// Staub beim Graben (R6.8, REND-21): Jeder Pinselstrich wirbelt eine Wolke auf, eine Entity mit
// ParticleEmitter (Ausbruch beim Erscheinen) an der getroffenen Stelle, die nach einigen Sekunden
// wieder verschwindet. Wie Spielersteuerung.cs für Figuren ohne Skript; im Netz auf dem Server,
// die Clients bekommen die Wolke repliziert.
export module app.dust;

import ngine.core;
import ngine.math;
import ngine.render;
import ngine.world;

namespace app {

using namespace ngine;

export {

    // Emitter einer Staubwolke: count erdfarbene Partikel auf einmal, kein Dauerstrom.
    [[nodiscard]] render::ParticleEmitter dust_emitter(u32 count = 24);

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

} // export

render::ParticleEmitter dust_emitter(u32 count) {
    return render::ParticleEmitter{.active = true,
                                   .shape = render::ParticleShape::Dust,
                                   .rate = 0.0f,
                                   .burst = count,
                                   .lifetime = 1.8f,
                                   .lifetime_spread = 0.4f,
                                   .speed = 1.6f,
                                   .speed_spread = 0.5f,
                                   .spread_angle = 0.9f,
                                   .radius = 0.25f,
                                   .size_start = 0.25f,
                                   .size_end = 0.9f,
                                   .spin = 0.5f,
                                   .color_start = {0.42f, 0.34f, 0.25f},
                                   .alpha_start = 0.7f,
                                   .color_end = {0.5f, 0.44f, 0.36f},
                                   .alpha_end = 0.0f,
                                   .gravity = 2.0f,
                                   .drag = 2.5f,
                                   .wind = 0.6f,
                                   .turbulence = 0.3f};
}

void DustPuffs::update(world::World& world, f64 dt) {
    clock_ += dt;
    std::erase_if(clouds_, [&](const std::pair<u64, f64>& cloud) {
        if (cloud.second > clock_) {
            return false;
        }
        if (world.alive(cloud.first)) {
            world.destroy(cloud.first);
        }
        return true;
    });
    for (const math::DVec3 point : pending_) {
        world::Entity entity = world.create("Staub");
        entity.set(world::Transform{.position = point}).set(dust_emitter());
        clouds_.emplace_back(entity.id(), clock_ + dust_lifetime);
    }
    pending_.clear();
}

} // namespace app
