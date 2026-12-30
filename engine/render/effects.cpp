module;

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <expected>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

module ngine.render;

import ngine.core;
import ngine.math;
import ngine.scene;
import ngine.asset;

namespace ngine::render {

namespace {

using math::Vec2;
using math::Vec3;
using math::Vec4;

// Ganzzahliges Mischen (lowbias32 nach Chris Wellons), wie hash32() in particles.slang.
u32 hash32(u32 x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

f32 random01(u32 seed, u32 index) {
    return static_cast<f32>(hash32(seed ^ hash32(index)) >> 8) * (1.0f / 16777216.0f);
}

f32 saturate(f32 x) {
    return std::clamp(x, 0.0f, 1.0f);
}

f32 smoothstep(f32 edge0, f32 edge1, f32 x) {
    const f32 t = saturate((x - edge0) / (edge1 - edge0));
    return t * t * (3.0f - 2.0f * t);
}

// Wertrauschen in [0, 1] auf einem ganzzahligen Gitter mit weicher Interpolation.
f32 lattice(i32 x, i32 y, u32 seed) {
    return random01(seed, static_cast<u32>(x) * 0x9e3779b1u ^ static_cast<u32>(y) * 0x85ebca77u);
}

f32 value_noise(f32 x, f32 y, u32 seed) {
    const f32 fx = std::floor(x);
    const f32 fy = std::floor(y);
    const auto ix = static_cast<i32>(fx);
    const auto iy = static_cast<i32>(fy);
    const f32 tx = x - fx;
    const f32 ty = y - fy;
    const f32 ux = tx * tx * (3.0f - 2.0f * tx);
    const f32 uy = ty * ty * (3.0f - 2.0f * ty);
    const f32 a = std::lerp(lattice(ix, iy, seed), lattice(ix + 1, iy, seed), ux);
    const f32 b = std::lerp(lattice(ix, iy + 1, seed), lattice(ix + 1, iy + 1, seed), ux);
    return std::lerp(a, b, uy);
}

// Vier Lagen Rauschen, zusammen in [0, 1].
f32 fbm(f32 x, f32 y, u32 seed) {
    f32 sum = 0.0f;
    f32 amplitude = 0.5f;
    f32 total = 0.0f;
    for (u32 octave = 0; octave < 4; ++octave) {
        sum += value_noise(x, y, seed + octave * 101u) * amplitude;
        total += amplitude;
        x *= 2.0f;
        y *= 2.0f;
        amplitude *= 0.5f;
    }
    return sum / total;
}

std::byte to_byte(f32 value) {
    return static_cast<std::byte>(static_cast<u8>(std::lround(saturate(value) * 255.0f)));
}

std::byte to_srgb_byte(f32 linear) {
    const f32 c = saturate(linear);
    const f32 encoded = c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
    return to_byte(encoded);
}

asset::Image blank_image(std::string name, u32 width, u32 height) {
    asset::Image image;
    image.name = std::move(name);
    image.width = width;
    image.height = height;
    image.pixels.assign(usize{width} * height * 4, std::byte{0});
    return image;
}

void put(asset::Image& image, u32 x, u32 y, Vec3 rgb, f32 alpha, bool srgb) {
    const usize at = (usize{y} * image.width + x) * 4;
    image.pixels[at + 0] = srgb ? to_srgb_byte(rgb.x) : to_byte(rgb.x);
    image.pixels[at + 1] = srgb ? to_srgb_byte(rgb.y) : to_byte(rgb.y);
    image.pixels[at + 2] = srgb ? to_srgb_byte(rgb.z) : to_byte(rgb.z);
    image.pixels[at + 3] = to_byte(alpha);
}

// Stelle eines Pixels in einer Kachel in [-1, 1], y nach oben.
Vec2 tile_point(u32 x, u32 y, u32 size) {
    const f32 s = static_cast<f32>(size);
    return {(static_cast<f32>(x) + 0.5f) / s * 2.0f - 1.0f,
            1.0f - (static_cast<f32>(y) + 0.5f) / s * 2.0f};
}

f32 length2(Vec2 p) {
    return std::sqrt(p.x * p.x + p.y * p.y);
}

// Ein Bild eines Flipbooks: Helligkeit und Dichte einer Form zum Anteil t des Lebens.
std::pair<f32, f32> flipbook_texel(scene::ParticleShape shape, Vec2 p, f32 t, u32 frame) {
    const f32 r = length2(p);
    const f32 border = saturate(1.0f - r);
    switch (shape) {
    case scene::ParticleShape::Glow: {
        return {1.0f, border * border};
    }
    case scene::ParticleShape::Flame: {
        // Zunge von unten (y = -0,8) bis zur Spitze, deren Rand flackert; im Leben kleiner.
        const f32 scale = 1.0f - 0.45f * t;
        const f32 y = p.y / scale;
        const f32 height = saturate((y + 0.85f) / 1.7f);
        const f32 wobble =
            (value_noise(y * 3.0f - static_cast<f32>(frame) * 0.9f, 3.5f, 11u) - 0.5f) * 0.35f;
        const f32 x = p.x / scale + wobble * height;
        const f32 width = 0.55f * (1.0f - std::pow(height, 1.6f)) * (y > -0.85f ? 1.0f : 0.0f);
        const f32 inside = smoothstep(width, width * 0.55f, std::abs(x));
        const f32 detail =
            0.75f + 0.25f * value_noise(x * 6.0f, y * 4.0f - static_cast<f32>(frame), 17u);
        const f32 core = 1.0f - smoothstep(0.0f, width + 0.05f, std::abs(x)) * 0.45f;
        return {core * (1.0f - 0.35f * height), inside * detail * border};
    }
    case scene::ParticleShape::Smoke: {
        // Weiche Wolke aus Rauschen, die im Leben aufgeht und dünner wird; oben heller (Licht von
        // oben), unten dunkler.
        const f32 grow = 0.65f + 0.35f * t;
        const f32 q = r / grow;
        const f32 n = fbm(p.x * 2.5f + static_cast<f32>(frame) * 0.15f, p.y * 2.5f + t * 0.8f, 23u);
        const f32 density = saturate((n * 1.6f - q * 1.2f) * 1.8f) * (1.0f - 0.35f * t);
        return {0.72f + 0.28f * saturate(p.y * 0.5f + 0.5f), density * border * border};
    }
    case scene::ParticleShape::Spark: {
        // Schmaler Strich entlang y; der Shader streckt ihn entlang der Bewegung.
        const f32 a = std::exp(-(p.x * p.x * 60.0f + p.y * p.y * 3.0f));
        return {1.0f, a * border};
    }
    case scene::ParticleShape::Dust: {
        const f32 n = fbm(p.x * 4.0f + static_cast<f32>(frame) * 0.3f, p.y * 4.0f, 41u);
        const f32 clumps = smoothstep(0.42f, 0.7f, n);
        return {0.85f + 0.15f * n, clumps * border * (1.0f - 0.5f * t)};
    }
    }
    return {1.0f, 0.0f};
}

// Abstand eines Punkts zur Strecke a–b.
f32 segment_distance(Vec2 p, Vec2 a, Vec2 b) {
    const Vec2 ab{b.x - a.x, b.y - a.y};
    const Vec2 ap{p.x - a.x, p.y - a.y};
    const f32 t =
        saturate((ap.x * ab.x + ap.y * ab.y) / std::max(ab.x * ab.x + ab.y * ab.y, 1e-8f));
    return length2({ap.x - ab.x * t, ap.y - ab.y * t});
}

// Farbe und Deckung eines Decals an der Stelle p ([-1, 1]).
std::pair<Vec3, f32> decal_texel(scene::DecalShape shape, Vec2 p) {
    const f32 r = length2(p);
    const f32 angle = std::atan2(p.y, p.x);
    switch (shape) {
    case scene::DecalShape::Blood: {
        // Lache mit ausgefranstem Rand und Spritzern ringsum.
        const f32 edge =
            0.42f +
            0.16f * (fbm(std::cos(angle) * 2.0f + 5.0f, std::sin(angle) * 2.0f + 5.0f, 3u) - 0.5f) *
                2.0f;
        f32 a = smoothstep(edge + 0.02f, edge - 0.02f, r);
        for (u32 i = 0; i < 18; ++i) {
            const f32 d = 0.45f + 0.45f * random01(5u, i * 3u);
            const f32 phi = random01(5u, i * 3u + 1u) * 6.2831853f;
            const f32 size = 0.015f + 0.05f * random01(5u, i * 3u + 2u) * (1.0f - d * 0.6f);
            const Vec2 c{std::cos(phi) * d, std::sin(phi) * d};
            a = std::max(a, smoothstep(size, size * 0.6f, length2({p.x - c.x, p.y - c.y})));
        }
        const f32 shade = 0.75f + 0.25f * fbm(p.x * 5.0f, p.y * 5.0f, 9u);
        return {Vec3{0.32f, 0.012f, 0.01f} * shade, a * smoothstep(1.0f, 0.95f, r)};
    }
    case scene::DecalShape::BloodDrops: {
        // Tropfen entlang x, kleiner werdend, in Laufrichtung länglich.
        f32 a = 0.0f;
        for (u32 i = 0; i < 8; ++i) {
            const f32 x = -0.8f + 1.6f * static_cast<f32>(i) / 7.0f;
            const f32 y = (random01(13u, i) - 0.5f) * 0.25f;
            const f32 size = 0.1f - 0.008f * static_cast<f32>(i);
            const Vec2 d{(p.x - x) / 1.4f, p.y - y};
            a = std::max(a, smoothstep(size, size * 0.7f, length2(d)));
            const Vec2 s{p.x - x - size * 1.6f, p.y - y + (random01(13u, i + 50u) - 0.5f) * 0.1f};
            a = std::max(a, smoothstep(size * 0.3f, size * 0.15f, length2(s)));
        }
        return {Vec3{0.3f, 0.01f, 0.01f},
                a * smoothstep(1.0f, 0.95f, std::max(std::abs(p.x), std::abs(p.y)))};
    }
    case scene::DecalShape::Footprint: {
        // Sohle eines Stiefels, Spitze nach oben: Ballen und Ferse, quer gerillt.
        const Vec2 ball{p.x / 0.3f, (p.y - 0.3f) / 0.48f};
        const Vec2 heel{p.x / 0.24f, (p.y + 0.56f) / 0.3f};
        const f32 sole =
            std::max(smoothstep(1.0f, 0.9f, length2(ball)), smoothstep(1.0f, 0.9f, length2(heel)));
        const f32 tread = std::sin(p.y * 42.0f) > -0.3f ? 1.0f : 0.35f;
        const f32 dirt = 0.7f + 0.3f * fbm(p.x * 6.0f, p.y * 6.0f, 19u);
        return {Vec3{0.07f, 0.05f, 0.035f}, sole * tread * dirt * 0.85f};
    }
    case scene::DecalShape::Symbol: {
        // Eingeritzter Kreis mit Pentagramm, zittrige Linien.
        const f32 jitter = (fbm(p.x * 9.0f, p.y * 9.0f, 29u) - 0.5f) * 0.03f;
        f32 d = std::abs(r - 0.72f + jitter);
        std::array<Vec2, 5> star{};
        for (u32 i = 0; i < 5; ++i) {
            const f32 phi = 1.5707963f + static_cast<f32>(i) * 6.2831853f / 5.0f;
            star[i] = {std::cos(phi) * 0.68f, std::sin(phi) * 0.68f};
        }
        for (u32 i = 0; i < 5; ++i) {
            d = std::min(
                d, segment_distance({p.x + jitter, p.y - jitter}, star[i], star[(i + 2) % 5]));
        }
        const f32 a = smoothstep(0.035f, 0.02f, d) * (0.7f + 0.3f * fbm(p.x * 20.0f, p.y, 31u));
        return {Vec3{0.03f, 0.02f, 0.018f}, a};
    }
    case scene::DecalShape::Scorch: {
        // Brandfleck: innen schwarz, zum ausgefransten Rand braun und dünner.
        const f32 n = fbm(p.x * 3.0f + 9.0f, p.y * 3.0f + 9.0f, 37u);
        const f32 a = saturate((0.95f - r + (n - 0.5f) * 0.5f) * 2.2f);
        const Vec3 color =
            Vec3{0.012f, 0.01f, 0.008f} * (1.0f - r) + Vec3{0.06f, 0.04f, 0.025f} * r;
        return {color, a * 0.95f};
    }
    }
    return {Vec3{}, 0.0f};
}

Vec3 cookie_texel(scene::LightCookie cookie, Vec2 p) {
    const f32 r = length2(p);
    const f32 edge = smoothstep(1.0f, 0.88f, r);
    switch (cookie) {
    case scene::LightCookie::None: return Vec3{1.0f, 1.0f, 1.0f} * edge;
    case scene::LightCookie::Flashlight: {
        // Heller Kern mit schwachem Hof, ein dunkler Ring zwischen beiden, Ringe des Reflektors
        // nach außen, ein dunkler Fleck in der Mitte (Glühbirne) und Schmutz auf dem Glas. Kräftig
        // genug, dass man das Muster auf einer Wand in einigen Metern erkennt.
        f32 v = 0.22f + 0.78f * std::exp(-r * r * 6.0f);
        const f32 gap = (r - 0.38f) / 0.05f;
        v *= 1.0f - 0.55f * std::exp(-gap * gap);
        v *= 1.0f - 0.4f * (0.5f + 0.5f * std::sin(r * 34.0f)) * smoothstep(0.45f, 0.85f, r);
        v *= 1.0f - 0.6f * std::exp(-r * r * 300.0f);
        v *= 0.8f + 0.2f * fbm(p.x * 6.0f + 3.0f, p.y * 6.0f + 3.0f, 43u);
        // Wärmer am Rand, wie bei einer alten Lampe.
        return Vec3{1.0f, 0.96f - 0.08f * r, 0.9f - 0.2f * r} * (v * edge);
    }
    case scene::LightCookie::Window: {
        // Vier Scheiben mit Kreuz und Rahmen.
        const f32 bars = std::min(smoothstep(0.035f, 0.06f, std::abs(p.x)),
                                  smoothstep(0.035f, 0.06f, std::abs(p.y)));
        const f32 frame = smoothstep(0.92f, 0.88f, std::max(std::abs(p.x), std::abs(p.y)));
        const f32 glass = 0.85f + 0.15f * fbm(p.x * 3.0f, p.y * 8.0f, 47u);
        return Vec3{1.0f, 1.0f, 1.0f} * (bars * frame * glass);
    }
    case scene::LightCookie::Leaves: {
        const f32 n = fbm(p.x * 3.5f + 1.0f, p.y * 3.5f + 2.0f, 53u);
        const f32 gaps = smoothstep(0.48f, 0.6f, n);
        return Vec3{0.9f, 1.0f, 0.85f} * ((0.12f + 0.88f * gaps) * edge);
    }
    }
    return Vec3{};
}

// Zerlegt Text in Zahlen (Leerzeichen, Zeilenumbrüche und Kommas trennen).
std::optional<std::vector<f32>> numbers(std::string_view text) {
    std::vector<f32> values;
    usize at = 0;
    while (at < text.size()) {
        while (at < text.size() && (text[at] == ' ' || text[at] == '\t' || text[at] == '\r' ||
                                    text[at] == '\n' || text[at] == ',')) {
            ++at;
        }
        if (at >= text.size()) {
            break;
        }
        usize end = at;
        while (end < text.size() && text[end] != ' ' && text[end] != '\t' && text[end] != '\r' &&
               text[end] != '\n' && text[end] != ',') {
            ++end;
        }
        f32 value = 0.0f;
        const auto result = std::from_chars(text.data() + at, text.data() + end, value);
        if (result.ec != std::errc{} || result.ptr != text.data() + end) {
            return std::nullopt;
        }
        values.push_back(value);
        at = end;
    }
    return values;
}

// Index und Anteil eines Werts in einer aufsteigenden Folge (geklemmt).
std::pair<usize, f32> locate(const std::vector<f32>& axis, f32 value) {
    if (axis.size() < 2 || value <= axis.front()) {
        return {0, 0.0f};
    }
    if (value >= axis.back()) {
        return {axis.size() - 2, 1.0f};
    }
    const auto upper = std::ranges::upper_bound(axis, value);
    const auto index = static_cast<usize>(upper - axis.begin()) - 1;
    const f32 span = axis[index + 1] - axis[index];
    return {index, span > 0.0f ? (value - axis[index]) / span : 0.0f};
}

} // namespace

// --- Partikel ---------------------------------------------------------------------------------

asset::Image make_particle_atlas(u32 frame_size) {
    frame_size = std::max(frame_size, 4u);
    const u32 tile = frame_size * flipbook_columns;
    asset::Image image =
        blank_image("Particles (Flipbooks)", tile * scene::particle_shape_count, tile);
    for (u32 shape = 0; shape < scene::particle_shape_count; ++shape) {
        for (u32 frame = 0; frame < flipbook_frames; ++frame) {
            const f32 t = static_cast<f32>(frame) / static_cast<f32>(flipbook_frames - 1);
            const u32 x0 = shape * tile + (frame % flipbook_columns) * frame_size;
            const u32 y0 = (frame / flipbook_columns) * frame_size;
            for (u32 y = 0; y < frame_size; ++y) {
                for (u32 x = 0; x < frame_size; ++x) {
                    const auto [brightness, alpha] =
                        flipbook_texel(static_cast<scene::ParticleShape>(shape),
                                       tile_point(x, y, frame_size), t, frame);
                    put(image, x0 + x, y0 + y, Vec3{brightness, brightness, brightness}, alpha,
                        false);
                }
            }
        }
    }
    return image;
}

u32 particle_capacity(const scene::ParticleEmitter& emitter) {
    const f64 life = std::max(static_cast<f64>(emitter.lifetime), 0.0) *
                     (1.0 + std::clamp(static_cast<f64>(emitter.lifetime_spread), 0.0, 1.0));
    const f64 steady = std::ceil(std::max(static_cast<f64>(emitter.rate), 0.0) * life);
    const f64 wanted = steady + static_cast<f64>(emitter.burst);
    return static_cast<u32>(std::clamp(wanted, 1.0, static_cast<f64>(max_particles_per_emitter)));
}

void ParticleAllocator::reset(u32 capacity) {
    capacity_ = capacity;
    free_.clear();
    if (capacity > 0) {
        free_.push_back({.offset = 0, .count = capacity});
    }
}

std::optional<ParticleRange> ParticleAllocator::allocate(u32 count, u32 minimum) {
    count = std::max(count, 1u);
    minimum = std::clamp(minimum, 1u, count);
    auto chosen = free_.end();
    for (auto it = free_.begin(); it != free_.end(); ++it) {
        if (it->count >= count) {
            chosen = it;
            break;
        }
        if (it->count >= minimum && (chosen == free_.end() || it->count > chosen->count)) {
            chosen = it;
        }
    }
    if (chosen == free_.end()) {
        return std::nullopt;
    }
    const ParticleRange range{.offset = chosen->offset, .count = std::min(count, chosen->count)};
    chosen->offset += range.count;
    chosen->count -= range.count;
    if (chosen->count == 0) {
        free_.erase(chosen);
    }
    return range;
}

void ParticleAllocator::release(ParticleRange range) {
    if (range.count == 0) {
        return;
    }
    auto next = std::ranges::lower_bound(free_, range.offset, {}, &ParticleRange::offset);
    next = free_.insert(next, range);
    // Mit dem Nachfolger und dem Vorgänger verschmelzen.
    if (auto after = std::next(next);
        after != free_.end() && next->offset + next->count == after->offset) {
        next->count += after->count;
        free_.erase(after);
    }
    if (next != free_.begin()) {
        auto before = std::prev(next);
        if (before->offset + before->count == next->offset) {
            before->count += next->count;
            free_.erase(next);
        }
    }
}

u32 ParticleAllocator::free_slots() const noexcept {
    u32 sum = 0;
    for (const ParticleRange& range : free_) {
        sum += range.count;
    }
    return sum;
}

u64 particles_emitted(f32 rate, f64 time) {
    if (!(rate > 0.0f) || !(time > 0.0)) {
        return 0;
    }
    return static_cast<u64>(std::floor(static_cast<f64>(rate) * time));
}

u32 particle_depth_bin(f32 view_depth) {
    if (!(view_depth > particle_near)) {
        return particle_sort_bins - 1;
    }
    const f32 t = std::log(view_depth / particle_near) / std::log(particle_far / particle_near);
    const auto step =
        static_cast<u32>(std::clamp(t, 0.0f, 0.999999f) * static_cast<f32>(particle_sort_bins));
    return particle_sort_bins - 1 - std::min(step, particle_sort_bins - 1);
}

f32 particle_random(u32 seed, u32 index) {
    return random01(seed, index);
}

// --- Decals -----------------------------------------------------------------------------------

asset::Image make_decal_atlas(u32 tile) {
    tile = std::max(tile, 4u);
    asset::Image image = blank_image("Decals", tile * scene::decal_shape_count, tile);
    for (u32 shape = 0; shape < scene::decal_shape_count; ++shape) {
        for (u32 y = 0; y < tile; ++y) {
            for (u32 x = 0; x < tile; ++x) {
                const auto [color, alpha] =
                    decal_texel(static_cast<scene::DecalShape>(shape), tile_point(x, y, tile));
                put(image, shape * tile + x, y, color, alpha, true);
            }
        }
    }
    return image;
}

std::optional<GpuDecal> make_gpu_decal(const math::Affine& transform, const scene::Decal& decal,
                                       math::DVec3 origin) {
    const Vec3 size{std::max(std::abs(decal.size.x), 1e-3f),
                    std::max(std::abs(decal.size.y), 1e-3f),
                    std::max(std::abs(decal.size.z), 1e-3f)};
    const math::Mat3 box = math::Mat3::from_columns(
        transform.linear[0] * size.x, transform.linear[1] * size.y, transform.linear[2] * size.z);
    const std::optional<math::Mat3> inverse = math::try_inverse(box);
    if (!inverse) {
        return std::nullopt;
    }
    const Vec3 center = math::to_f32(transform.translation - origin);
    GpuDecal gpu{};
    for (u32 row = 0; row < 3; ++row) {
        const Vec3 r{(*inverse)[0][row], (*inverse)[1][row], (*inverse)[2][row]};
        gpu.rows[row] = math::extend(r, -math::dot(r, center));
    }
    gpu.axis = math::extend(math::normalize(box[1]), std::cos(decal.angle_fade));
    gpu.color = math::extend(decal.color, std::clamp(decal.opacity, 0.0f, 1.0f));
    gpu.params = {static_cast<f32>(static_cast<u32>(decal.shape)), decal.roughness,
                  std::cos(decal.rotation), std::sin(decal.rotation)};
    const f32 radius = 0.5f * std::sqrt(math::dot(box[0], box[0]) + math::dot(box[1], box[1]) +
                                        math::dot(box[2], box[2]));
    gpu.bounds = math::extend(center, radius);
    return gpu;
}

std::optional<Vec2> decal_uv(const GpuDecal& decal, Vec3 point) {
    const Vec4 p = math::extend(point, 1.0f);
    const Vec3 local{math::dot(decal.rows[0], p), math::dot(decal.rows[1], p),
                     math::dot(decal.rows[2], p)};
    if (std::abs(local.x) > 0.5f || std::abs(local.y) > 0.5f || std::abs(local.z) > 0.5f) {
        return std::nullopt;
    }
    const f32 c = decal.params.z;
    const f32 s = decal.params.w;
    return Vec2{c * local.x - s * local.z + 0.5f, s * local.x + c * local.z + 0.5f};
}

// --- Lichtmasken ------------------------------------------------------------------------------

asset::Image make_light_cookie(scene::LightCookie cookie, u32 size) {
    size = std::max(size, 4u);
    asset::Image image = blank_image("Light Mask", size, size);
    for (u32 y = 0; y < size; ++y) {
        for (u32 x = 0; x < size; ++x) {
            put(image, x, y, cookie_texel(cookie, tile_point(x, y, size)), 1.0f, false);
        }
    }
    return image;
}

LightBasis light_basis(Vec3 axis) {
    const Vec3 reference =
        std::abs(axis.y) < 0.99f ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
    const Vec3 right = math::normalize(math::cross(axis, reference));
    return {.right = right, .up = math::cross(right, axis)};
}

std::optional<Vec2> cookie_uv(Vec3 axis, f32 outer_angle, Vec3 direction) {
    const f32 along = math::dot(direction, axis);
    if (along <= 1e-4f) {
        return std::nullopt;
    }
    const f32 spread = along * std::tan(std::clamp(outer_angle, 1e-3f, 1.5f));
    const LightBasis basis = light_basis(axis);
    const f32 x = math::dot(direction, basis.right) / spread;
    const f32 y = math::dot(direction, basis.up) / spread;
    if (x * x + y * y > 1.0f) {
        return std::nullopt;
    }
    return Vec2{0.5f + 0.5f * x, 0.5f - 0.5f * y};
}

std::expected<IesProfile, std::string> parse_ies(std::string_view text) {
    // Kopfzeilen bis TILT=; danach nur Zahlen.
    const usize tilt = text.find("TILT=");
    if (tilt == std::string_view::npos) {
        return std::unexpected("IES: no TILT= line");
    }
    usize line_end = text.find('\n', tilt);
    if (line_end == std::string_view::npos) {
        return std::unexpected("IES: file ends after TILT=");
    }
    std::string_view tilt_value = text.substr(tilt + 5, line_end - tilt - 5);
    while (!tilt_value.empty() && (tilt_value.back() == '\r' || tilt_value.back() == ' ')) {
        tilt_value.remove_suffix(1);
    }
    const auto values = numbers(text.substr(line_end + 1));
    if (!values) {
        return std::unexpected("IES: invalid number after TILT=");
    }
    usize at = 0;
    const auto take = [&](usize count) -> std::optional<std::span<const f32>> {
        if (at + count > values->size()) {
            return std::nullopt;
        }
        const std::span<const f32> span{values->data() + at, count};
        at += count;
        return span;
    };
    if (tilt_value == "INCLUDE") {
        // Lage der Lampe, Zahl der Paare, Winkel und Faktoren: werden übergangen.
        const auto head = take(2);
        if (!head) {
            return std::unexpected("IES: incomplete TILT data");
        }
        const auto pairs = static_cast<usize>((*head)[1]);
        if (!take(pairs * 2)) {
            return std::unexpected("IES: incomplete TILT data");
        }
    } else if (tilt_value != "NONE") {
        return std::unexpected("IES: TILT from another file is not supported");
    }
    const auto header = take(13);
    if (!header) {
        return std::unexpected("IES: incomplete header of the measured values");
    }
    const f32 multiplier = (*header)[2];
    const auto vertical_count = static_cast<i64>((*header)[3]);
    const auto horizontal_count = static_cast<i64>((*header)[4]);
    const auto photometric = static_cast<i64>((*header)[5]);
    if (vertical_count < 1 || horizontal_count < 1 || vertical_count > 4096 ||
        horizontal_count > 4096) {
        return std::unexpected("IES: invalid number of angles");
    }
    if (photometric != 1) {
        return std::unexpected("IES: only type C is supported");
    }
    const auto vertical = take(static_cast<usize>(vertical_count));
    const auto horizontal = take(static_cast<usize>(horizontal_count));
    const auto candela = take(static_cast<usize>(vertical_count * horizontal_count));
    if (!vertical || !horizontal || !candela) {
        return std::unexpected("IES: too few values");
    }
    IesProfile profile;
    profile.vertical.assign(vertical->begin(), vertical->end());
    profile.horizontal.assign(horizontal->begin(), horizontal->end());
    profile.candela.reserve(candela->size());
    for (const f32 value : *candela) {
        const f32 scaled = std::max(value * multiplier, 0.0f);
        profile.candela.push_back(scaled);
        profile.peak = std::max(profile.peak, scaled);
    }
    if (!std::ranges::is_sorted(profile.vertical) || !std::ranges::is_sorted(profile.horizontal)) {
        return std::unexpected("IES: angles not ascending");
    }
    return profile;
}

f32 ies_candela(const IesProfile& profile, f32 vertical, f32 horizontal) {
    if (profile.vertical.empty() || profile.horizontal.empty() || profile.candela.empty()) {
        return 0.0f;
    }
    if (vertical < profile.vertical.front() - 1e-3f || vertical > profile.vertical.back() + 1e-3f) {
        return 0.0f;
    }
    // Symmetrien: Der letzte horizontale Winkel sagt, welcher Teil gemessen ist.
    horizontal = std::fmod(horizontal, 360.0f);
    if (horizontal < 0.0f) {
        horizontal += 360.0f;
    }
    const f32 last = profile.horizontal.back();
    if (profile.horizontal.size() == 1) {
        horizontal = profile.horizontal.front();
    } else if (last <= 90.0f + 1e-3f) {
        horizontal = horizontal > 270.0f   ? 360.0f - horizontal
                     : horizontal > 180.0f ? horizontal - 180.0f
                     : horizontal > 90.0f  ? 180.0f - horizontal
                                           : horizontal;
    } else if (last <= 180.0f + 1e-3f) {
        horizontal = horizontal > 180.0f ? 360.0f - horizontal : horizontal;
    }
    const usize rows = profile.vertical.size();
    const auto [v, tv] = locate(profile.vertical, vertical);
    const auto [h, th] = locate(profile.horizontal, horizontal);
    const auto at = [&](usize hi, usize vi) {
        return profile
            .candela[std::min(hi, profile.horizontal.size() - 1) * rows + std::min(vi, rows - 1)];
    };
    const f32 low = std::lerp(at(h, v), at(h, v + 1), tv);
    const f32 high = std::lerp(at(h + 1, v), at(h + 1, v + 1), tv);
    return std::lerp(low, high, profile.horizontal.size() == 1 ? 0.0f : th);
}

asset::Image bake_ies(const IesProfile& profile, u32 width, u32 height) {
    width = std::max(width, 1u);
    height = std::max(height, 1u);
    asset::Image image = blank_image("Light Profile", width, height);
    const f32 scale = profile.peak > 0.0f ? 1.0f / profile.peak : 0.0f;
    for (u32 y = 0; y < height; ++y) {
        const f32 vertical = (static_cast<f32>(y) + 0.5f) / static_cast<f32>(height) * 180.0f;
        for (u32 x = 0; x < width; ++x) {
            const f32 horizontal = (static_cast<f32>(x) + 0.5f) / static_cast<f32>(width) * 360.0f;
            const f32 value = ies_candela(profile, vertical, horizontal) * scale;
            put(image, x, y, Vec3{value, value, value}, 1.0f, false);
        }
    }
    return image;
}

// --- Kameraeffekte ----------------------------------------------------------------------------

f32 circle_of_confusion(f32 depth, const scene::PostProcess& post) {
    if (!(post.dof_blur > 0.0f)) {
        return 0.0f;
    }
    const f32 focus = std::max(post.focus_distance, 0.01f);
    const f32 range = std::max(post.focus_range, 0.0f);
    const f32 near_edge = focus - range;
    const f32 far_edge = focus + range;
    f32 t = 0.0f;
    if (depth < near_edge) {
        t = smoothstep(0.0f, 1.0f, (near_edge - depth) / std::max(near_edge * 0.5f, 0.05f));
    } else if (depth > far_edge) {
        t = smoothstep(0.0f, 1.0f, (depth - far_edge) / std::max(far_edge, 0.05f));
    }
    return post.dof_blur * t;
}

bool has_depth_of_field(const scene::PostProcess& post) {
    return post.dof_blur > 0.0f;
}

bool has_motion_blur(const scene::PostProcess& post) {
    return post.motion_blur > 0.0f;
}

bool has_lens_flare(const scene::PostProcess& post) {
    return post.lens_flare > 0.0f && post.bloom_intensity > 0.0f;
}

f32 lens_flare_scale(u32 index) {
    // Wie ghost_scale() in flare.slang.
    constexpr f32 scales[lens_flare_ghosts] = {-1.0f, -1.6f, -2.7f, 1.8f, 3.5f};
    return scales[index % lens_flare_ghosts];
}

math::Vec2 lens_flare_ghost(math::Vec2 uv, u32 index) {
    const f32 scale = lens_flare_scale(index);
    return {0.5f + (uv.x - 0.5f) * scale, 0.5f + (uv.y - 0.5f) * scale};
}

asset::Image make_lens_dirt(u32 size, u32 seed) {
    size = std::max(size, 4u);
    asset::Image image = blank_image("Lens Dirt", size, size);
    struct Spot {
        Vec2 center;
        Vec2 axis;
        f32 radius;
        f32 stretch;
        f32 strength;
    };
    std::vector<Spot> spots;
    for (u32 i = 0; i < 48; ++i) {
        const f32 angle = random01(seed, i * 7u + 3u) * 3.14159265f;
        const bool streak = i % 6 == 0;
        spots.push_back({.center = {random01(seed, i * 7u) * 2.0f - 1.0f,
                                    random01(seed, i * 7u + 1u) * 2.0f - 1.0f},
                         .axis = {std::cos(angle), std::sin(angle)},
                         .radius = 0.02f + 0.1f * random01(seed, i * 7u + 2u),
                         .stretch = streak ? 6.0f : 1.0f + random01(seed, i * 7u + 4u) * 0.5f,
                         .strength = 0.2f + 0.8f * random01(seed, i * 7u + 5u)});
    }
    for (u32 y = 0; y < size; ++y) {
        for (u32 x = 0; x < size; ++x) {
            const Vec2 p = tile_point(x, y, size);
            f32 value = 0.04f * fbm(p.x * 4.0f, p.y * 4.0f, seed + 900u);
            for (const Spot& spot : spots) {
                const Vec2 d{p.x - spot.center.x, p.y - spot.center.y};
                const f32 along = d.x * spot.axis.x + d.y * spot.axis.y;
                const f32 across = -d.x * spot.axis.y + d.y * spot.axis.x;
                const f32 q =
                    std::sqrt(along * along / (spot.stretch * spot.stretch) + across * across) /
                    spot.radius;
                value += spot.strength * smoothstep(1.0f, 0.3f, q);
            }
            const f32 v = saturate(value);
            put(image, x, y, Vec3{v, v * 0.97f, v * 0.92f}, 1.0f, false);
        }
    }
    return image;
}

bool is_effect_pass(std::string_view name) {
    return name == particle_simulate_pass_name || name == particle_draw_pass_name ||
           name == depth_of_field_pass_name || name == motion_blur_pass_name ||
           name == lens_flare_pass_name;
}

} // namespace ngine::render
