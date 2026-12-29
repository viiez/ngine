module;

#include <utility>
#include <vector>

module ngine.game;

import ngine.core;
import ngine.math;
import ngine.scene;
import ngine.world;

namespace ngine::game {

scene::ParticleEmitter dust_emitter(u32 count) {
    return scene::ParticleEmitter{.active = true,
                                  .shape = scene::ParticleShape::Dust,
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
        world::Entity entity = world.create("Dust");
        entity.set(world::Transform{.position = point}).set(dust_emitter());
        clouds_.emplace_back(entity.id(), clock_ + dust_lifetime);
    }
    pending_.clear();
}

} // namespace ngine::game
