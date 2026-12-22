module;

#include <algorithm>
#include <array>
#include <span>

// Auswertung des Kameraflugs, übersetzt ohne FMA (siehe CMakeLists.txt).
module benchmark.path;

import ngine.core;
import ngine.math;

namespace benchmark {

// MSVC sieht die using-Deklarationen der Schnittstelle hier nicht; wie in den Modulen der Engine
// stehen sie in der Implementierung noch einmal.
using namespace ngine;
using math::DVec3;

namespace {

// Gewicht von b auf der Strecke von ta nach tb bei t (0 bei ta, 1 bei tb).
f64 blend(f64 ta, f64 tb, f64 t) noexcept {
    return (t - ta) / (tb - ta);
}

DVec3 mix(DVec3 a, DVec3 b, f64 w) noexcept {
    return a * (1.0 - w) + b * w;
}

// Catmull-Rom zwischen p1 (bei t1) und p2 (bei t2) mit den Nachbarn p0 und p3 (Barry-Goldman).
DVec3 catmull_rom(std::span<const DVec3, 4> p, std::span<const f64, 4> k, f64 t) noexcept {
    const DVec3 a1 = mix(p[0], p[1], blend(k[0], k[1], t));
    const DVec3 a2 = mix(p[1], p[2], blend(k[1], k[2], t));
    const DVec3 a3 = mix(p[2], p[3], blend(k[2], k[3], t));
    const DVec3 b1 = mix(a1, a2, blend(k[0], k[2], t));
    const DVec3 b2 = mix(a2, a3, blend(k[1], k[3], t));
    return mix(b1, b2, blend(k[1], k[2], t));
}

} // namespace

CameraPose CameraPath::at(f64 time) const noexcept {
    if (keys_.empty()) {
        return {};
    }
    if (keys_.size() == 1 || time <= keys_.front().time) {
        return {.eye = keys_.front().eye, .target = keys_.front().target};
    }
    if (time >= keys_.back().time) {
        return {.eye = keys_.back().eye, .target = keys_.back().target};
    }
    // Erster Stützpunkt mit größerer Zeit; das Stück liegt zwischen i - 1 und i.
    const auto upper = std::ranges::upper_bound(keys_, time, {}, &PathKey::time);
    const auto i = static_cast<usize>(upper - keys_.begin());
    // Fehlende Nachbarn an den Enden gespiegelt, damit das erste und letzte Stück gerade auslaufen.
    const f64 t1 = keys_[i - 1].time;
    const f64 t2 = keys_[i].time;
    const std::array<f64, 4> knots{i >= 2 ? keys_[i - 2].time : 2.0 * t1 - t2, t1, t2,
                                   i + 1 < keys_.size() ? keys_[i + 1].time : 2.0 * t2 - t1};
    return {.eye = catmull_rom(points(i, &PathKey::eye), knots, time),
            .target = catmull_rom(points(i, &PathKey::target), knots, time)};
}

std::array<DVec3, 4> CameraPath::points(usize i, DVec3 PathKey::* member) const noexcept {
    const DVec3 p1 = keys_[i - 1].*member;
    const DVec3 p2 = keys_[i].*member;
    const DVec3 p0 = i >= 2 ? keys_[i - 2].*member : p1 * 2.0 - p2;
    const DVec3 p3 = i + 1 < keys_.size() ? keys_[i + 1].*member : p2 * 2.0 - p1;
    return {p0, p1, p2, p3};
}

} // namespace benchmark
