// Temporale Kantenglättung (R6.2, REND-17): Jeder Frame zeichnet mit einem anderen Versatz unter
// einem Pixel (Jitter, Halton 2/3). Dieser Pass mischt das neue Bild mit dem geglätteten Bild der
// letzten Frames (Verlauf), das er über die Bewegungsvektoren an die richtige Stelle holt. Damit
// keine Schlieren entstehen, wird der Verlauf auf die Farben der 3 × 3 Nachbarn dieses Frames
// begrenzt (Varianz in YCoCg). Der Himmel hat keine Bewegung im Ziel; seine Lage im letzten Frame
// folgt aus den Matrizen beider Frames.
//
// Hochskalieren (R6.7, TAAU): Ist das Bild der Szene kleiner als das Ziel (input_size < size),
// rechnet der Pass je Pixel des Ziels aus den 3 × 3 nächsten Pixeln der Szene, gewichtet nach dem
// Abstand ihrer Mitte (mit Jitter) zur Mitte des Ziel-Pixels. Wie stark das neue Bild zählt, hängt
// davon ab, wie nah die nächste Probe liegt; über die Folge des Jitters füllt sich jedes Pixel des
// Ziels.

#include "scene.slang"

// Wie render::detail::TaaPush (64 Bytes).
struct TaaPush
{
    Frame* frame;
    // Bindlose Indizes: Farbe, Tiefe und Bewegung dieses Frames, Verlauf, Ziel (Storage), Sampler
    uint color;
    uint depth;
    uint motion;
    uint history;
    uint target;
    uint sampler;
    uint2 size;
    // x: Verlauf gültig, y: Anteil des neuen Bilds (z. B. 0.1)
    uint valid;
    float current_weight;
    // Größe der Szene (Farbe, Tiefe, Bewegung); size ist die Größe des Ziels und des Verlaufs
    uint2 input_size;
    uint2 reserved;
};

[[vk::push_constant]]
ConstantBuffer<TaaPush> push;

float3 rgb_to_ycocg(float3 c)
{
    return float3(0.25 * c.r + 0.5 * c.g + 0.25 * c.b, 0.5 * c.r - 0.5 * c.b,
                  -0.25 * c.r + 0.5 * c.g - 0.25 * c.b);
}

float3 ycocg_to_rgb(float3 c)
{
    return float3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z);
}

// Helle Ausreißer (Glanzpunkte) dämpfen, damit sie nicht flackern: gewichtet nach 1 / (1 + Luma).
float luma_weight(float3 ycocg)
{
    return 1.0 / (1.0 + ycocg.x);
}

float3 load_color(int2 texel)
{
    let clamped = clamp(texel, int2(0, 0), int2(push.input_size) - 1);
    let c = bindless_textures[NonUniformResourceIndex(push.color)].Load(int3(clamped, 0)).rgb;
    // Ein NaN oder Unendlich bliebe für immer im Verlauf und breitete sich aus.
    return select(isnan(c) || isinf(c), float3(0.0), c);
}

float load_depth(int2 texel)
{
    let clamped = clamp(texel, int2(0, 0), int2(push.input_size) - 1);
    return bindless_textures[NonUniformResourceIndex(push.depth)].Load(int3(clamped, 0)).x;
}

// Verlauf an uv mit Catmull-Rom statt bilinear (fünf bilineare Abtastungen, die Ecken fallen weg):
// Bilinear zeichnet das Bild bei jeder Bewegung ein wenig weicher, über viele Frames sichtbar.
float3 sample_history(float2 uv)
{
    let size = float2(push.size);
    let position = uv * size;
    let center = floor(position - 0.5) + 0.5;
    let f = position - center;
    let w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    let w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    let w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    let w3 = f * f * (-0.5 + 0.5 * f);
    let w12 = w1 + w2;
    let uv0 = (center - 1.0) / size;
    let uv3 = (center + 2.0) / size;
    let uv12 = (center + w2 / w12) / size;
    let a = w12.x * w0.y;
    let b = w0.x * w12.y;
    let c = w12.x * w12.y;
    let d = w3.x * w12.y;
    let e = w12.x * w3.y;
    let sum = sample_texture_level(push.history, push.sampler, float2(uv12.x, uv0.y)).rgb * a +
              sample_texture_level(push.history, push.sampler, float2(uv0.x, uv12.y)).rgb * b +
              sample_texture_level(push.history, push.sampler, uv12).rgb * c +
              sample_texture_level(push.history, push.sampler, float2(uv3.x, uv12.y)).rgb * d +
              sample_texture_level(push.history, push.sampler, float2(uv12.x, uv3.y)).rgb * e;
    return max(sum / (a + b + c + d + e), 0.0);
}

