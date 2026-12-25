module;

#include <array>
#include <bit>
#include <cmath>
#include <initializer_list>
#include <span>
#include <utility>
#include <vector>

// Kameraflug des Benchmarks (R7.2): Stützpunkte mit Zeit, Lage des Auges und Blickziel; dazwischen
// eine Catmull-Rom-Kurve, die durch jeden Stützpunkt geht und ohne Knick weiterläuft. Die Zeiten
// der Stützpunkte sind die Knoten der Kurve (Barry-Goldman), ungleiche Abstände verzerren sie
// deshalb nicht. Alles in f64 und in path.cpp ohne FMA wie der Generator (ADR 0039), damit die
// Pose auf jedem Rechner bitgleich ist.
export module benchmark.path;

import ngine.core;
import ngine.math;

namespace benchmark {

using namespace ngine;
using math::DVec3;

export struct PathKey {
    // Sekunden seit Beginn des Flugs.
    f64 time = 0.0;
    DVec3 eye;
    DVec3 target;
};

export struct CameraPose {
    DVec3 eye;
    DVec3 target;
};

export class CameraPath {
public:
    CameraPath() = default;
    // keys: mindestens einer, Zeiten streng steigend (verify; parse_scene() prüft vorher mit
    // Meldung).
    explicit CameraPath(std::vector<PathKey> keys) : keys_{std::move(keys)} {
        verify(!keys_.empty(), "CameraPath without control points");
        for (usize i = 1; i < keys_.size(); ++i) {
            verify(keys_[i].time > keys_[i - 1].time, "CameraPath: times not ascending");
        }
    }

    [[nodiscard]] const std::vector<PathKey>& keys() const noexcept {
        return keys_;
    }
    // Zeit des letzten Stützpunkts; der Flug beginnt bei der Zeit des ersten.
    [[nodiscard]] f64 duration() const noexcept {
        return keys_.empty() ? 0.0 : keys_.back().time;
    }

    // Pose zur Zeit time; vor dem ersten und nach dem letzten Stützpunkt steht die Kamera dort.
    [[nodiscard]] CameraPose at(f64 time) const noexcept;

private:
    // Vier Punkte um das Stück zwischen i - 1 und i, gespiegelt wie die Zeiten.
    [[nodiscard]] std::array<DVec3, 4> points(usize i, DVec3 PathKey::* member) const noexcept;

    std::vector<PathKey> keys_;
};

// Länge des Flugs in Metern, als Summe über Stücke von 1/60 s.
export [[nodiscard]] f64 path_length(const CameraPath& path) {
    const auto steps = static_cast<u32>(std::ceil(path.duration() * 60.0));
    f64 length = 0.0;
    DVec3 previous = path.at(0.0).eye;
    for (u32 step = 1; step <= steps; ++step) {
        const DVec3 eye = path.at(static_cast<f64>(step) / 60.0).eye;
        length += math::length(eye - previous);
        previous = eye;
    }
    return length;
}

// Prüfsumme über Posen (FNV-1a über die Bits der Koordinaten): Zwei Läufe mit gleicher Summe haben
// dieselben Frames gezeichnet.
export [[nodiscard]] u64 hash_pose(u64 hash, const CameraPose& pose) noexcept {
    constexpr u64 prime = 0x100000001b3ull;
    for (const f64 value :
         {pose.eye.x, pose.eye.y, pose.eye.z, pose.target.x, pose.target.y, pose.target.z}) {
        auto bits = std::bit_cast<u64>(value);
        for (u32 byte = 0; byte < 8; ++byte) {
            hash = (hash ^ (bits & 0xFFu)) * prime;
            bits >>= 8;
        }
    }
    return hash;
}

// Startwert von hash_pose().
export inline constexpr u64 pose_hash_seed = 0xcbf29ce484222325ull;

} // namespace benchmark
