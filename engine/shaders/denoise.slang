// Denoiser für Verdeckung und indirektes Licht (R6.7, ADR 0062, nach SVGF). Drei Schritte in der
// Auflösung der Szene, vor TAA und Hochskalieren:
//
// 1. motion_main: je Kachel von 8 × 8 Pixeln die größte eigene Bewegung (Bewegungsvektor minus
//    das, was die Kamera allein bewirkt) in Pixeln. Wo sich in der Nähe etwas bewegt, verliert der
//    Verlauf schnell seinen Wert (TD-90: Beine ziehen sonst Abdrücke in der Verdeckung nach).
// 2. temporal_main: Verlauf je Pixel über die Bewegungsvektoren, bilinear aus vier Nachbarn, jeder
//    nur, wenn Abstand zur Kamera und Normale passen. Länge des Verlaufs je Pixel (höchstens
//    max_history Bilder); in bewegten Kacheln höchstens vier Bilder und auf Mittel ± Streuung der
//    3 × 3 Nachbarn dieses Bilds begrenzt. Dazu Momente für die Varianz. Schreibt Signal (rg) und
//    Varianz (ba) sowie Abstand und Normale je Pixel für den Filter.
// 3. filter_main: Filter im Bild nach À-trous (5 × 5 Gewichte, Abstand 1, 2, 4, 8 Pixel je Stufe)
//    mit Kanten aus Ebene, Normale und Varianz, die weiten Stufen nur, wo der Verlauf kurz ist
//    (neu sichtbar oder bewegt). Die letzte Stufe trägt das Ergebnis auf: Die
//    Verdeckung dunkelt wie in R6.6 den Anteil des Umgebungslichts (Alpha des HDR-Ziels), das
//    indirekte Licht ersetzt sie durch Multiplikation mit gefiltert / roh (die Leuchtdichte der
//    Bestrahlung, die der Vorwärts-Pass in Bewegung.z ablegt; TD-89).
//
// Signale: r Verdeckung (1 frei), g Leuchtdichte der Bestrahlung (Bewegung.z, nur wo Bewegung.w
// 1 ist, sonst 0).

#include "scene.slang"

// Wie render::detail::DenoisePush (96 Bytes).
struct DenoisePush
{
    Frame* frame;
    // Bindlose Indizes (Sampled): Tiefe, Bewegung, rohe Verdeckung (r, ohne Verdeckung ungültig),
    // Verlauf A und B des letzten Bilds (in filter_main Verlauf A dieses Bilds für die Länge),
    // Kacheln der Bewegung, Signal (filter_main), HDR (letzte Stufe), Geometrie dieses Bilds
    // (Abstand, Normale)
    uint depth;
    uint motion;
    uint occlusion;
    uint history_a;
    uint history_b;
    uint tiles;
    uint source;
    uint hdr;
    uint geometry;
    // Ziele (Storage): Signal bzw. HDR, Verlauf A und B dieses Bilds, Kacheln
    uint target;
    uint target_a;
    uint target_b;
    uint2 size;
    // Bit 0: Verlauf gilt, Bit 1: Verdeckung da, Bit 2: indirektes Licht da, Bit 3: letzte Stufe
    // (auftragen)
    uint flags;
    // Abstand der Nachbarn in Pixeln (filter_main)
    uint step;
    // Längster Verlauf in Bildern, Stärke der Verdeckung
    float max_history;
    float strength;
    uint2 tile_size;
    uint reserved;
};

static const uint denoise_valid = 1;
static const uint denoise_occlusion = 2;
static const uint denoise_indirect = 4;
static const uint denoise_apply = 8;
// Kachel der Bewegung in Pixeln; ab dieser eigenen Bewegung (Pixel je Bild) gilt eine Kachel als
// bewegt.
static const uint denoise_tile = 8;
static const float denoise_moving = 0.2;
// Reichweite des Filters nach der Länge des Verlaufs (wie ReBLUR): Eine Stufe mit Abstand step
// läuft nur, solange step · Bilder im Verlauf höchstens so viel sind. Ein langer Verlauf hat schon
// viele Bilder gemittelt und braucht nur die kleinste Stufe, sonst verwischt er Ecken; neu
// Sichtbares und Bewegtes bekommt alle Stufen.
static const float denoise_reach = 8.0;

