module;

#include <algorithm>
#include <cmath>
#include <optional>
#include <span>
#include <vector>

// Wind und eingebaute Formen der Pflanzen (R6.5, ADR 0060). Die Rechnungen des Winds folgen
// wind.slang Schritt für Schritt, damit Tests sie ohne GPU prüfen können.
module ngine.render;

import ngine.core;
import ngine.math;
import ngine.scene;
import ngine.asset;
import ngine.world;
import ngine.terrain;

namespace ngine::render {

using math::Vec2;
using math::Vec3;
using math::Vec4;

namespace {

constexpr f32 tau = 6.28318530718f;

// Rest von x modulo period, immer 0 bis period.
f64 wrap(f64 x, f64 period) noexcept {
    return x - std::floor(x / period) * period;
}

Vec2 wind_direction(const scene::Wind& wind) noexcept {
    const f32 length =
        std::sqrt(wind.direction.x * wind.direction.x + wind.direction.z * wind.direction.z);
    if (length < 1e-6f) {
        return {1.0f, 0.0f};
    }
    return {wind.direction.x / length, wind.direction.z / length};
}

f32 gust_size_of(const scene::Wind& wind) noexcept {
    return std::max(wind.gust_size, 0.1f);
}

// Wie wind_hash() in wind.slang.
f32 wind_hash(i32 x, i32 y) noexcept {
    constexpr i32 mask = static_cast<i32>(wind_cells) - 1;
    u32 h = static_cast<u32>(x & mask) * 0x8DA6B343u ^ static_cast<u32>(y & mask) * 0xD8163841u;
    h ^= h >> 13U;
    h *= 0x5BD1E995u;
    h ^= h >> 15U;
    return static_cast<f32>(h & 0xFFFFu) / 65535.0f;
}

f32 lerp(f32 a, f32 b, f32 t) noexcept {
    return a + (b - a) * t;
}

// Wie wind_value_noise() in wind.slang.
f32 wind_value_noise(Vec2 p) noexcept {
    const f32 bx = std::floor(p.x);
    const f32 by = std::floor(p.y);
    const f32 fx = p.x - bx;
    const f32 fy = p.y - by;
    const f32 ux = fx * fx * (3.0f - 2.0f * fx);
    const f32 uy = fy * fy * (3.0f - 2.0f * fy);
    const auto cx = static_cast<i32>(bx);
    const auto cy = static_cast<i32>(by);
    const f32 a = wind_hash(cx, cy);
    const f32 b = wind_hash(cx + 1, cy);
    const f32 d = wind_hash(cx, cy + 1);
    const f32 e = wind_hash(cx + 1, cy + 1);
    return lerp(lerp(a, b, ux), lerp(d, e, ux), uy);
}

// --- Formen der Pflanzen ----------------------------------------------------------------------

asset::Vertex vertex(Vec3 position, Vec3 normal) {
    // Tangente quer zur Normale (die Pflanzen haben keine Normalenkarten).
    const Vec3 axis = std::abs(normal.y) < 0.9f ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
    const Vec3 tangent = math::normalize(math::cross(axis, normal));
    return {.position = position,
            .normal = normal,
            .tangent = {tangent.x, tangent.y, tangent.z, 1.0f},
            .uv = {0.0f, 0.0f}};
}

// Mantel zwischen zwei Ringen (unten y0, Radius r0; oben y1, Radius r1); von außen gegen den
// Uhrzeigersinn wie asset::make_sphere().
void add_tube(asset::Primitive& out, f32 y0, f32 r0, f32 y1, f32 r1, u32 sides) {
    const auto base = static_cast<u32>(out.vertices.size());
    // Neigung des Mantels: Die Normale kippt nach oben, wenn er sich verjüngt.
    const f32 slope = (r0 - r1) / std::max(y1 - y0, 1e-4f);
    for (u32 s = 0; s <= sides; ++s) {
        const f32 phi = tau * static_cast<f32>(s) / static_cast<f32>(sides);
        const Vec3 normal = math::normalize(Vec3{std::sin(phi), slope, std::cos(phi)});
        out.vertices.push_back(
            vertex({std::sin(phi) * r1, y1, std::cos(phi) * r1}, normal)); // oben
        out.vertices.push_back(
            vertex({std::sin(phi) * r0, y0, std::cos(phi) * r0}, normal)); // unten
    }
    for (u32 s = 0; s < sides; ++s) {
        const u32 top = base + s * 2;
        const u32 bottom = top + 1;
        out.indices.insert(out.indices.end(), {top, bottom, top + 2});
        out.indices.insert(out.indices.end(), {top + 2, bottom, bottom + 2});
    }
}

// Scheibe bei y, nach unten sichtbar (Unterseite der Kegel).
void add_disk_below(asset::Primitive& out, f32 y, f32 radius, u32 sides) {
    const auto center = static_cast<u32>(out.vertices.size());
    const Vec3 down{0.0f, -1.0f, 0.0f};
    out.vertices.push_back(vertex({0.0f, y, 0.0f}, down));
    for (u32 s = 0; s <= sides; ++s) {
        const f32 phi = tau * static_cast<f32>(s) / static_cast<f32>(sides);
        out.vertices.push_back(vertex({std::sin(phi) * radius, y, std::cos(phi) * radius}, down));
    }
    for (u32 s = 0; s < sides; ++s) {
        out.indices.insert(out.indices.end(), {center, center + 2 + s, center + 1 + s});
    }
}

// Kegel von y0 (Radius radius) bis zur Spitze bei y1, mit Unterseite.
void add_cone(asset::Primitive& out, f32 y0, f32 radius, f32 y1, u32 sides) {
    add_tube(out, y0, radius, y1, 0.0f, sides);
    add_disk_below(out, y0, radius, sides);
}

// Ellipsoid um center mit den Halbachsen radii.
void add_lump(asset::Primitive& out, Vec3 center, Vec3 radii, u32 segments, u32 rings) {
    const asset::Primitive sphere = asset::make_sphere(1.0f, segments, rings);
    const auto base = static_cast<u32>(out.vertices.size());
    for (const asset::Vertex& v : sphere.vertices) {
        const Vec3 position =
            center + Vec3{v.normal.x * radii.x, v.normal.y * radii.y, v.normal.z * radii.z};
        // Normale eines Ellipsoids: die der Kugel durch die Halbachsen geteilt.
        const Vec3 normal =
            math::normalize(Vec3{v.normal.x / radii.x, v.normal.y / radii.y, v.normal.z / radii.z});
        out.vertices.push_back(vertex(position, normal));
    }
    for (const u32 index : sphere.indices) {
        out.indices.push_back(base + index);
    }
}

f32 horizontal_radius(const asset::Primitive& primitive) {
    f32 radius = 0.0f;
    for (const asset::Vertex& v : primitive.vertices) {
        radius =
            std::max(radius, std::sqrt(v.position.x * v.position.x + v.position.z * v.position.z));
    }
    return radius;
}

} // namespace

WindFrame wind_frame(const scene::Wind& wind, math::DVec3 camera, f64 time,
                     f64 previous_time) noexcept {
    const Vec2 direction = wind_direction(wind);
    const f32 speed = std::max(wind.speed, 0.0f);
    const f32 size = gust_size_of(wind);
    const f64 period = static_cast<f64>(wind_cells) * static_cast<f64>(size);
    // Ort im Feld = Ort in der Welt − Geschwindigkeit × Zeit; das Feld wiederholt sich nach
    // wind_cells Zellen, daher reicht der Rest (f32 auch fern vom Ursprung).
    const auto offset = [&](f64 t) {
        const f64 x = camera.x - static_cast<f64>(direction.x * speed) * t;
        const f64 z = camera.z - static_cast<f64>(direction.y * speed) * t;
        return Vec2{static_cast<f32>(wrap(x, period)), static_cast<f32>(wrap(z, period))};
    };
    const Vec2 now = offset(time);
    const Vec2 before = offset(previous_time);
    return {.wind = {direction.x, direction.y, speed / 10.0f, std::clamp(wind.gusts, 0.0f, 1.0f)},
            .noise = {now.x, now.y, 1.0f / size, static_cast<f32>(wrap(time, wind_period))},
            .previous = {before.x, before.y, 1.0f / size,
                         static_cast<f32>(wrap(previous_time, wind_period))}};
}

Vec3 wind_velocity(const scene::Wind& wind) noexcept {
    const Vec2 direction = wind_direction(wind);
    const f32 speed = std::max(wind.speed, 0.0f);
    return {direction.x * speed, 0.0f, direction.y * speed};
}

f32 wind_gust(Vec2 p) noexcept {
    return wind_value_noise(p) * 0.65f +
           wind_value_noise(Vec2{p.x * 2.0f + 3.0f, p.y * 2.0f + 5.0f}) * 0.35f;
}

Vec2 wind_bend(const WindFrame& frame, Vec3 root, f32 phase, bool previous) noexcept {
    const Vec4 w = frame.wind;
    if (w.z <= 0.0f) {
        return {0.0f, 0.0f};
    }
    const Vec4 n = previous ? frame.previous : frame.noise;
    const f32 gust =
        wind_gust(Vec2{(root.x + n.x) * frame.noise.z, (root.z + n.y) * frame.noise.z});
    const f32 strength = w.z * (1.0f - w.w + 2.0f * w.w * gust);
    const f32 t = n.w;
    const f32 flutter = std::sin(tau * (t * 0.5f + phase)) * 0.22f +
                        std::sin(tau * (t * 1.25f + phase * 3.0f)) * 0.1f;
    const Vec2 along{w.x * (strength * (1.0f + flutter)), w.y * (strength * (1.0f + flutter))};
    const f32 across = strength * flutter * 0.6f;
    return {along.x - w.y * across, along.y + w.x * across};
}

f32 wind_max_bend(const scene::Wind& wind) noexcept {
    // Stärke höchstens (1 + gusts) × speed / 10; Flattern höchstens 0,32 längs und 0,192 quer.
    const f32 strength =
        std::max(wind.speed, 0.0f) / 10.0f * (1.0f + std::clamp(wind.gusts, 0.0f, 1.0f));
    return strength * 1.34f;
}

std::optional<scene::Wind> find_wind(world::World& world) {
    std::optional<scene::Wind> found;
    world.each<const scene::Wind>([&](const scene::Wind& wind) {
        if (!found) {
            found = wind;
        }
    });
    return found;
}

PlantModel build_plant_model(const terrain::VegetationKind& kind) {
    PlantModel model;
    const f32 height = std::max(kind.height, 0.05f);
    model.height = height;
    switch (kind.shape) {
    case terrain::PlantShape::Bush: {
        // Drei Ballen dicht am Boden.
        const f32 r = height * 0.55f;
        add_lump(model.crown, {0.0f, height * 0.45f, 0.0f}, {r, height * 0.5f, r}, 10, 7);
        add_lump(model.crown, {r * 0.55f, height * 0.32f, r * 0.2f},
                 {r * 0.6f, height * 0.33f, r * 0.6f}, 8, 6);
        add_lump(model.crown, {-r * 0.4f, height * 0.3f, -r * 0.45f},
                 {r * 0.55f, height * 0.3f, r * 0.55f}, 8, 6);
        break;
    }
    case terrain::PlantShape::Broadleaf: {
        const f32 trunk_height =
            kind.trunk_height > 0.0f ? std::min(kind.trunk_height, height * 0.8f) : height * 0.45f;
        const f32 trunk_radius = kind.trunk_radius > 0.0f ? kind.trunk_radius : height * 0.03f;
        const f32 crown = height - trunk_height;
        const f32 r = crown * 0.5f;
        // Stamm bis in die Krone, oben schmaler.
        add_tube(model.trunk, -0.3f, trunk_radius * 1.15f, trunk_height + crown * 0.4f,
                 trunk_radius * 0.6f, 7);
        const f32 middle = trunk_height + crown * 0.5f;
        add_lump(model.crown, {0.0f, middle + r * 0.1f, 0.0f}, {r * 0.95f, r * 0.85f, r * 0.95f},
                 12, 8);
        for (u32 i = 0; i < 3; ++i) {
            const f32 phi = tau * (static_cast<f32>(i) / 3.0f + 0.08f);
            add_lump(model.crown,
                     {std::sin(phi) * r * 0.5f,
                      middle - r * 0.15f + r * 0.12f * static_cast<f32>(i),
                      std::cos(phi) * r * 0.5f},
                     {r * 0.62f, r * 0.55f, r * 0.62f}, 9, 6);
        }
        break;
    }
    case terrain::PlantShape::Conifer: {
        const f32 trunk_height =
            kind.trunk_height > 0.0f ? std::min(kind.trunk_height, height * 0.8f) : height * 0.35f;
        const f32 trunk_radius = kind.trunk_radius > 0.0f ? kind.trunk_radius : height * 0.025f;
        add_tube(model.trunk, -0.3f, trunk_radius * 1.1f, height * 0.85f, trunk_radius * 0.35f, 7);
        // Vier Kegel übereinander, unten breit.
        const f32 start = trunk_height * 0.6f;
        const f32 span = height - start;
        const f32 r = span * 0.3f;
        for (u32 i = 0; i < 4; ++i) {
            const f32 fi = static_cast<f32>(i);
            const f32 bottom = start + span * 0.2f * fi;
            const f32 top = i == 3 ? height : bottom + span * (0.5f - 0.05f * fi);
            add_cone(model.crown, bottom, r * (1.0f - 0.2f * fi), top, 10);
        }
        break;
    }
    }
    model.radius = std::max(horizontal_radius(model.trunk), horizontal_radius(model.crown));
    return model;
}

f32 plant_distance(const terrain::VegetationKind& kind, f32 distance) noexcept {
    return kind.height * std::max(kind.max_scale, kind.min_scale) < 2.0f ? distance * 0.4f
                                                                         : distance;
}

u32 grass_slots(f32 distance, f32 start, f32 end, f32 density) noexcept {
    if (!(density > 0.0f) || !(distance < end)) {
        return 0;
    }
    const f32 keep = distance <= start
                         ? 1.0f
                         : std::clamp((end - distance) / std::max(end - start, 1e-3f), 0.0f, 1.0f);
    // Halme auf einem Dreieck von 0,25 m²; mindestens einer, damit das Ausdünnen im Shader weich
    // endet.
    const f32 wanted = std::ceil(density * 0.25f * keep);
    return std::clamp(static_cast<u32>(wanted), 1u, max_grass_slots);
}

} // namespace ngine::render
