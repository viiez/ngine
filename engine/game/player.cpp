module;

#include <algorithm>
#include <optional>
#include <span>
#include <string_view>

module ngine.game;

import ngine.core;
import ngine.input;
import ngine.math;
import ngine.physics;
import ngine.reflect;
import ngine.world;
import ngine.terrain;
import ngine.voxel;

namespace ngine::game {

using math::DVec3;
using math::Vec3;

namespace {

[[nodiscard]] math::Quat yaw_rotation(f32 yaw) {
    return math::angle_axis(yaw, {0.0f, 1.0f, 0.0f});
}

} // namespace

void register_types(reflect::TypeRegistry& types) {
    if (types.find<CameraView>() == nullptr) {
        types.add<CameraView>("CameraView")
            .value("FirstPerson", CameraView::FirstPerson)
            .value("Shoulder", CameraView::Shoulder);
    }
    if (types.find<PlayerInput>() == nullptr) {
        // Blick und Kamera gehen an die Clients (R5.2): Der Client startet mit dem Blick seiner
        // Figur und stellt die Kamera wie der Server.
        types.add<PlayerInput>("PlayerInput")
            .replicated()
            .field("yaw", &PlayerInput::yaw)
            .hint(reflect::Hint::Angle)
            .field("pitch", &PlayerInput::pitch)
            .hint(reflect::Hint::Angle)
            .range(-1.55, 1.55)
            .field("view", &PlayerInput::view)
            .field("eye_height", &PlayerInput::eye_height)
            .range(0.1, 10.0, 0.01)
            .field("shoulder_distance", &PlayerInput::shoulder_distance)
            .range(0.0, 20.0, 0.05)
            .field("shoulder_side", &PlayerInput::shoulder_side)
            .range(-5.0, 5.0, 0.05)
            .field("dig_radius", &PlayerInput::dig_radius)
            .range(0.1, 10.0, 0.05)
            .local()
            .field("dig_reach", &PlayerInput::dig_reach)
            .range(0.5, 50.0, 0.1)
            .local()
            .field("look_speed", &PlayerInput::look_speed)
            .range(0.0001, 0.05, 0.0001)
            .local();
    }
    if (types.find<Flashlight>() == nullptr) {
        types.add<Flashlight>("Flashlight")
            .replicated()
            .field("height", &Flashlight::height)
            .range(0.0, 3.0, 0.01)
            .field("side", &Flashlight::side)
            .range(-1.0, 1.0, 0.01)
            .field("forward", &Flashlight::forward)
            .range(-1.0, 1.0, 0.01);
    }
}

PlayerControls player_controls(const input::ActionState& actions) {
    const input::ActionValue& move = actions.value("move");
    const input::ActionValue& look = actions.value("look");
    return PlayerControls{.right = move.x,
                          .forward = move.y,
                          .look_x = look.x,
                          .look_y = look.y,
                          .run = actions.down("fast"),
                          .crouch = actions.down("crouch"),
                          .jump = actions.pressed("jump"),
                          .switch_view = actions.pressed("camera"),
                          .dig = actions.down("dig")};
}

PlayerControls player_controls(const input::ActionMap& map,
                               std::span<const input::ActionValue> values) {
    const auto value = [&](std::string_view name) {
        const auto index = map.find(name);
        return index && *index < values.size() ? values[*index] : input::ActionValue{};
    };
    const input::ActionValue move = value("move");
    return PlayerControls{.right = move.x,
                          .forward = move.y,
                          .run = value("fast").down,
                          .crouch = value("crouch").down,
                          .jump = value("jump").pressed,
                          .switch_view = value("camera").pressed,
                          .dig = value("dig").down};
}

world::Entity find_player(world::World& world) {
    u64 best = 0;
    world.each<const PlayerInput, const physics::CharacterController>(
        [&](world::Entity entity, const PlayerInput&, const physics::CharacterController&) {
            if (best == 0 || entity.id() < best) {
                best = entity.id();
            }
        });
    return best != 0 ? world.entity(best) : world::Entity{};
}

world::Entity create_figure(world::World& world, DVec3 position, f32 yaw) {
    return world.create("Player")
        .set(world::Transform{.position = position})
        .set(physics::CharacterController{})
        .set(PlayerInput{.yaw = yaw})
        .set(terrain::TerrainObserver{})
        .set(world::Interpolated{});
}

math::Quat view_rotation(const PlayerInput& player) {
    return yaw_rotation(player.yaw) * math::angle_axis(player.pitch, {1.0f, 0.0f, 0.0f});
}

void apply_controls(world::Entity player, const PlayerControls& controls) {
    auto* input = player.get_mut<PlayerInput>();
    if (input == nullptr) {
        return;
    }
    input->yaw -= controls.look_x * input->look_speed;
    input->pitch = std::clamp(input->pitch - controls.look_y * input->look_speed, -1.55f, 1.55f);
    if (controls.switch_view) {
        input->view =
            input->view == CameraView::FirstPerson ? CameraView::Shoulder : CameraView::FirstPerson;
    }
    if (auto* transform = player.get_mut<world::Transform>()) {
        transform->rotation = yaw_rotation(input->yaw);
    }
    apply_motion(player, input->yaw, controls);
}

void apply_motion(world::Entity player, f32 yaw, const PlayerControls& controls) {
    auto* motion = player.get_mut<physics::CharacterMotion>();
    if (motion == nullptr) {
        // Die Physik legt den Zustand im ersten Schritt an.
        return;
    }
    const math::Quat facing = yaw_rotation(yaw);
    const Vec3 forward = facing * Vec3{0.0f, 0.0f, -1.0f};
    const Vec3 right = facing * Vec3{1.0f, 0.0f, 0.0f};
    Vec3 move = forward * controls.forward + right * controls.right;
    move.y = 0.0f;
    if (math::length(move) > 1.0f) {
        move = math::normalize(move);
    }
    motion->move = move;
    motion->run = controls.run;
    motion->crouch = controls.crouch;
    motion->jump = motion->jump || controls.jump;
}

void aim_flashlights(world::World& world) {
    world.each<const Flashlight>([](world::Entity entity, const Flashlight& lamp) {
        const world::Entity figure = entity.parent();
        const auto* input = figure ? figure.get<PlayerInput>() : nullptr;
        auto* transform = entity.get_mut<world::Transform>();
        if (input == nullptr || transform == nullptr) {
            return;
        }
        f32 height = lamp.height;
        const auto* controller = figure.get<physics::CharacterController>();
        const auto* motion = figure.get<physics::CharacterMotion>();
        if (controller != nullptr && motion != nullptr && motion->crouched &&
            controller->height > 0) {
            height *= controller->crouch_height / controller->height;
        }
        transform->position = DVec3{static_cast<f64>(lamp.side), static_cast<f64>(height),
                                    -static_cast<f64>(lamp.forward)};
        transform->rotation = math::angle_axis(input->pitch, {1.0f, 0.0f, 0.0f});
        entity.modified<world::Transform>();
    });
}

PlayerView player_view(world::Entity player, const physics::PhysicsWorld& physics) {
    PlayerView view;
    const auto* input = player.get<PlayerInput>();
    const auto* transform = player.get<world::WorldTransform>();
    if (input == nullptr || transform == nullptr) {
        return view;
    }
    f32 eye_height = input->eye_height;
    const auto* controller = player.get<physics::CharacterController>();
    const auto* motion = player.get<physics::CharacterMotion>();
    if (controller != nullptr && motion != nullptr && motion->crouched && controller->height > 0) {
        eye_height *= controller->crouch_height / controller->height;
    }
    view.eye = transform->position() + DVec3{0.0, static_cast<f64>(eye_height), 0.0};
    view.rotation = view_rotation(*input);
    view.position = view.eye;
    if (input->view == CameraView::Shoulder) {
        const Vec3 back = view.rotation * Vec3{0.0f, 0.0f, 1.0f};
        const Vec3 side = view.rotation * Vec3{1.0f, 0.0f, 0.0f};
        const Vec3 offset = back * input->shoulder_distance + side * input->shoulder_side;
        f32 distance = math::length(offset);
        if (distance > 0.0f) {
            const Vec3 direction = offset * (1.0f / distance);
            if (const auto hit = physics.raycast(view.eye, direction, distance + 0.2f,
                                                 {.ignore = player.id()})) {
                distance = std::max(hit->distance - 0.2f, 0.0f);
            }
            view.position = view.eye + math::to_f64(direction * distance);
        }
    }
    return view;
}

std::optional<DigTarget> dig_target(world::World& world, world::Entity player,
                                    const PlayerView& view, const physics::PhysicsWorld& physics) {
    const auto* input = player.get<PlayerInput>();
    if (input == nullptr) {
        return std::nullopt;
    }
    const Vec3 forward = view.rotation * Vec3{0.0f, 0.0f, -1.0f};
    // Von der Kamera aus, damit das Ziel in der Bildmitte liegt; die Reichweite zählt ab dem Auge.
    const f32 behind = static_cast<f32>(math::length(view.position - view.eye));
    const auto hit =
        physics.raycast(view.position, forward, input->dig_reach + behind, {.ignore = player.id()});
    if (!hit) {
        return std::nullopt;
    }
    const world::Entity entity = world.entity(hit->entity);
    if (!entity || !entity.has<terrain::Terrain>()) {
        return std::nullopt;
    }
    return DigTarget{.terrain = entity, .point = hit->point};
}

std::optional<DigTarget> figure_dig_target(world::World& world, world::Entity player,
                                           const physics::PhysicsWorld& physics) {
    const auto* input = player.get<PlayerInput>();
    const auto* transform = player.get<world::Transform>();
    if (input == nullptr || transform == nullptr) {
        return std::nullopt;
    }
    f32 eye = input->eye_height;
    const auto* controller = player.get<physics::CharacterController>();
    const auto* motion = player.get<physics::CharacterMotion>();
    if (controller != nullptr && motion != nullptr && motion->crouched && controller->height > 0) {
        eye *= controller->crouch_height / controller->height;
    }
    const DVec3 origin = transform->position + DVec3{0.0, static_cast<f64>(eye), 0.0};
    const Vec3 forward = view_rotation(*input) * Vec3{0.0f, 0.0f, -1.0f};
    const auto hit = physics.raycast(origin, forward, input->dig_reach, {.ignore = player.id()});
    if (!hit) {
        return std::nullopt;
    }
    const world::Entity entity = world.entity(hit->entity);
    if (!entity || !entity.has<terrain::Terrain>()) {
        return std::nullopt;
    }
    return DigTarget{.terrain = entity, .point = hit->point};
}

voxel::Brush dig_brush(const DigTarget& target, const PlayerInput& input, bool add) {
    const DVec3 center = terrain::terrain_voxels(target.terrain, target.point);
    return voxel::Brush{
        .mode = add ? voxel::BrushMode::Add : voxel::BrushMode::Remove,
        .center = {static_cast<f32>(center.x), static_cast<f32>(center.y),
                   static_cast<f32>(center.z)},
        .radius = static_cast<f32>(static_cast<f64>(input.dig_radius) / voxel::voxel_size),
        .material = voxel::earth};
}

void dig(const DigTarget& target, const PlayerInput& input, bool add) {
    (void)terrain::edit_terrain(target.terrain, dig_brush(target, input, add));
}

bool DigTimer::ready(f32 dt, bool down) {
    cooldown = std::max(cooldown - dt, 0.0f);
    return down && cooldown <= 0.0f;
}

} // namespace ngine::game