[[vk::push_constant]]
ConstantBuffer<DenoisePush> push;

float4 dn_load(uint index, int2 pixel)
{
    let clamped = clamp(pixel, int2(0), int2(push.size) - 1);
    return bindless_textures[NonUniformResourceIndex(index)].Load(int3(clamped, 0));
}

// Punkt relativ zur Kamera aus Texturkoordinate und Tiefe (wie occlusion.slang).
float3 dn_world(float2 uv, float depth)
{
    let frame = push.frame;
    let ndc = float4(uv.x * 2.0 - 1.0 - frame.jitter.x, 1.0 - uv.y * 2.0 - frame.jitter.y, depth,
                     1.0);
    let inv = frame.inverse_view_projection;
    let p = float4(dot(inv[0], ndc), dot(inv[1], ndc), dot(inv[2], ndc), dot(inv[3], ndc));
    return p.xyz / p.w;
}

// Richtung von der Kamera durch uv (Länge 1).
float3 dn_ray(float2 uv)
{
    return normalize(dn_world(uv, 1.0));
}

// Lage im letzten Bild, wenn sich nur die Kamera bewegt hätte (wie taa.slang).
float2 dn_camera_previous(float2 uv, float depth)
{
    let frame = push.frame;
    let p = dn_world(uv, depth) + frame.previous_offset.xyz;
    let vp = frame.previous_view_projection;
    let clip = float4(dot(vp[0], float4(p, 1.0)), dot(vp[1], float4(p, 1.0)),
                      dot(vp[2], float4(p, 1.0)), dot(vp[3], float4(p, 1.0)));
    if (abs(clip.w) < 1e-8)
    {
        return uv;
    }
    let ndc = clip.xy / clip.w;
    return float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
}

// Lage des Punkts an uv im letzten Bild ohne Jitter. Die Bewegungsvektoren beziehen sich auf Lagen
// ohne Jitter (motion_of() in driven.slang), der Punkt eines Pixels liegt aber um den Jitter dieses
// Bilds versetzt; ohne diese Korrektur sähe jedes Pixel eine Bewegung von bis zu einem halben
// Pixel.
float2 dn_previous_unjittered(float2 uv, float2 motion)
{
    let jitter = push.frame.jitter;
    return uv - motion - float2(jitter.x, -jitter.y) * 0.5;
}

// Punkt relativ zur Kamera am Pixel q (am Rand geklemmt).
float3 dn_point(int2 q)
{
    let clamped = clamp(q, int2(0), int2(push.size) - 1);
    let uv = (float2(clamped) + 0.5) / float2(push.size);
    return dn_world(uv, dn_load(push.depth, clamped).r);
}

float dn_manhattan(float3 v)
{
    return abs(v.x) + abs(v.y) + abs(v.z);
}

// Normale aus der Tiefe: je Achse der Nachbar mit dem kleineren Sprung (wie occlusion.slang).
float3 dn_normal(int2 pixel, float3 center)
{
    let left = dn_point(pixel + int2(-1, 0));
    let right = dn_point(pixel + int2(1, 0));
    let up = dn_point(pixel + int2(0, -1));
    let down = dn_point(pixel + int2(0, 1));
    let dx = dn_manhattan(right - center) < dn_manhattan(center - left) ? right - center
                                                                       : center - left;
    let dy = dn_manhattan(down - center) < dn_manhattan(center - up) ? down - center
                                                                    : center - up;
    var n = cross(dy, dx);
    if (dot(n, n) < 1e-20)
    {
        return normalize(-center);
    }
    n = normalize(n);
    return dot(n, center) > 0.0 ? -n : n;
}

float2 dn_sign(float2 v)
{
    return float2(v.x >= 0.0 ? 1.0 : -1.0, v.y >= 0.0 ? 1.0 : -1.0);
}

