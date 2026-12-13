// Verdeckung des Umgebungslichts (R6.6, REND-12, ADR 0061). ao_main rechnet je Pixel, wie viel
// Umgebungslicht ankommt (1 frei, 0 verdeckt): ohne Raytracing im Bildraum aus der Tiefe (SSAO),
// in occlusion_rt.slang mit kurzen Strahlen (RTAO). apply_main glättet das über 5 × 5 Pixel
// gleicher Tiefe, mischt es mit dem Verlauf der letzten Bilder (über die Bewegungsvektoren, nur
// wo der Abstand zur Kamera passt; TD-85) und dunkelt nur den Anteil des Umgebungslichts ab, den
// der Vorwärts-Pass im Alpha des HDR-Ziels hinterlegt hat (frame_ambient_alpha).

#include "scene.slang"

// Wie render::detail::OcclusionPush (64 Bytes).
struct OcclusionPush
{
    Frame* frame;
    // Bindlose Indizes: Tiefe, Quelle (apply_main: HDR), rohe Verdeckung (r) mit Tiefe entlang
    // der Blickrichtung (g), Ziel (Storage)
    uint depth;
    uint source;
    uint occlusion;
    uint target;
    uint2 size;
    // Weite in Metern, Stärke, Proben (SSAO) bzw. Strahlen (RTAO) je Pixel
    float radius;
    float strength;
    uint samples;
    // Verlauf (apply_main): Bewegungsvektoren, letzter Verlauf, neuer Verlauf (Storage);
    // history_flags Bit 0: der letzte gilt, Bit 1: neuen schreiben
    uint motion;
    uint history;
    uint history_target;
    uint history_flags;
    uint reserved;
};

// Anteil des neuen Bilds im Verlauf der Verdeckung.
static const float ao_history_weight = 0.15;

[[vk::push_constant]]
ConstantBuffer<OcclusionPush> push;

#ifdef NGINE_RAY_QUERY
#include "rt.slang"
#endif

static const float ao_pi = 3.14159265359;

// Tiefe am Pixel unter uv (ohne Filter).
float ao_depth(float2 uv)
{
    let pixel = clamp(int2(uv * float2(push.size)), int2(0), int2(push.size) - 1);
    return bindless_textures[NonUniformResourceIndex(push.depth)].Load(int3(pixel, 0)).r;
}

// Punkt relativ zur Kamera aus Texturkoordinate und Tiefe (wie taa.slang; die Tiefe ist mit
// Jitter gezeichnet, die Umkehrung ohne).
float3 ao_world(float2 uv, float depth)
{
    let frame = push.frame;
    let ndc = float4(uv.x * 2.0 - 1.0 - frame.jitter.x, 1.0 - uv.y * 2.0 - frame.jitter.y, depth,
                     1.0);
    let inv = frame.inverse_view_projection;
    let p = float4(dot(inv[0], ndc), dot(inv[1], ndc), dot(inv[2], ndc), dot(inv[3], ndc));
    return p.xyz / p.w;
}

// Zwei Zufallszahlen je Pixel, Probe und Bild (Interleaved Gradient Noise).
float2 ao_noise(float2 pixel, uint index)
{
    let f = float((push.frame.ray_options.y + index * 7u) & 1023u);
    let a = frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))) + f * 0.61803399);
    let b = frac(52.9829189 * frac(dot(pixel.yx + 17.0, float2(0.06711056, 0.00583715))) +
                 f * 0.75487767);
    return float2(a, b);
}

float3 ao_cosine_direction(float3 n, float2 u)
{
    let s = n.z >= 0.0 ? 1.0 : -1.0;
    let a = -1.0 / (s + n.z);
    let c = n.x * n.y * a;
    let t = float3(1.0 + s * n.x * n.x * a, s * c, -s * n.x);
    let b = float3(c, s + n.y * n.y * a, -n.y);
    let r = sqrt(u.x);
    let phi = 2.0 * ao_pi * u.y;
    return normalize(t * (r * cos(phi)) + b * (r * sin(phi)) + n * sqrt(max(1.0 - u.x, 0.0)));
}

