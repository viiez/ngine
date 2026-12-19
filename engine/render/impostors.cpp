module;

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <span>
#include <vector>

module ngine.render;

import ngine.core;
import ngine.math;
import ngine.asset;

namespace ngine::render {

using math::Vec2;
using math::Vec3;

namespace {

// Gerastert wird mit 2 × 2 Proben je Texel; das Mittel ergibt die Deckung an den Rändern.
constexpr u32 supersample = 2;
// Schritte, mit denen leere Texel die Farbe ihrer Nachbarn bekommen (gegen dunkle Säume beim
// Filtern).
constexpr u32 dilate_steps = 4;

f32 linear_to_srgb(f32 c) {
    c = std::clamp(c, 0.0f, 1.0f);
    return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
}

u8 to_byte(f32 v) {
    return static_cast<u8>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f));
}

// Eine Probe des Rasters.
struct Sample {
    f32 depth = -std::numeric_limits<f32>::infinity();
    Vec3 color;
    Vec3 normal;
    bool covered = false;
};

f32 edge(Vec2 a, Vec2 b, Vec2 p) {
    return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
}

} // namespace

Vec3 hemi_octahedral_decode(Vec2 p) noexcept {
    // Zurückdrehen um 45°, dann Oktaeder mit y oben.
    const f32 x = (p.x + p.y) * 0.5f;
    const f32 z = (p.x - p.y) * 0.5f;
    const f32 y = 1.0f - std::abs(x) - std::abs(z);
    return math::normalize(Vec3{x, std::max(y, 0.0f), z});
}

Vec2 hemi_octahedral_encode(Vec3 direction) noexcept {
    Vec3 d = direction;
    d.y = std::max(d.y, 0.0f);
    const f32 sum = std::abs(d.x) + d.y + std::abs(d.z);
    if (sum <= 1e-12f) {
        return {};
    }
    const f32 x = d.x / sum;
    const f32 z = d.z / sum;
    return {x + z, x - z};
}

Vec3 impostor_frame_direction(u32 x, u32 y, u32 frames) noexcept {
    const auto n = static_cast<f32>(std::max(frames, 1u));
    return hemi_octahedral_decode({(static_cast<f32>(x) + 0.5f) / n * 2.0f - 1.0f,
                                   (static_cast<f32>(y) + 0.5f) / n * 2.0f - 1.0f});
}

ImpostorBasis impostor_basis(Vec3 direction) noexcept {
    // Rechts waagerecht, oben zur Hochachse; von oben gesehen gilt x als rechts.
    Vec3 right = math::cross(Vec3{0.0f, 1.0f, 0.0f}, direction);
    if (math::dot(right, right) < 1e-8f) {
        right = {1.0f, 0.0f, 0.0f};
    } else {
        right = math::normalize(right);
    }
    return {.right = right, .up = math::cross(direction, right)};
}

ImpostorAtlas begin_impostor(std::span<const ImpostorPart> parts, const ImpostorDesc& desc) {
    ImpostorAtlas atlas;
    atlas.frames = std::clamp(desc.frames, 1u, 32u);
    atlas.tile = std::clamp(desc.tile, 4u, 512u);
    const u32 size = atlas.size();
    atlas.albedo.assign(usize{size} * size * 4, 0);
    atlas.normal.assign(usize{size} * size * 4, 0);

    // Kugel um alle Punkte: Mitte der Box, Radius bis zum fernsten Punkt.
    constexpr f32 big = std::numeric_limits<f32>::max();
    Vec3 low{big, big, big};
    Vec3 high{-big, -big, -big};
    bool any = false;
    for (const ImpostorPart& part : parts) {
        for (const asset::Vertex& vertex : part.vertices) {
            low = math::min(low, vertex.position);
            high = math::max(high, vertex.position);
            any = true;
        }
    }
    if (!any) {
        return atlas;
    }
    atlas.center = (low + high) * 0.5f;
    for (const ImpostorPart& part : parts) {
        for (const asset::Vertex& vertex : part.vertices) {
            atlas.radius = std::max(atlas.radius, math::length(vertex.position - atlas.center));
        }
    }
    atlas.radius = std::max(atlas.radius, 1e-4f);
    return atlas;
}