float2 dn_encode(float3 n)
{
    let p = n.xy / (abs(n.x) + abs(n.y) + abs(n.z));
    return n.z >= 0.0 ? p : (1.0 - abs(p.yx)) * dn_sign(p);
}

float3 dn_decode(float2 p)
{
    var n = float3(p.x, p.y, 1.0 - abs(p.x) - abs(p.y));
    if (n.z < 0.0)
    {
        n.xy = (1.0 - abs(n.yx)) * dn_sign(n.xy);
    }
    return normalize(n);
}

// Rohe Signale dieses Bilds an einem Pixel: Verdeckung und Leuchtdichte der Bestrahlung.
float2 dn_signal(int2 pixel)
{
    let ao = (push.flags & denoise_occlusion) != 0 ? dn_load(push.occlusion, pixel).r : 1.0;
    var irradiance = 0.0;
    if ((push.flags & denoise_indirect) != 0)
    {
        let m = dn_load(push.motion, pixel);
        irradiance = m.w > 0.5 ? max(m.z, 0.0) : 0.0;
    }
    return float2(ao, irradiance);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void motion_main(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= push.tile_size))
    {
        return;
    }
    // 4 × 4 Proben je Kachel reichen: Bewegte Dinge sind größer als zwei Pixel.
    var largest = 0.0;
    let size = float2(push.size);
    for (uint y = 0; y < 4; ++y)
    {
        for (uint x = 0; x < 4; ++x)
        {
            let pixel = int2(id.xy * denoise_tile + uint2(x, y) * 2 + 1);
            if (any(pixel >= int2(push.size)))
            {
                continue;
            }
            let depth = dn_load(push.depth, pixel).r;
            if (depth <= 0.0)
            {
                continue;
            }
            let uv = (float2(pixel) + 0.5) / size;
            let previous = dn_previous_unjittered(uv, dn_load(push.motion, pixel).xy);
            let camera = dn_camera_previous(uv, depth);
            largest = max(largest, length((previous - camera) * size));
        }
    }
    storage_texture(push.target)[id.xy] = float4(largest, 0.0, 0.0, 1.0);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void temporal_main(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= push.size))
    {
        return;
    }
    let pixel = int2(id.xy);
    let frame = push.frame;
    let size = float2(push.size);
    let uv = (float2(id.xy) + 0.5) / size;
    let depth = dn_load(push.depth, pixel).r;
    if (depth <= 0.0)
    {
        // Himmel: frei, kein indirektes Licht, kein Verlauf.
        storage_texture(push.target)[id.xy] = float4(1.0, 0.0, 0.0, 0.0);
        storage_texture(push.target_a)[id.xy] = float4(1.0, 0.0, 0.0, 1.0);
        storage_texture(push.target_b)[id.xy] = float4(0.0, 0.0, 0.0, 0.0);
        return;
    }
    let p = dn_world(uv, depth);
    let n = dn_normal(pixel, p);
    let distance = length(p);
    let current = dn_signal(pixel);

    // Nachbarn dieses Bilds auf derselben Fläche: Mittel und Streuung (Begrenzung bewegter Pixel,
    // Varianz am Anfang des Verlaufs).
    var mean = current;
    var square = current * current;
    var count = 1.0;
    for (int y = -1; y <= 1; ++y)
    {
        for (int x = -1; x <= 1; ++x)
        {
            if (x == 0 && y == 0)
            {
                continue;
            }
            let q = pixel + int2(x, y);
            let qd = dn_load(push.depth, q).r;
            if (qd <= 0.0)
            {
                continue;
            }
            let qp = dn_point(q);
            if (abs(dot(qp - p, n)) > distance * 0.01 + 0.02)
            {
                continue;
            }
            let s = dn_signal(q);
            mean += s;
            square += s * s;
            count += 1.0;
        }
    }
    mean /= count;
    let spatial_variance = max(square / count - mean * mean, float2(0.0));

    // Bewegung in der Nähe: 3 × 3 Kacheln um die eigene.
    var moving = 0.0;
    let tile = int2(id.xy / denoise_tile);
    for (int ty = -1; ty <= 1; ++ty)
    {
        for (int tx = -1; tx <= 1; ++tx)
        {
            let t = clamp(tile + int2(tx, ty), int2(0), int2(push.tile_size) - 1);
            moving = max(moving, bindless_textures[NonUniformResourceIndex(push.tiles)]
                                     .Load(int3(t, 0))
                                     .r);
        }
    }
    let in_motion = saturate(moving / denoise_moving - 0.5);

    // Verlauf: bilinear aus den vier Pixeln um die Stelle im letzten Bild, jedes nur mit
    // passendem Abstand und passender Normale. Ohne TAA steht das Rauschen still (ray_options.y
    // 0), dann bringt der Verlauf nichts.
    var history = float2(0.0);
    var moments = float2(0.0);
    var length_before = 0.0;
    var total = 0.0;
    if ((push.flags & denoise_valid) != 0 && frame.ray_options.y != 0)
    {
        let motion = dn_load(push.motion, pixel).xy;
        let unjittered = dn_previous_unjittered(uv, motion);
        // Im Raster des letzten Bilds liegt der Punkt um dessen Jitter versetzt.
        let previous_uv = unjittered + float2(frame.jitter.z, -frame.jitter.w) * 0.5;
        // Eigene Bewegung des Pixels: Dann stimmt der Abstand aus der Bewegung der Kamera nicht,
        // die Grenze wird weiter.
        let own = length((unjittered - dn_camera_previous(uv, depth)) * size);
        let expected = length(p + frame.previous_offset.xyz);
        let tolerance = own > denoise_moving ? expected * 0.05 + 0.1 : expected * 0.01 + 0.02;
        let position = previous_uv * size - 0.5;
        let base = int2(floor(position));
        let f = position - float2(base);
        for (uint i = 0; i < 4; ++i)
        {
            let offset = int2(int(i & 1), int(i >> 1));
            let q = base + offset;
            if (any(q < int2(0)) || any(q >= int2(push.size)))
            {
                continue;
            }
            let b = bindless_textures[NonUniformResourceIndex(push.history_b)].Load(int3(q, 0));
            if (b.x <= 0.0 || abs(b.x - expected) > tolerance ||
                dot(dn_decode(b.yz), n) < 0.9)
            {
                continue;
            }
            let a = bindless_textures[NonUniformResourceIndex(push.history_a)].Load(int3(q, 0));
            let w = (offset.x == 1 ? f.x : 1.0 - f.x) * (offset.y == 1 ? f.y : 1.0 - f.y);
            history += a.xy * w;
            moments += float2(a.w, b.w) * w;
            length_before += a.z * w;
            total += w;
        }
    }

    var result = current;
    var second = current * current;
    var frames = 1.0;
    if (total > 1e-3)
    {
        history /= total;
        moments /= total;
        length_before /= total;
        // Bewegtes in der Nähe: kurzer Verlauf, begrenzt auf die Nachbarschaft dieses Bilds.
        let longest = lerp(max(push.max_history, 1.0), 4.0, in_motion);
        frames = min(length_before + 1.0, longest);
        if (in_motion > 0.0)
        {
            let deviation = sqrt(spatial_variance) + 0.05;
            history = clamp(history, mean - deviation, mean + deviation);
        }
        let alpha = 1.0 / frames;
        result = lerp(history, current, alpha);
        second = lerp(moments, current * current, alpha);
    }
    // Varianz: aus den Momenten, solange der Verlauf kurz ist aus den Nachbarn; für die Kanten
    // des Filters die Varianz des Mittels über den Verlauf (geteilt durch seine Länge).
    var variance = max(second - result * result, float2(0.0));
    if (frames < 4.0)
    {
        variance = max(variance, spatial_variance);
    }
    storage_texture(push.target)[id.xy] = float4(result, variance / frames);
    storage_texture(push.target_a)[id.xy] = float4(result, frames, second.x);
    storage_texture(push.target_b)[id.xy] = float4(distance, dn_encode(n), second.y);
}

