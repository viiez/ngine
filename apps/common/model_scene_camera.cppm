module;

#include <algorithm>
#include <cmath>

// Freie Kamera der Standardszene (seit R6.1 aus model_scene.cppm): Eingabe aus den Aktionen und
// Fliegen mit Blick über Gieren und Nicken.
export module app.model_scene:camera;

import ngine.core;
import ngine.input;
import ngine.math;

namespace app {

using namespace ngine;

// Zustand der Eingabe für die freie Kamera, unabhängig von der Plattformschicht.
export struct FlyInput {
    // Vor (+) und zurück, rechts (+) und links, hoch (+) und runter; -1 bis 1, analog vom Stick.
    f32 forward = 0.0f;
    f32 right = 0.0f;
    f32 up = 0.0f;
    bool fast = false;
    // Drehung seit dem letzten update() in Pixeln der Maus (der Stick liefert dasselbe Maß).
    f32 look_x = 0.0f;
    f32 look_y = 0.0f;
};

// Liest die freie Kamera aus den Aktionen move, up_down, look und fast (R4.1): Tastatur, Maus und
// Gamepad nach der Belegung in assets/eingabe/standard.input.
export FlyInput fly_input(const input::ActionState& actions) {
    const input::ActionValue& move = actions.value("move");
    const input::ActionValue& look = actions.value("look");
    return FlyInput{.forward = move.y,
                    .right = move.x,
                    .up = actions.value("up_down").x,
                    .fast = actions.down("fast"),
                    .look_x = look.x,
                    .look_y = look.y};
}

// Freie Kamera: W/S vor und zurück, A/D seitwärts, E/Q hoch und runter, Shift viermal schneller;
// die Maus (oder der Stick) dreht, das Nicken bleibt zwischen -1,5 und 1,5.
export struct FreeCamera {
    math::DVec3 position{0.0, 0.0, 0.0};
    f32 yaw = 0.0f;
    f32 pitch = 0.0f;
    // Meter pro Sekunde ohne Shift.
    f32 speed = 3.0f;

    [[nodiscard]] math::Quat rotation() const noexcept {
        return math::angle_axis(yaw, {0.0f, 1.0f, 0.0f}) *
               math::angle_axis(pitch, {1.0f, 0.0f, 0.0f});
    }

    // Blick entlang forward (Länge 1).
    void look_along(math::Vec3 forward) noexcept {
        yaw = std::atan2(-forward.x, -forward.z);
        pitch = std::asin(forward.y);
    }

    void update(f32 dt, const FlyInput& input) noexcept {
        yaw -= input.look_x * 0.0025f;
        pitch = std::clamp(pitch - input.look_y * 0.0025f, -1.5f, 1.5f);
        const math::Quat rot = rotation();
        const math::Vec3 forward = rot * math::Vec3{0.0f, 0.0f, -1.0f};
        const math::Vec3 right = rot * math::Vec3{1.0f, 0.0f, 0.0f};
        math::Vec3 move = forward * input.forward + right * input.right;
        move.y += input.up;
        // Länger als 1 nur diagonal mit Tastatur; analog vom Stick bleibt die Länge.
        if (math::length(move) > 1.0f) {
            move = math::normalize(move);
        }
        const f32 current = speed * (input.fast ? 4.0f : 1.0f);
        position = position + math::to_f64(move * (current * dt));
    }
};

} // namespace app
