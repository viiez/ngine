#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

import ngine.core;
import ngine.math;

using namespace ngine;
using namespace ngine::math;

TEST_CASE("Default constructed values are zero or identity", "[math]") {
    CHECK(Vec3{} == Vec3{0.0f, 0.0f, 0.0f});
    CHECK(DVec3{} == DVec3{0.0, 0.0, 0.0});
    CHECK(near(Mat4{}, mat4_identity(), 0.0f));
    const Quat q{};
    CHECK(q.w == 1.0f);
    CHECK(q.x == 0.0f);
    CHECK(near(Affine{}.linear, mat3_identity(), 0.0f));
    CHECK(near(quat_identity(), Quat{}, 0.0f));
}

TEST_CASE("Vector operations", "[math]") {
    const Vec3 a{1.0f, 2.0f, 3.0f};
    const Vec3 b{4.0f, 5.0f, 6.0f};
    CHECK(a + b == Vec3{5.0f, 7.0f, 9.0f});
    CHECK(b - a == Vec3{3.0f, 3.0f, 3.0f});
    CHECK(a * 2.0f == Vec3{2.0f, 4.0f, 6.0f});
    CHECK(dot(a, b) == 32.0f);
    CHECK(cross(Vec3{1, 0, 0}, Vec3{0, 1, 0}) == Vec3{0, 0, 1});
    CHECK(length(Vec3{3, 4, 0}) == 5.0f);
    CHECK(length_squared(Vec3{3, 4, 0}) == 25.0f);
    CHECK(near(normalize(Vec3{0, 0, 7}), Vec3{0, 0, 1}, 1e-6f));
    CHECK(near(lerp(a, b, 0.5f), Vec3{2.5f, 3.5f, 4.5f}, 1e-6f));
    CHECK(to_f32(DVec3{1.5, 2.5, 3.5}) == Vec3{1.5f, 2.5f, 3.5f});
    CHECK(to_f64(Vec3{1.5f, 2.5f, 3.5f}) == DVec3{1.5, 2.5, 3.5});
    CHECK(xyz(extend(a, 4.0f)) == a);
}

TEST_CASE("smoothstep rises between its edges", "[math]") {
    CHECK(smoothstep(1.0f, 3.0f, 0.0f) == 0.0f);
    CHECK(smoothstep(1.0f, 3.0f, 2.0f) == 0.5f);
    CHECK(smoothstep(1.0f, 3.0f, 4.0f) == 1.0f);
    // Vertauschte Grenzen: fällt statt zu steigen.
    CHECK(smoothstep(3.0f, 1.0f, 0.0f) == 1.0f);
    CHECK(smoothstep(3.0f, 1.0f, 4.0f) == 0.0f);
}

TEST_CASE("Quaternions rotate counter clockwise around their axis", "[math]") {
    const Quat q = angle_axis(radians(90.0f), Vec3{0, 1, 0});
    // Rechtshändig: +x dreht um +y auf -z.
    CHECK(near(q * Vec3{1, 0, 0}, Vec3{0, 0, -1}, 1e-6f));
    CHECK(near(to_mat3(q) * Vec3{1, 0, 0}, Vec3{0, 0, -1}, 1e-6f));
    CHECK(near(q * q, angle_axis(radians(180.0f), Vec3{0, 1, 0}), 1e-6f));
    CHECK(near(inverse(q) * (q * Vec3{1, 2, 3}), Vec3{1, 2, 3}, 1e-5f));
    CHECK(near(slerp(quat_identity(), q, 0.5f), angle_axis(radians(45.0f), Vec3{0, 1, 0}), 1e-6f));
}

TEST_CASE("Euler angles round trip in yaw, pitch, roll order", "[math]") {
    const Vec3 angles{radians(20.0f), radians(-130.0f), radians(75.0f)};
    const Quat q = from_euler(angles);
    CHECK(near(q,
               angle_axis(angles.y, Vec3{0, 1, 0}) * angle_axis(angles.x, Vec3{1, 0, 0}) *
                   angle_axis(angles.z, Vec3{0, 0, 1}),
               1e-6f));
    CHECK(near(to_euler(q), angles, 1e-5f));
    CHECK(near(to_euler(quat_identity()), Vec3{}, 0.0f));
    // Gimbal Lock: pitch 90 Grad, roll geht in yaw auf, die Drehung bleibt gleich.
    const Quat locked = from_euler({radians(90.0f), radians(30.0f), radians(20.0f)});
    CHECK(near(from_euler(to_euler(locked)), locked, 1e-5f));
}