// Gewichte von À-trous (B3-Spline) je Abstand 0, 1, 2.
static const float dn_kernel[3] = { 3.0 / 8.0, 1.0 / 4.0, 1.0 / 16.0 };

[shader("compute")]
[numthreads(8, 8, 1)]
void filter_main(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= push.size))
    {
        return;
    }
    let pixel = int2(id.xy);
    let size = float2(push.size);
    let center = dn_load(push.source, pixel);
    let geometry = dn_load(push.geometry, pixel);
    var signal = center.xy;
    let frames = max(dn_load(push.history_a, pixel).z, 1.0);
    if (push.step > 1u && float(push.step) * frames > denoise_reach)
    {
        // Verlauf lang genug: diese Stufe lässt das Pixel, wie es ist.
        if ((push.flags & denoise_apply) == 0)
        {
            storage_texture(push.target)[id.xy] = center;
            return;
        }
    }
    else if (geometry.x > 0.0)
    {
        let uv = (float2(id.xy) + 0.5) / size;
        let p = dn_ray(uv) * geometry.x;
        let n = dn_decode(geometry.yz);
        let step = int(max(push.step, 1u));
        // Grenzen der Kanten: Ebene relativ zum Abstand, Signal nach seiner Streuung.
        let plane = geometry.x * 0.01 * float(step) + 0.02;
        let deviation = 4.0 * sqrt(center.zw) + float2(1e-3, 1e-3 + center.y * 0.05);
        var sum = center.xy * (dn_kernel[0] * dn_kernel[0]);
        var weight = float2(dn_kernel[0] * dn_kernel[0]);
        var variance = center.zw * (dn_kernel[0] * dn_kernel[0] * dn_kernel[0] * dn_kernel[0]);
        for (int y = -2; y <= 2; ++y)
        {
            for (int x = -2; x <= 2; ++x)
            {
                if (x == 0 && y == 0)
                {
                    continue;
                }
                let q = pixel + int2(x, y) * step;
                if (any(q < int2(0)) || any(q >= int2(push.size)))
                {
                    continue;
                }
                let g = dn_load(push.geometry, q);
                if (g.x <= 0.0)
                {
                    continue;
                }
                let s = dn_load(push.source, q);
                let qp = dn_ray((float2(q) + 0.5) / size) * g.x;
                let w_plane = exp(-abs(dot(qp - p, n)) / plane);
                let w_normal = pow(saturate(dot(dn_decode(g.yz), n)), 32.0);
                let w_signal = exp(-abs(s.xy - center.xy) / deviation);
                let h = dn_kernel[abs(x)] * dn_kernel[abs(y)];
                let w = h * w_plane * w_normal * w_signal;
                sum += s.xy * w;
                weight += w;
                variance += s.zw * w * w;
            }
        }
        signal = sum / weight;
        let result_variance = variance / (weight * weight);
        if ((push.flags & denoise_apply) == 0)
        {
            storage_texture(push.target)[id.xy] = float4(signal, result_variance);
            return;
        }
    }
    else if ((push.flags & denoise_apply) == 0)
    {
        storage_texture(push.target)[id.xy] = center;
        return;
    }

    // Letzte Stufe: auf den Anteil des Umgebungslichts auftragen (wie occlusion.slang).
    let frame = push.frame;
    let color = bindless_textures[NonUniformResourceIndex(push.hdr)][id.xy];
    var ao = 1.0;
    var ratio = 1.0;
    if (geometry.x > 0.0)
    {
        ao = (push.flags & denoise_occlusion) != 0 ? pow(saturate(signal.x), max(push.strength, 0.0))
                                                   : 1.0;
        if ((push.flags & denoise_indirect) != 0)
        {
            let m = dn_load(push.motion, pixel);
            if (m.w > 0.5)
            {
                // Gefilterte durch rohe Leuchtdichte, begrenzt gegen Ausreißer dunkler Pixel.
                ratio = clamp((signal.y + 1e-4) / (max(m.z, 0.0) + 1e-4), 0.1, 4.0);
            }
        }
    }
    var result = color.rgb * (1.0 - color.a * (1.0 - ao * ratio));
    if ((frame.ray_options.x & frame_show_occlusion) != 0)
    {
        result = float3(ao);
    }
    storage_texture(push.target)[id.xy] = float4(result, 1.0);
}
