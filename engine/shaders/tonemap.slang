// Tone Mapping vom HDR-Ziel in den Backbuffer (REND-11, R1.3): Belichtung, dann Khronos PBR
// Neutral, das Farben bis zur Kompression unverändert lässt (wie der glTF-Viewer es anbietet).
// Das Vollbild-Dreieck kommt aus fullscreen.slang. Seit R6.2 vorher Nachschärfen nach der TAA,
// Bloom und Belichtung aus dem Puffer der automatischen Belichtung, danach Farbkorrektur über eine
// 3D-Tabelle (als Streifen von Schichten in einer 2D-Textur). Seit R6.8 (REND-24) dazu Kameraeffekte
// ohne eigenen Pass: chromatische Aberration, Linsenschmutz und Linsenreflexe (aus flare.slang) im
// HDR-Bild, Vignette und Filmkorn am Ende.

#include "bindless.slang"

// Wie render::detail::TonemapPush (96 Bytes).
struct PushConstants
{
    // Zustand der automatischen Belichtung (x: Faktor), gilt nur mit auto_exposure. Alle Zeiger
    // und Indizes sind gültig, auch wenn sie nicht gelten: lavapipe liest in kurzen Verzweigungen
    // beide Seiten.
    float4* exposure_state;
    // Bindlose Indizes: HDR-Bild, Bloom, Farbtabelle, Sampler
    uint hdr;
    uint bloom;
    uint lut;
    uint sampler;
    // Faktor auf das Bild (Kamera), Anteil des Bloom (0 ohne), Stärke des Nachschärfens
    float exposure;
    float bloom_intensity;
    float sharpen;
    // 1, wenn das Ziel kein sRGB-Format hat und der Shader selbst kodieren muss.
    uint encode_srgb;
    uint2 size;
    // Kantenlänge der Farbtabelle, 0 ohne
    uint lut_size;
    // 1, wenn exposure_state gilt
    uint auto_exposure;
    // 1: Bewegungsvektoren (Index motion) statt des Bilds zeigen
    uint show_motion;
    uint motion;
    // Kameraeffekte (R6.8): Linsenschmutz (Index der Textur), Stärke von Vignette, Filmkorn,
    // chromatischer Aberration und Linsenschmutz (0 aus), Nummer des Bilds (Korn), Linsenreflexe
    // (Index und Stärke, 0 aus)
    uint dirt;
    float vignette;
    float grain;
    float aberration;
    float lens_dirt;
    uint frame_index;
    uint flare;
    float lens_flare;
};

[[vk::push_constant]]
ConstantBuffer<PushConstants> push;

float3 pbr_neutral(float3 color)
{
    let start_compression = 0.8 - 0.04;
    let desaturation = 0.15;
    let x = min(color.r, min(color.g, color.b));
    let offset = x < 0.08 ? x - 6.25 * x * x : 0.04;
    color -= offset;
    let peak = max(color.r, max(color.g, color.b));
    if (peak < start_compression)
    {
        return color;
    }
    let d = 1.0 - start_compression;
    let new_peak = 1.0 - d * d / (peak + d - start_compression);
    color *= new_peak / peak;
    let g = 1.0 - 1.0 / (desaturation * (peak - new_peak) + 1.0);
    return lerp(color, float3(new_peak), g);
}

float3 linear_to_srgb(float3 c)
{
    return select(c <= 0.0031308, c * 12.92, 1.055 * pow(c, 1.0 / 2.4) - 0.055);
}

float3 load_hdr(int2 texel)
{
    let clamped = clamp(texel, int2(0, 0), int2(push.size) - 1);
    return bindless_textures[NonUniformResourceIndex(push.hdr)].Load(int3(clamped, 0)).rgb;
}

// Farbtabelle: Schicht b liegt ab x = b * n im Streifen; zwischen zwei Schichten linear.
float3 grade(float3 color)
{
    let n = float(push.lut_size);
    let scaled = saturate(color) * (n - 1.0);
    let slice = floor(scaled.b);
    let t = scaled.b - slice;
    let width = n * n;
    let uv0 = float2((slice * n + scaled.r + 0.5) / width, (scaled.g + 0.5) / n);
    let uv1 = uv0 + float2(n / width, 0.0);
    let a = sample_texture(push.lut, push.sampler, uv0).rgb;
    let b = sample_texture(push.lut, push.sampler, slice + 1.0 < n ? uv1 : uv0).rgb;
    return lerp(a, b, t);
}