TEST_CASE("Euler angles keep rotations near the poles", "[math]") {
    // Winkel zwischen zwei Drehungen; near(Quat, Quat) ist bei kleinen Winkeln zu grob.
    const auto angle_between = [](Quat a, Quat b) {
        const Quat d = conjugate(normalize(a)) * normalize(b);
        return 2.0f * std::atan2(length(Vec3{d.x, d.y, d.z}), std::abs(d.w));
    };
    f32 worst = 0.0f;
    for (const f32 side : {-1.0f, 1.0f}) {
        for (const f32 off : {0.0f, 1e-7f, 1e-6f, 1e-5f, 1e-4f, 3e-4f, 1e-3f, 1e-2f}) {
            for (i32 yaw = -170; yaw <= 170; yaw += 20) {
                for (i32 roll = -170; roll <= 170; roll += 20) {
                    const Quat q =
                        from_euler({side * (pi * 0.5f - off), radians(static_cast<f32>(yaw)),
                                    radians(static_cast<f32>(roll))});
                    worst = std::max(worst, angle_between(q, from_euler(to_euler(q))));
                }
            }
        }
    }
    CHECK(worst < radians(0.1f));
    // Pol, auf sieben bzw. sechs Stellen gerundet wie in glTF und JSON.
    for (const Quat q : {Quat{-0.0581186f, 0.7047142f, -0.7047142f, -0.0581186f},
                         Quat{0.0035000f, 0.7070980f, -0.7070980f, 0.0035000f}}) {
        CHECK(angle_between(q, from_euler(to_euler(q))) < radians(0.1f));
    }
}

TEST_CASE("look_rotation points minus z along the view direction", "[math]") {
    const Vec3 forward = normalize(Vec3{1, -1, -1});
    const Quat q = look_rotation(forward, Vec3{0, 1, 0});
    CHECK(near(q * Vec3{0, 0, -1}, forward, 1e-5f));
    // Die rechte Hand bleibt waagerecht.
    CHECK(near((q * Vec3{1, 0, 0}).y, 0.0f, 1e-5f));
}

TEST_CASE("look_rotation works along the up axis", "[math]") {
    for (const Vec3 up : {Vec3{0, 1, 0}, Vec3{1, 0, 0}, normalize(Vec3{1, 2, 3})}) {
        for (const f32 side : {-1.0f, 1.0f}) {
            const Quat q = look_rotation(up * side, up);
            CHECK(near(dot(q, q), 1.0f, 1e-5f));
            CHECK(near(q * Vec3{0, 0, -1}, up * side, 1e-5f));
        }
    }
}

TEST_CASE("compose scales, then rotates, then translates", "[math]") {
    const Mat4 m =
        compose(Vec3{10, 0, 0}, angle_axis(radians(90.0f), Vec3{0, 0, 1}), Vec3{2, 2, 2});
    // (1, 0, 0) -> skaliert (2, 0, 0) -> gedreht (0, 2, 0) -> verschoben (10, 2, 0)
    CHECK(near(m * Vec4{1, 0, 0, 1}, Vec4{10, 2, 0, 1}, 1e-5f));
    CHECK(near(inverse(m) * (m * Vec4{1, 2, 3, 1}), Vec4{1, 2, 3, 1}, 1e-5f));
}

TEST_CASE("Projections map to Vulkan depth from zero to one", "[math]") {
    const Mat4 view = look_at(Vec3{0, 0, 5}, Vec3{0, 0, 0}, Vec3{0, 1, 0});
    CHECK(near(view * Vec4{0, 0, 0, 1}, Vec4{0, 0, -5, 1}, 1e-6f));

    const Mat4 p = perspective(radians(60.0f), 16.0f / 9.0f, 0.5f, 100.0f);
    const Vec4 at_near = p * Vec4{0, 0, -0.5f, 1};
    const Vec4 at_far = p * Vec4{0, 0, -100.0f, 1};
    CHECK(near(at_near.z / at_near.w, 0.0f, 1e-6f));
    CHECK(near(at_far.z / at_far.w, 1.0f, 1e-5f));

    const Mat4 r = perspective_reverse_z(radians(60.0f), 16.0f / 9.0f, 0.5f);
    const Vec4 r_near = r * Vec4{0, 0, -0.5f, 1};
    const Vec4 r_far = r * Vec4{0, 0, -1.0e6f, 1};
    CHECK(near(r_near.z / r_near.w, 1.0f, 1e-6f));
    CHECK(r_far.z / r_far.w < 1e-6f);
    CHECK(r_far.z / r_far.w > 0.0f);
    // Gleiche Bildposition wie die normale Perspektive.
    const Vec4 side = Vec4{1, 1, -10, 1};
    CHECK(near((r * side).x / (r * side).w, (p * side).x / (p * side).w, 1e-6f));

    const Mat4 o = orthographic(-1, 1, -1, 1, 0, 10);
    CHECK(near((o * Vec4{0, 0, -10, 1}).z, 1.0f, 1e-6f));
}

