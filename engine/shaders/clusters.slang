// Lichter in Zellen des Sichtstumpfs (R6.3, TD-24, ADR 0058): Ein Thread je Zelle des
// Froxel-Gitters prüft alle Lichter der Liste und schreibt eine Bitmaske der Lichter, die die Zelle
// erreichen. Dieselbe Rechnung wie render::cluster_bounds() und light_touches().

#include "scene.slang"

// Wie render::detail::ClusterPush (112 Bytes).
struct ClusterPush
{
    Frame* frame;
    uint* masks;
    // Achsen der Kamera (kamerarelativ): rechts, oben, vorn
    float4 right;
    float4 up;
    float4 forward;
    // x: tan der halben Breite, y: tan der halben Höhe, z: nahe Grenze, w: ln(far / near)
    float4 params;
    // xyz: Zellen, w: Zahl der Lichter
    uint4 grid;
    // x: Zahl der Decals (R6.8), deren Bitmasken hinter denen der Lichter stehen
    uint4 decals;
};

[[vk::push_constant]]
ConstantBuffer<ClusterPush> push;

static const float far_away = 1.0e9;

float slice_depth(uint slice)
{
    if (slice == 0)
    {
        return 0.0;
    }
    if (slice >= push.grid.z)
    {
        return far_away;
    }
    return push.params.z * exp(push.params.w * float(slice) / float(push.grid.z));
}

bool touches(Light light, float3 low, float3 high)
{
    let type = uint(light.color_type.w + 0.5);
    let range = light.position_range.w;
    if (type == 0 || range <= 0.0)
    {
        return true;
    }
    let p = light.position_range.xyz;
    let position = float3(dot(p, push.right.xyz), dot(p, push.up.xyz), dot(p, push.forward.xyz));
    let offset = clamp(position, low, high) - position;
    if (dot(offset, offset) > range * range)
    {
        return false;
    }
    if (type != 2)
    {
        return true;
    }
    // Kegel gegen die Hüllkugel der Zelle (Wronski 2016).
    let d = light.direction.xyz;
    let direction = float3(dot(d, push.right.xyz), dot(d, push.up.xyz), dot(d, push.forward.xyz));
    let cos_outer = light.spot.x > 0.0 ? clamp(-light.spot.y / light.spot.x, -1.0, 1.0) : 0.0;
    let sin_outer = sqrt(max(1.0 - cos_outer * cos_outer, 0.0));
    let center = (low + high) * 0.5;
    let radius = length(high - low) * 0.5;
    let v = center - position;
    let along = dot(v, direction);
    let across = sqrt(max(dot(v, v) - along * along, 0.0));
    let closest = cos_outer * across - along * sin_outer;
    return !(closest > radius || along > radius + range || along < -radius);
}

[shader("compute")]
[numthreads(64, 1, 1)]
void compute_main(uint3 id : SV_DispatchThreadID)
{
    let grid = push.grid;
    let count = grid.x * grid.y * grid.z;
    let cell = id.x;
    if (cell >= count)
    {
        return;
    }
    let x = cell % grid.x;
    let y = (cell / grid.x) % grid.y;
    let z = cell / (grid.x * grid.y);
    let d0 = slice_depth(z);
    let d1 = slice_depth(z + 1);
    let x0 = -1.0 + 2.0 * float(x) / float(grid.x);
    let x1 = -1.0 + 2.0 * float(x + 1) / float(grid.x);
    let y0 = 1.0 - 2.0 * float(y + 1) / float(grid.y);
    let y1 = 1.0 - 2.0 * float(y) / float(grid.y);
    let tan_x = push.params.x;
    let tan_y = push.params.y;
    let xs = float4(x0 * tan_x * d0, x1 * tan_x * d0, x0 * tan_x * d1, x1 * tan_x * d1);
    let ys = float4(y0 * tan_y * d0, y1 * tan_y * d0, y0 * tan_y * d1, y1 * tan_y * d1);
    let low = float3(min(min(xs.x, xs.y), min(xs.z, xs.w)), min(min(ys.x, ys.y), min(ys.z, ys.w)), d0);
    let high = float3(max(max(xs.x, xs.y), max(xs.z, xs.w)), max(max(ys.x, ys.y), max(ys.z, ys.w)), d1);

    uint words[cluster_words];
    for (uint w = 0; w < cluster_words; ++w)
    {
        words[w] = 0;
    }
    let lights = push.frame.lights;
    for (uint i = 0; i < grid.w; ++i)
    {
        if (touches(lights[i], low, high))
        {
            words[i / 32] |= 1u << (i % 32);
        }
    }
    for (uint w = 0; w < cluster_words; ++w)
    {
        push.masks[cell * cluster_words + w] = words[w];
    }

    // Decals (R6.8): Kugel um die Box gegen die Zelle, wie ein Punktlicht.
    if (push.decals.x == 0)
    {
        return;
    }
    uint decal_bits[decal_words];
    for (uint w = 0; w < decal_words; ++w)
    {
        decal_bits[w] = 0;
    }
    let decals = push.frame.decals;
    for (uint i = 0; i < push.decals.x; ++i)
    {
        let b = decals[i].bounds;
        let position = float3(dot(b.xyz, push.right.xyz), dot(b.xyz, push.up.xyz),
                              dot(b.xyz, push.forward.xyz));
        let offset = clamp(position, low, high) - position;
        if (dot(offset, offset) <= b.w * b.w)
        {
            decal_bits[i / 32] |= 1u << (i % 32);
        }
    }
    let base = count * cluster_words + cell * decal_words;
    for (uint w = 0; w < decal_words; ++w)
    {
        push.masks[base + w] = decal_bits[w];
    }
}