// Normale aus der Tiefe: je Achse der Nachbar mit dem kleineren Sprung, damit Kanten nicht
// verschmieren; zur Kamera hin.
float3 ao_normal(float2 uv, float3 center, float2 texel)
{
    let left = ao_world(uv - float2(texel.x, 0.0), ao_depth(uv - float2(texel.x, 0.0)));
    let right = ao_world(uv + float2(texel.x, 0.0), ao_depth(uv + float2(texel.x, 0.0)));
    let up = ao_world(uv - float2(0.0, texel.y), ao_depth(uv - float2(0.0, texel.y)));
    let down = ao_world(uv + float2(0.0, texel.y), ao_depth(uv + float2(0.0, texel.y)));
    let dx = abs(right.z - center.z) + abs(right.x - center.x) + abs(right.y - center.y) <
                     abs(center.z - left.z) + abs(center.x - left.x) + abs(center.y - left.y)
                 ? right - center
                 : center - left;
    let dy = abs(down.z - center.z) + abs(down.x - center.x) + abs(down.y - center.y) <
                     abs(center.z - up.z) + abs(center.x - up.x) + abs(center.y - up.y)
                 ? down - center
                 : center - up;
    var n = cross(dy, dx);
    if (dot(n, n) < 1e-20)
    {
        return normalize(-center);
    }
    n = normalize(n);
    return dot(n, center) > 0.0 ? -n : n;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void ao_main(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= push.size))
    {
        return;
    }
    let target = storage_texture(push.target);
    let texel = 1.0 / float2(push.size);
    let uv = (float2(id.xy) + 0.5) * texel;
    let depth = ao_depth(uv);
    // Himmel (umgekehrte Tiefe: 0 unendlich fern) ist frei.
    if (depth <= 0.0)
    {
        target[id.xy] = float4(1.0, 0.0, 0.0, 1.0);
        return;
    }
    let frame = push.frame;
    let p = ao_world(uv, depth);
    let n = ao_normal(uv, p, texel);
    let distance = length(p);
    let samples = max(push.samples, 1u);
    var free = 0.0;
#ifdef NGINE_RAY_QUERY
    // Kurze Strahlen über der Halbkugel: Was in radius Metern liegt, verdeckt.
    let origin = p + n * (0.02 + distance * 0.001);
    for (uint i = 0; i < samples; ++i)
    {
        let direction = ao_cosine_direction(n, ao_noise(float2(id.xy), i));
        free += trace_visibility(frame, origin, direction, 0.0, push.radius,
                                 ray_mask_shadow | ray_mask_light);
    }
    var ao = free / float(samples);
#else
    // Proben in der Halbkugel bis radius Meter, gegen die Tiefe geprüft; näher an der Mitte
    // dichter.
    let forward = frame.camera_forward.xyz;
    let own_depth = dot(p, forward);
    var occluded = 0.0;
    for (uint i = 0; i < samples; ++i)
    {
        let u = ao_noise(float2(id.xy), i);
        let scale = lerp(0.1, 1.0, frac(u.x * 7.31 + u.y * 3.17));
        let s = p + ao_cosine_direction(n, u) * (push.radius * scale * scale) + n * 0.02;
        let vp = frame.view_projection;
        let clip = float4(dot(vp[0], float4(s, 1.0)), dot(vp[1], float4(s, 1.0)),
                          dot(vp[2], float4(s, 1.0)), dot(vp[3], float4(s, 1.0)));
        if (clip.w <= 1e-6)
        {
            continue;
        }
        let sample_uv = float2(clip.x / clip.w * 0.5 + 0.5, 0.5 - clip.y / clip.w * 0.5);
        if (any(sample_uv < 0.0) || any(sample_uv > 1.0))
        {
            continue;
        }
        let scene_depth = ao_depth(sample_uv);
        if (scene_depth <= 0.0)
        {
            continue;
        }
        let q = ao_world(sample_uv, scene_depth);
        let in_front = dot(s, forward) - dot(q, forward);
        if (in_front > 0.02)
        {
            // Nur Verdecker in der Nähe zählen (sonst dunkeln Kanten vor fernem Hintergrund).
            let range = saturate(push.radius / max(abs(own_depth - dot(q, forward)), 1e-4));
            occluded += range * range;
        }
    }
    var ao = 1.0 - occluded / float(samples);