// Lage eines Pixels im letzten Frame aus den Matrizen (Himmel und alles ohne eigene Bewegung).
// jitter: Versatz der Stelle uv in NDC (ein Pixel der gezeichneten Szene hat den Jitter des
// Frames, ein Pixel des Ziels beim Hochskalieren keinen).
float2 reproject(float2 uv, float depth, float2 jitter)
{
    let ndc = float4(uv.x * 2.0 - 1.0 - jitter.x, 1.0 - uv.y * 2.0 - jitter.y, depth, 1.0);
    let inv = push.frame.inverse_view_projection;
    let p = float4(dot(inv[0], ndc), dot(inv[1], ndc), dot(inv[2], ndc), dot(inv[3], ndc));
    // Tiefe 0 liegt unendlich fern: p.w ist dann 0 und nur die Richtung zählt.
    let world = float4(p.xyz + push.frame.previous_offset.xyz * p.w, p.w);
    let vp = push.frame.previous_view_projection;
    let clip = float4(dot(vp[0], world), dot(vp[1], world), dot(vp[2], world), dot(vp[3], world));
    if (abs(clip.w) < 1e-8)
    {
        return uv;
    }
    let previous = clip.xy / clip.w;
    return float2(previous.x * 0.5 + 0.5, 0.5 - previous.y * 0.5);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void compute_main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= push.size.x || id.y >= push.size.y)
    {
        return;
    }
    let upscale = any(push.input_size != push.size);
    let uv = (float2(id.xy) + 0.5) / float2(push.size);

    // Neues Bild an diesem Pixel und Nachbarn: Mittel und Streuung für die Begrenzung, das nächste
    // Pixel (größte umgekehrte Tiefe) für die Bewegung, damit Kanten bewegter Dinge ihre eigene
    // Bewegung bekommen. Ohne Hochskalieren ist das Pixel der Szene das des Ziels.
    var current = float3(0.0);
    var confidence = 1.0;
    var mean = float3(0.0);
    var square = float3(0.0);
    int2 texel;
    if (upscale)
    {
        // Lage im Bild der Szene in Pixeln; Pixel t der Szene zeigt die Stelle t + 0,5 + shift.
        let input = float2(push.input_size);
        let shift = float2(-push.frame.jitter.x, push.frame.jitter.y) * 0.5 * input;
        let position = uv * input;
        texel = int2(floor(position - shift));
        var sum = float3(0.0);
        var total = 0.0;
        confidence = 0.0;
        for (int y = -1; y <= 1; ++y)
        {
            for (int x = -1; x <= 1; ++x)
            {
                let t = texel + int2(x, y);
                let c = load_color(t);
                let d = position - (float2(t) + 0.5 + shift);
                // Gauß mit etwa 0,5 Pixeln der Szene.
                let w = exp(-2.0 * dot(d, d));
                sum += c * w;
                total += w;
                confidence = max(confidence, w);
                let ycocg = rgb_to_ycocg(c);
                mean += ycocg;
                square += ycocg * ycocg;
            }
        }
        current = sum / max(total, 1e-6);
    }
    else
    {
        texel = int2(id.xy);
        current = load_color(texel);
        for (int y = -1; y <= 1; ++y)
        {
            for (int x = -1; x <= 1; ++x)
            {
                let c = rgb_to_ycocg(load_color(texel + int2(x, y)));
                mean += c;
                square += c * c;
            }
        }
    }
    let current_ycocg = rgb_to_ycocg(current);
    if (push.valid == 0)
    {
        storage_texture(push.target)[id.xy] = float4(current, 1.0);
        return;
    }

    var nearest = load_depth(texel);
    var nearest_texel = texel;
    for (int y = -1; y <= 1; ++y)
    {
        for (int x = -1; x <= 1; ++x)
        {
            let t = texel + int2(x, y);
            let d = load_depth(t);
            if (d > nearest)
            {
                nearest = d;
                nearest_texel = t;
            }
        }
    }
    mean /= 9.0;
    let deviation = sqrt(max(square / 9.0 - mean * mean, 0.0));
    let low = mean - 1.25 * deviation;
    let high = mean + 1.25 * deviation;

    float2 previous_uv;
    if (nearest <= 0.0)
    {
        previous_uv = reproject(uv, 0.0, upscale ? float2(0.0) : push.frame.jitter.xy);
    }
    else
    {
        let clamped = clamp(nearest_texel, int2(0, 0), int2(push.input_size) - 1);
        let motion =
            bindless_textures[NonUniformResourceIndex(push.motion)].Load(int3(clamped, 0)).xy;
        previous_uv = uv - motion;
    }
    if (any(previous_uv < 0.0) || any(previous_uv > 1.0))
    {
        storage_texture(push.target)[id.xy] = float4(current, 1.0);
        return;
    }

    var history_ycocg = rgb_to_ycocg(sample_history(previous_uv));
    // Auf den Quader der Nachbarn zurück zur Mitte schneiden statt nur zu klemmen: weniger
    // Farbstiche.
    let center = 0.5 * (high + low);
    let extent = max(0.5 * (high - low), float3(1e-5));
    let offset = history_ycocg - center;
    let units = abs(offset / extent);
    let largest = max(units.x, max(units.y, units.z));
    if (largest > 1.0)
    {
        history_ycocg = center + offset / largest;
    }

    // Beim Hochskalieren zählt das neue Bild nach der Nähe der nächsten Probe.
    let weight = push.current_weight * (upscale ? clamp(confidence, 0.1, 1.0) : 1.0);
    let current_w = weight * luma_weight(current_ycocg);
    let history_w = (1.0 - weight) * luma_weight(history_ycocg);
    let result = (current_ycocg * current_w + history_ycocg * history_w) / (current_w + history_w);
    storage_texture(push.target)[id.xy] = float4(max(ycocg_to_rgb(result), 0.0), 1.0);
}
