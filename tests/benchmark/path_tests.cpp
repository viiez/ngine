#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <vector>

import ngine.core;
import ngine.math;
import benchmark.path;

using Catch::Approx;
using ngine::f64;
using ngine::u64;
using ngine::math::DVec3;

namespace {

benchmark::PathKey key(f64 time, DVec3 eye, DVec3 target = {}) {
    return {.time = time, .eye = eye, .target = target};
}

} // namespace

TEST_CASE("Camera path passes through every key at its time", "[benchmark]") {
    const benchmark::CameraPath path{{key(0.0, {0.0, 10.0, 0.0}, {1.0, 0.0, 0.0}),
                                      key(2.0, {20.0, 12.0, 5.0}, {2.0, 0.0, 0.0}),
                                      key(5.0, {30.0, 8.0, -4.0}, {3.0, 1.0, 0.0}),
                                      key(6.0, {35.0, 9.0, -10.0}, {4.0, 0.0, 2.0})}};
    CHECK(path.duration() == 6.0);
    for (const benchmark::PathKey& expected : path.keys()) {
        const benchmark::CameraPose pose = path.at(expected.time);
        CHECK(pose.eye.x == Approx(expected.eye.x));
        CHECK(pose.eye.y == Approx(expected.eye.y));
        CHECK(pose.eye.z == Approx(expected.eye.z));
        CHECK(pose.target.x == Approx(expected.target.x));
        CHECK(pose.target.z == Approx(expected.target.z));
    }
}

TEST_CASE("Camera path keeps evenly timed points on a line on that line", "[benchmark]") {
    // Gleichmäßige Bewegung auf einer Geraden bleibt gleichmäßig, auch an den Enden.
    const benchmark::CameraPath path{{key(0.0, {0.0, 0.0, 0.0}), key(1.0, {10.0, 0.0, 0.0}),
                                      key(2.0, {20.0, 0.0, 0.0}), key(4.0, {40.0, 0.0, 0.0})}};
    for (const f64 time : {0.25, 0.5, 1.5, 2.5, 3.0, 3.75}) {
        const benchmark::CameraPose pose = path.at(time);
        CHECK(pose.eye.x == Approx(10.0 * time));
        CHECK(pose.eye.y == Approx(0.0).margin(1e-12));
    }
}

TEST_CASE("Camera path is smooth and stays at the ends", "[benchmark]") {
    const benchmark::CameraPath path{{key(0.0, {0.0, 0.0, 0.0}), key(1.0, {10.0, 5.0, 0.0}),
                                      key(3.0, {10.0, 5.0, 20.0}), key(4.0, {0.0, 0.0, 20.0})}};
    // Vor dem Anfang und nach dem Ende steht die Kamera.
    CHECK(path.at(-1.0).eye.x == 0.0);
    CHECK(path.at(10.0).eye.z == 20.0);
    // Ohne Sprung: kleine Schritte in der Zeit ergeben kleine Schritte im Raum.
    constexpr f64 step = 1e-3;
    for (f64 time = step; time < path.duration(); time += 0.1) {
        const DVec3 a = path.at(time - step).eye;
        const DVec3 b = path.at(time).eye;
        CHECK(ngine::math::length(b - a) < 0.1);
    }
    // Stetige Geschwindigkeit über einen Stützpunkt hinweg.
    const DVec3 before = (path.at(1.0).eye - path.at(1.0 - step).eye) * (1.0 / step);
    const DVec3 after = (path.at(1.0 + step).eye - path.at(1.0).eye) * (1.0 / step);
    CHECK(ngine::math::length(after - before) < 0.1 * ngine::math::length(before));
}

TEST_CASE("Camera pose hash changes with every coordinate", "[benchmark]") {
    const benchmark::CameraPose pose{.eye = {1.0, 2.0, 3.0}, .target = {4.0, 5.0, 6.0}};
    const u64 hash = benchmark::hash_pose(benchmark::pose_hash_seed, pose);
    CHECK(hash == benchmark::hash_pose(benchmark::pose_hash_seed, pose));
    benchmark::CameraPose other = pose;
    other.target.z = 6.000001;
    CHECK(hash != benchmark::hash_pose(benchmark::pose_hash_seed, other));
    other = pose;
    other.eye.x = 2.0;
    CHECK(hash != benchmark::hash_pose(benchmark::pose_hash_seed, other));
    // Reihenfolge zählt: zwei Posen vertauscht ergeben eine andere Summe.
    const u64 ab =
        benchmark::hash_pose(benchmark::hash_pose(benchmark::pose_hash_seed, pose), other);
    const u64 ba =
        benchmark::hash_pose(benchmark::hash_pose(benchmark::pose_hash_seed, other), pose);
    CHECK(ab != ba);
}