TEST_CASE("Affine composes like matrices", "[math]") {
    const Affine parent = Affine::from(DVec3{100.0, 0.0, 0.0},
                                       angle_axis(radians(90.0f), Vec3{0, 1, 0}), Vec3{2, 2, 2});
    const Affine child = Affine::from(DVec3{1.0, 0.0, 0.0}, quat_identity(), Vec3{1, 1, 1});
    const Affine world = parent * child;
    // Kind bei x = 1 im Elternteil: skaliert auf 2, um y gedreht nach -z, verschoben um 100.
    CHECK(near(world.translation, DVec3{100.0, 0.0, -2.0}, 1e-6));
    CHECK(near(world.transform_point(DVec3{0, 0, 0}), parent.transform_point(DVec3{1.0, 0.0, 0.0}),
               1e-9));
    CHECK(near(inverse(world) * world, Affine{}, 1e-6f, 1e-9));
}

TEST_CASE("Far from the origin positions keep millimeter precision relative to the camera",
          "[math]") {
    // 10 000 km vom Ursprung: f32 hätte hier nur noch eine Auflösung von rund einem Meter.
    const DVec3 far{1.0e7, 2.0e3, -1.0e7};
    const DVec3 camera = far + DVec3{0.0, 1.7, 5.0};
    const Affine object =
        Affine::from(far + DVec3{0.001, 0.0, 0.0}, quat_identity(), Vec3{1, 1, 1});

    const Mat4 relative = object.relative_to(camera);
    CHECK(near(xyz(relative[3]), Vec3{0.001f, -1.7f, -5.0f}, 1e-6f));

    // Zum Vergleich: dieselbe Rechnung in 32 Bit verliert den Millimeter.
    const Vec3 far32 = to_f32(far + DVec3{0.001, 0.0, 0.0});
    const Vec3 camera32 = to_f32(camera);
    CHECK_FALSE(near((far32 - camera32).x, 0.001f, 1e-4f));
}

TEST_CASE("decompose recovers translation, rotation and scale", "[math]") {
    const DVec3 translation{1.0e7, -3.0, 0.25};
    const Quat rotation = normalize(angle_axis(0.7f, normalize(Vec3{1, 2, 3})));
    const Vec3 scale{2.0f, 0.5f, 3.0f};
    const Decomposed d = decompose(Affine::from(translation, rotation, scale));
    CHECK(d.translation == translation);
    CHECK(near(d.rotation, rotation, 1e-6f));
    CHECK(near(d.scale, scale, 1e-5f));

    // Eine Spiegelung landet in scale.x, das Ergebnis bildet wieder dieselbe Matrix.
    const Affine mirrored = Affine::from(DVec3{}, rotation, Vec3{-1.0f, 1.0f, 1.0f});
    const Decomposed m = decompose(mirrored);
    CHECK(m.scale.x < 0.0f);
    CHECK(near(Affine::from(m.translation, m.rotation, m.scale), mirrored, 1e-5f, 1e-9));
}

TEST_CASE("decompose keeps the rotation when one axis has a scale of zero", "[math]") {
    const Quat rotation = angle_axis(0.7f, normalize(Vec3{1, 2, 3}));
    for (const Vec3 scale : {Vec3{0, 2, 3}, Vec3{2, 0, 3}, Vec3{2, 3, 0}}) {
        const Decomposed d = decompose(Affine::from(DVec3{1.0, 2.0, 3.0}, rotation, scale));
        CHECK(near(d.rotation, rotation, 1e-6f));
        CHECK(near(d.scale, scale, 1e-5f));
    }
    // Die Null im Elternteil: Die Lage lässt sich nur annähern, bleibt aber eine Drehung.
    for (const Vec3 scale : {Vec3{0, 1, 1}, Vec3{1, 0, 1}, Vec3{1, 1, 0}}) {
        const Affine flat = Affine::from({}, quat_identity(), scale);
        for (i32 degrees = 0; degrees < 360; degrees += 15) {
            const f32 angle = radians(static_cast<f32>(degrees));
            for (const Vec3 axis : {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}}) {
                const Affine child = Affine::from({}, angle_axis(angle, axis), Vec3{1, 1, 1});
                const Quat q = decompose(flat * child).rotation;
                CHECK(near(dot(q, q), 1.0f, 1e-4f));
                CHECK(near(determinant(to_mat3(q)), 1.0f, 1e-3f));
            }
        }
    }
    // Von zwei Achsen bleibt zu wenig übrig.
    const Decomposed line = decompose(Affine::from(DVec3{}, rotation, Vec3{0, 0, 2}));
    CHECK(line.rotation == Quat{});
    CHECK(near(line.scale, Vec3{0, 0, 2}, 1e-5f));
}