#endif
    target[id.xy] = float4(saturate(ao), dot(p, frame.camera_forward.xyz), 0.0, 1.0);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void apply_main(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= push.size))
    {
        return;
    }
    let frame = push.frame;
    let texel = 1.0 / float2(push.size);
    let uv = (float2(id.xy) + 0.5) * texel;
    let color = bindless_textures[NonUniformResourceIndex(push.source)][id.xy];
    let depth = ao_depth(uv);
    var ao = 1.0;
    if (depth > 0.0)
    {
        // 5 × 5 Pixel, gewichtet nach gleicher Tiefe (entlang der Blickrichtung, aus ao_main).
        let occlusion = bindless_textures[NonUniformResourceIndex(push.occlusion)];
        let own = occlusion[id.xy].g;
        let tolerance = max(own * 0.05, 0.05);
        var sum = 0.0;
        var total = 0.0;
        for (int y = -2; y <= 2; ++y)
        {
            for (int x = -2; x <= 2; ++x)
            {
                let pixel = clamp(int2(id.xy) + int2(x, y), int2(0), int2(push.size) - 1);
                let other = occlusion[pixel];
                // Himmel hat Tiefe 0 und zählt nicht.
                let weight =
                    other.g > 0.0 ? saturate(1.0 - abs(other.g - own) / tolerance) : 0.0;
                sum += other.r * weight;
                total += weight;
            }
        }
        ao = total > 0.0 ? sum / total : 1.0;

        // Über Bilder: der Verlauf an der Stelle im letzten Bild, wenn der Abstand zur Kamera
        // dort passt (sonst war der Punkt verdeckt oder neu im Bild). Ohne TAA steht das
        // Rauschen still (ray_options.y 0), der Verlauf brächte nichts.
        let p = ao_world(uv, depth);
        if ((push.history_flags & 1u) != 0 && frame.ray_options.y != 0)
        {
            let motion =
                bindless_textures[NonUniformResourceIndex(push.motion)].Load(int3(id.xy, 0)).xy;
            let previous_uv = uv - motion;
            if (all(previous_uv >= 0.0) && all(previous_uv <= 1.0))
            {
                let previous_pixel =
                    clamp(int2(previous_uv * float2(push.size)), int2(0), int2(push.size) - 1);
                let before = bindless_textures[NonUniformResourceIndex(push.history)].Load(
                    int3(previous_pixel, 0));
                let previous_distance = length(p + frame.previous_offset.xyz);
                // Eng: Sonst übernehmen Pixel am Boden die Verdeckung der Beine, die dort im
                // letzten Bild standen, und eine laufende Figur zieht Schlieren.
                if (abs(before.g - previous_distance) < previous_distance * 0.01 + 0.02)
                {
                    ao = before.r + (ao - before.r) * ao_history_weight;
                }
            }
        }
        if ((push.history_flags & 2u) != 0)
        {
            storage_texture(push.history_target)[id.xy] = float4(ao, length(p), 0.0, 1.0);
        }
        ao = pow(saturate(ao), max(push.strength, 0.0));
    }
    else if ((push.history_flags & 2u) != 0)
    {
        storage_texture(push.history_target)[id.xy] = float4(1.0, 0.0, 0.0, 1.0);
    }
    var result = color.rgb * (1.0 - color.a * (1.0 - ao));
    if ((frame.ray_options.x & frame_show_occlusion) != 0)
    {
        result = float3(ao);
    }
    storage_texture(push.target)[id.xy] = float4(result, 1.0);
}
