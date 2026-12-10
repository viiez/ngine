module;

#include <algorithm>
#include <bit>
#include <cmath>
#include <string_view>
#include <vector>

module ngine.render;

import ngine.core;
import ngine.math;

namespace ngine::render {

f32 halton(u32 index, u32 base) {
    f32 result = 0.0f;
    f32 fraction = 1.0f;
    while (index > 0) {
        fraction /= static_cast<f32>(base);
        result += fraction * static_cast<f32>(index % base);
        index /= base;
    }
    return result;
}

math::Vec2 taa_jitter(u64 frame, u32 width, u32 height) {
    const auto index = static_cast<u32>(frame % jitter_phases) + 1;
    // Versatz in Pixeln (-0,5 bis 0,5), in NDC zwei Einheiten je Bildbreite.
    const f32 x = halton(index, 2) - 0.5f;
    const f32 y = halton(index, 3) - 0.5f;
    return {x * 2.0f / static_cast<f32>(std::max(width, 1u)),
            y * 2.0f / static_cast<f32>(std::max(height, 1u))};
}

f32 exposure_from_ev(f32 ev) {
    return std::exp2(ev);
}

bool grading_is_identity(const PostProcess& post) {
    return post.contrast == 1.0f && post.saturation == 1.0f && post.temperature == 0.0f &&
           post.tint == 0.0f && post.color_filter.x == 1.0f && post.color_filter.y == 1.0f &&
           post.color_filter.z == 1.0f;
}

math::Vec3 grade_color(math::Vec3 color, const PostProcess& post) {
    // Weißabgleich als einfacher Faktor je Kanal: wärmer heißt mehr Rot, weniger Blau; Tönung
    // zwischen Grün und Magenta.
    const math::Vec3 balance{1.0f + 0.2f * post.temperature + 0.1f * post.tint,
                             1.0f - 0.2f * post.tint,
                             1.0f - 0.2f * post.temperature + 0.1f * post.tint};
    math::Vec3 c{color.x * balance.x * post.color_filter.x,
                 color.y * balance.y * post.color_filter.y,
                 color.z * balance.z * post.color_filter.z};
    // Kontrast in Gamma 2.2 um die Mitte, damit Mittelgrau bleibt, wo es ist.
    const auto contrast = [&](f32 v) {
        const f32 g = std::pow(std::max(v, 0.0f), 1.0f / 2.2f);
        const f32 stretched = (g - 0.5f) * post.contrast + 0.5f;
        return std::pow(std::clamp(stretched, 0.0f, 1.0f), 2.2f);
    };
    c = {contrast(c.x), contrast(c.y), contrast(c.z)};
    const f32 luma = 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z;
    c = {luma + (c.x - luma) * post.saturation, luma + (c.y - luma) * post.saturation,
         luma + (c.z - luma) * post.saturation};
    return {std::clamp(c.x, 0.0f, 1.0f), std::clamp(c.y, 0.0f, 1.0f), std::clamp(c.z, 0.0f, 1.0f)};
}

u16 to_half(f32 value) {
    const u32 bits = std::bit_cast<u32>(value);
    const u32 sign = (bits >> 16) & 0x8000u;
    const i32 exponent = static_cast<i32>((bits >> 23) & 0xFFu) - 127 + 15;
    u32 mantissa = bits & 0x7FFFFFu;
    if (((bits >> 23) & 0xFFu) == 0xFFu) {
        // Unendlich oder keine Zahl.
        return static_cast<u16>(sign | 0x7C00u | (mantissa != 0 ? 0x200u : 0u));
    }
    if (exponent >= 31) {
        return static_cast<u16>(sign | 0x7C00u);
    }
    if (exponent <= 0) {
        if (exponent < -10) {
            return static_cast<u16>(sign);
        }
        // Subnormal: die verborgene Eins dazu, verschieben, runden.
        mantissa |= 0x800000u;
        const u32 shift = static_cast<u32>(14 - exponent);
        u32 half = mantissa >> shift;
        const u32 rest = mantissa & ((1u << shift) - 1u);
        const u32 halfway = 1u << (shift - 1u);
        if (rest > halfway || (rest == halfway && (half & 1u) != 0)) {
            ++half;
        }
        return static_cast<u16>(sign | half);
    }
    u32 half = (static_cast<u32>(exponent) << 10) | (mantissa >> 13);
    const u32 rest = mantissa & 0x1FFFu;
    if (rest > 0x1000u || (rest == 0x1000u && (half & 1u) != 0)) {
        // Rundet ggf. in den Exponenten über; bis Unendlich ist das richtig.
        ++half;
    }
    return static_cast<u16>(sign | half);
}

std::vector<u16> make_lut(const PostProcess& post) {
    std::vector<u16> pixels(usize{lut_size} * lut_size * lut_size * 4);
    const f32 step = 1.0f / static_cast<f32>(lut_size - 1);
    for (u32 b = 0; b < lut_size; ++b) {
        for (u32 g = 0; g < lut_size; ++g) {
            for (u32 r = 0; r < lut_size; ++r) {
                const math::Vec3 graded =
                    grade_color({static_cast<f32>(r) * step, static_cast<f32>(g) * step,
                                 static_cast<f32>(b) * step},
                                post);
                const usize x = usize{b} * lut_size + r;
                const usize i = (usize{g} * lut_size * lut_size + x) * 4;
                pixels[i] = to_half(graded.x);
                pixels[i + 1] = to_half(graded.y);
                pixels[i + 2] = to_half(graded.z);
                pixels[i + 3] = to_half(1.0f);
            }
        }
    }
    return pixels;
}

bool is_post_pass(std::string_view name) {
    return std::ranges::find(post_pass_names, name) != post_pass_names.end();
}

} // namespace ngine::render