// Zufallszahl in [0, 1) je Pixel und Bild (Filmkorn).
float grain_noise(uint2 pixel, uint frame)
{
    var x = pixel.x * 1973u + pixel.y * 9277u + frame * 26699u;
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return float(x >> 8) * (1.0 / 16777216.0);
}

[shader("fragment")]
float4 fragment_main(float4 position : SV_Position) : SV_Target
{
    let texel = int2(position.xy);
    if (push.show_motion != 0)
    {
        // Bewegung in Pixeln je Frame: 0,5 still, 0 bzw. 1 bei 16 Pixeln. Die Bewegung hat die
        // Größe der Szene (R6.7: beim Hochskalieren kleiner), daher über die Lage im Bild.
        let motion = sample_texture_level(push.motion, push.sampler,
                                          (position.xy) / float2(push.size)).xy;
        return float4(saturate(motion * float2(push.size) / 32.0 + 0.5), 0.5, 1.0);
    }
    var hdr = load_hdr(texel);
    if (push.sharpen > 0.0)
    {
        // Unscharfe Maske über die vier Nachbarn: gibt zurück, was die TAA weichgezeichnet hat.
        let around = (load_hdr(texel + int2(1, 0)) + load_hdr(texel - int2(1, 0)) +
                      load_hdr(texel + int2(0, 1)) + load_hdr(texel - int2(0, 1))) *
                     0.25;
        hdr = max(hdr + (hdr - around) * push.sharpen, 0.0);
    }
    let uv = (position.xy) / float2(push.size);
    let from_center = uv - 0.5;
    if (push.aberration > 0.0)
    {
        // Rot und Blau zum Rand hin gegeneinander verschoben, in der Mitte nichts.
        let shift = from_center * dot(from_center, from_center) * push.aberration * 0.05;
        hdr.r = sample_texture_level(push.hdr, push.sampler, uv - shift).r;
        hdr.b = sample_texture_level(push.hdr, push.sampler, uv + shift).b;
    }
    if (push.bloom_intensity > 0.0)
    {
        let bloom = sample_texture(push.bloom, push.sampler, uv).rgb;
        hdr = lerp(hdr, bloom, push.bloom_intensity);
        var dirt = float3(0.0, 0.0, 0.0);
        if (push.lens_dirt > 0.0)
        {
            // Helles Licht leuchtet auf den Flecken der Linse auf.
            dirt = sample_texture(push.dirt, push.sampler, uv).rgb;
            hdr += bloom * dirt * push.lens_dirt * 2.0;
        }
        if (push.lens_flare > 0.0)
        {
            // Linsenreflexe, auf den Flecken der Linse heller.
            let flare = sample_texture(push.flare, push.sampler, uv).rgb;
            hdr += flare * push.lens_flare * (1.0 + dirt * push.lens_dirt * 4.0);
        }
    }
    var exposure = push.exposure;
    if (push.auto_exposure != 0)
    {
        exposure *= push.exposure_state[0].x;
    }
    var color = saturate(pbr_neutral(max(hdr * exposure, 0.0)));
    if (push.lut_size != 0)
    {
        color = grade(color);
    }
    if (push.vignette > 0.0)
    {
        // 0 in der Mitte, 1 in den Ecken (mit dem Seitenverhältnis).
        let aspect = float(push.size.x) / float(push.size.y);
        let r = length(from_center * float2(aspect, 1.0)) / length(float2(aspect, 1.0) * 0.5);
        color *= 1.0 - push.vignette * smoothstep(0.3, 1.0, r);
    }
    if (push.grain > 0.0)
    {
        // Korn in etwa gleichabständigen Tönen, stärker im Dunkeln, jedes Bild neu.
        let n = grain_noise(uint2(texel), push.frame_index) - 0.5;
        var g = sqrt(color);
        let luma = dot(g, float3(0.2126, 0.7152, 0.0722));
        g = saturate(g + n * push.grain * 0.12 * (1.0 - 0.7 * luma));
        color = g * g;
    }
    if (push.encode_srgb != 0)
    {
        color = linear_to_srgb(color);
    }
    return float4(color, 1.0);
}