void bake_impostor_view(ImpostorAtlas& atlas, std::span<const ImpostorPart> parts, u32 view) {
    if (atlas.radius <= 0.0f || view >= atlas.frames * atlas.frames) {
        return;
    }
    const u32 size = atlas.size();
    const u32 fx = view % atlas.frames;
    const u32 fy = view / atlas.frames;
    const u32 fine = atlas.tile * supersample;
    std::vector<Sample> samples(usize{fine} * fine);
    // Rastern mit supersample² Proben je Texel, dann auf die Texel der Kachel mitteln.
    {
        const Vec3 direction = impostor_frame_direction(fx, fy, atlas.frames);
        const ImpostorBasis basis = impostor_basis(direction);
        // Punkt im Netz auf die Ebene der Ansicht: Pixel (x nach rechts, y nach unten), Tiefe.
        const auto project = [&](Vec3 p) {
            const Vec3 d = p - atlas.center;
            const f32 u = math::dot(d, basis.right) / atlas.radius;
            const f32 v = math::dot(d, basis.up) / atlas.radius;
            return Vec3{(u * 0.5f + 0.5f) * static_cast<f32>(fine),
                        (0.5f - v * 0.5f) * static_cast<f32>(fine),
                        math::dot(d, direction) / atlas.radius};
        };
        for (const ImpostorPart& part : parts) {
            for (usize t = 0; t + 2 < part.indices.size(); t += 3) {
                const std::array<u32, 3> ids{part.indices[t], part.indices[t + 1],
                                             part.indices[t + 2]};
                if (ids[0] >= part.vertices.size() || ids[1] >= part.vertices.size() ||
                    ids[2] >= part.vertices.size()) {
                    continue;
                }
                std::array<Vec3, 3> s{};
                for (u32 k = 0; k < 3; ++k) {
                    s[k] = project(part.vertices[ids[k]].position);
                }
                const Vec2 a{s[0].x, s[0].y};
                const Vec2 b{s[1].x, s[1].y};
                const Vec2 c{s[2].x, s[2].y};
                const f32 area = edge(a, b, c);
                if (std::abs(area) < 1e-12f) {
                    continue;
                }
                const auto x0 = static_cast<i32>(std::floor(std::min({a.x, b.x, c.x})));
                const auto x1 = static_cast<i32>(std::ceil(std::max({a.x, b.x, c.x})));
                const auto y0 = static_cast<i32>(std::floor(std::min({a.y, b.y, c.y})));
                const auto y1 = static_cast<i32>(std::ceil(std::max({a.y, b.y, c.y})));
                const auto last = static_cast<i32>(fine) - 1;
                for (i32 y = std::max(y0, 0); y <= std::min(y1, last); ++y) {
                    for (i32 x = std::max(x0, 0); x <= std::min(x1, last); ++x) {
                        const Vec2 p{static_cast<f32>(x) + 0.5f, static_cast<f32>(y) + 0.5f};
                        // Beide Umläufe: Die Formen sind geschlossen, die nähere Seite
                        // gewinnt über die Tiefe.
                        const f32 w0 = edge(b, c, p) / area;
                        const f32 w1 = edge(c, a, p) / area;
                        const f32 w2 = edge(a, b, p) / area;
                        if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) {
                            continue;
                        }
                        const f32 depth = s[0].z * w0 + s[1].z * w1 + s[2].z * w2;
                        Sample& sample =
                            samples[static_cast<usize>(y) * fine + static_cast<usize>(x)];
                        if (depth <= sample.depth) {
                            continue;
                        }
                        Vec3 n = part.vertices[ids[0]].normal * w0 +
                                 part.vertices[ids[1]].normal * w1 +
                                 part.vertices[ids[2]].normal * w2;
                        const f32 n_length = math::length(n);
                        n = n_length > 1e-6f ? n / n_length : direction;
                        // Normalen zeigen bei geschlossenen Formen nach außen; sieht die
                        // Fläche weg, ist es die Innenseite.
                        if (math::dot(n, direction) < 0.0f) {
                            n = -n;
                        }
                        sample = {
                            .depth = depth, .color = part.color, .normal = n, .covered = true};
                    }
                }
            }
        }
        // Mitteln auf die Texel der Kachel.
        for (u32 ty = 0; ty < atlas.tile; ++ty) {
            for (u32 tx = 0; tx < atlas.tile; ++tx) {
                u32 count = 0;
                Vec3 color{};
                Vec3 normal{};
                f32 depth = 0.0f;
                for (u32 sy = 0; sy < supersample; ++sy) {
                    for (u32 sx = 0; sx < supersample; ++sx) {
                        const Sample& sample =
                            samples[usize{ty * supersample + sy} * fine + (tx * supersample + sx)];
                        if (!sample.covered) {
                            continue;
                        }
                        ++count;
                        color = color + sample.color;
                        normal = normal + sample.normal;
                        depth += sample.depth;
                    }
                }
                const usize texel =
                    (usize{fy * atlas.tile + ty} * size + (fx * atlas.tile + tx)) * 4;
                if (count == 0) {
                    continue;
                }
                const f32 inverse = 1.0f / static_cast<f32>(count);
                color = color * inverse;
                const f32 n_length = math::length(normal);
                normal = n_length > 1e-6f ? normal / n_length : direction;
                depth *= inverse;
                atlas.albedo[texel + 0] = to_byte(linear_to_srgb(color.x));
                atlas.albedo[texel + 1] = to_byte(linear_to_srgb(color.y));
                atlas.albedo[texel + 2] = to_byte(linear_to_srgb(color.z));
                atlas.albedo[texel + 3] =
                    to_byte(static_cast<f32>(count) / static_cast<f32>(supersample * supersample));
                atlas.normal[texel + 0] = to_byte(normal.x * 0.5f + 0.5f);
                atlas.normal[texel + 1] = to_byte(normal.y * 0.5f + 0.5f);
                atlas.normal[texel + 2] = to_byte(normal.z * 0.5f + 0.5f);
                atlas.normal[texel + 3] = to_byte(depth * 0.5f + 0.5f);
            }
        }
    }

    // Leere Texel nehmen Farbe, Normale und Tiefe des ersten gedeckten Nachbarn derselben Kachel
    // (Deckung bleibt 0), damit bilineares Filtern und Mip-Stufen am Rand keine Säume ziehen.
    const u32 tile = atlas.tile;
    const u32 x0 = fx * tile;
    const u32 y0 = fy * tile;
    std::vector<u8> albedo(usize{tile} * tile * 4);
    std::vector<u8> normal(usize{tile} * tile * 4);
    std::vector<u8> filled(usize{tile} * tile);
    for (u32 step = 0; step < dilate_steps; ++step) {
        // Stand vor diesem Schritt (nur die Kachel).
        for (u32 y = 0; y < tile; ++y) {
            for (u32 x = 0; x < tile; ++x) {
                const usize i = (usize{y0 + y} * size + (x0 + x)) * 4;
                const usize t = usize{y} * tile + x;
                std::copy_n(atlas.albedo.begin() + static_cast<std::ptrdiff_t>(i), 4,
                            albedo.begin() + static_cast<std::ptrdiff_t>(t * 4));
                std::copy_n(atlas.normal.begin() + static_cast<std::ptrdiff_t>(i), 4,
                            normal.begin() + static_cast<std::ptrdiff_t>(t * 4));
                filled[t] = (albedo[t * 4 + 3] > 0 || normal[t * 4 + 3] > 0) ? 1 : 0;
            }
        }
        for (u32 y = 0; y < tile; ++y) {
            for (u32 x = 0; x < tile; ++x) {
                const usize t = usize{y} * tile + x;
                if (filled[t] != 0) {
                    continue;
                }
                const usize i = (usize{y0 + y} * size + (x0 + x)) * 4;
                constexpr std::array<std::array<i32, 2>, 4> neighbors{
                    {{1, 0}, {-1, 0}, {0, 1}, {0, -1}}};
                for (const auto& offset : neighbors) {
                    const i32 nx = static_cast<i32>(x) + offset[0];
                    const i32 ny = static_cast<i32>(y) + offset[1];
                    if (nx < 0 || ny < 0 || nx >= static_cast<i32>(tile) ||
                        ny >= static_cast<i32>(tile)) {
                        continue;
                    }
                    const usize j = static_cast<usize>(ny) * tile + static_cast<usize>(nx);
                    if (filled[j] == 0) {
                        continue;
                    }
                    for (u32 k = 0; k < 3; ++k) {
                        atlas.albedo[i + k] = albedo[j * 4 + k];
                        atlas.normal[i + k] = normal[j * 4 + k];
                    }
                    atlas.normal[i + 3] = normal[j * 4 + 3];
                    break;
                }
            }
        }
    }
}

ImpostorAtlas bake_impostor(std::span<const ImpostorPart> parts, const ImpostorDesc& desc) {
    ImpostorAtlas atlas = begin_impostor(parts, desc);
    for (u32 view = 0; view < atlas.frames * atlas.frames; ++view) {
        bake_impostor_view(atlas, parts, view);
    }
    return atlas;
}

} // namespace ngine::render