TEST_CASE("try_inverse refuses matrices without an inverse", "[math]") {
    const Quat rotation = angle_axis(0.7f, normalize(Vec3{1, 2, 3}));
    const DVec3 translation{4.0, 5.0, 6.0};
    // Winzige und sehr ungleiche Skalierungen sind umkehrbar.
    for (const Vec3 scale :
         {Vec3{2, 2, 2}, Vec3{1e-6f, 1e-6f, 1e-6f}, Vec3{1000, 1, 1e-3f}, Vec3{-1, 1, 1}}) {
        const Affine a = Affine::from(translation, rotation, scale);
        const auto inverted = try_inverse(a);
        REQUIRE(inverted.has_value());
        CHECK(near(*inverted * a, Affine{}, 1e-3f, 1e-3));
    }
    for (const Vec3 scale : {Vec3{0, 0, 0}, Vec3{0, 1, 1}, Vec3{1, 0, 1}, Vec3{1, 1, 0}}) {
        CHECK_FALSE(try_inverse(Affine::from(translation, rotation, scale)).has_value());
        // Die Null im Elternteil: Beim Kind ist keine Spalte null, die Determinante ist nur noch
        // Rundungsfehler.
        const Affine parent = Affine::from({}, quat_identity(), scale);
        const Affine child = Affine::from({}, rotation, Vec3{1, 1, 1});
        CHECK_FALSE(try_inverse(parent * child).has_value());
    }
    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    CHECK_FALSE(try_inverse(Affine::from(translation, rotation, Vec3{1, nan, 1})).has_value());
}

TEST_CASE("Rays find closest points, planes and spheres", "[math]") {
    const Ray ray{.origin = DVec3{0.0, 0.0, 10.0}, .direction = DVec3{0.0, 0.0, -1.0}};
    CHECK(near(ray.at(4.0), DVec3{0.0, 0.0, 6.0}, 0.0));

    // Gerade entlang x in der Höhe 1: nächster Punkt bei x = 0, Abstand 1.
    const auto line = closest_to_line(ray, DVec3{5.0, 1.0, 0.0}, DVec3{1.0, 0.0, 0.0});
    REQUIRE(line.has_value());
    CHECK(near(line->line_t, -5.0, 1e-12));
    CHECK(near(line->ray_t, 10.0, 1e-12));
    CHECK(near(line->distance, 1.0, 1e-12));
    // Parallel: kein eindeutiger Punkt.
    CHECK_FALSE(closest_to_line(ray, DVec3{1.0, 0.0, 0.0}, DVec3{0.0, 0.0, 1.0}).has_value());

    // Strecke von x = 2 bis 3: am Anfang abgeschnitten.
    const RayClosest segment = closest_to_segment(ray, DVec3{2.0, 0.0, 0.0}, DVec3{3.0, 0.0, 0.0});
    CHECK(near(segment.line_t, 0.0, 1e-12));
    CHECK(near(segment.distance, 2.0, 1e-12));

    // Parallel zum Strahl, der auf halber Strecke beginnt: Es zählt der Abstand der Geraden.
    for (const f64 side : {-1.0, 1.0}) {
        const RayClosest along = closest_to_segment(ray, DVec3{3.0, 0.0, 10.0 + 5.0 * side},
                                                    DVec3{3.0, 0.0, 10.0 - 5.0 * side});
        CHECK(near(along.distance, 3.0, 1e-12));
    }
    // Ganz hinter dem Strahl: das nähere Ende.
    const RayClosest behind = closest_to_segment(ray, DVec3{0.0, 0.0, 14.0}, DVec3{0.0, 0.0, 12.0});
    CHECK(near(behind.distance, 2.0, 1e-12));
    CHECK(near(behind.line_t, 2.0, 1e-12));

    const auto plane = intersect_plane(ray, DVec3{0.0, 0.0, 2.0}, DVec3{0.0, 0.0, 1.0});
    REQUIRE(plane.has_value());
    CHECK(near(*plane, 8.0, 1e-12));
    // Ebene hinter dem Strahl.
    CHECK_FALSE(intersect_plane(ray, DVec3{0.0, 0.0, 20.0}, DVec3{0.0, 0.0, 1.0}).has_value());

    const auto sphere = intersect_sphere(ray, DVec3{0.0, 0.0, 0.0}, 1.0);
    REQUIRE(sphere.has_value());
    CHECK(near(*sphere, 9.0, 1e-12));
    CHECK_FALSE(intersect_sphere(ray, DVec3{0.0, 2.0, 0.0}, 1.0).has_value());
}
