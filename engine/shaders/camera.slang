// Kameraeffekte nach der TAA (R6.8, REND-24, ADR 0063): Tiefenschärfe und Bewegungsunschärfe als
// Compute-Pässe in der Größe des Ziels. Beide lesen Tiefe und Bewegung der Szene (beim
// Hochskalieren kleiner) über die Lage im Bild. Vignette, Filmkorn, chromatische Aberration und
// Linsenschmutz rechnet tonemap.slang.

#include "scene.slang"

// Wie render::detail::CameraPush (80 Bytes).
struct CameraPush
{
    Frame* frame;
    // Bindlose Indizes: Bild (nach der TAA), Tiefe und Bewegung der Szene, Ziel (Storage), Sampler
    uint color;
    uint depth;
    uint motion;
    uint target;
    uint sampler;
    // Proben je Pixel
    uint samples;
    // Größe des Ziels und der Szene
    uint2 size;
    uint2 input_size;
    // Tiefenschärfe: scharf um focus_distance ± focus_range (m), größter Radius (Anteil der
    // Bildhöhe), nahe Ebene der Kamera (Tiefe = near / Wert)
    float focus_distance;
    float focus_range;
    float blur;
    float near;
    // Bewegungsunschärfe: Anteil der Bewegung eines Bilds, längste Spur (Anteil der Bildbreite)
    float shutter;
    float max_length;
    // Nummer des Bilds (Versatz der Proben), frei
    uint frame_index;
    uint reserved;
};

[[vk::push_constant]]
ConstantBuffer<CameraPush> push;

static const float golden_angle = 2.39996323;

float3 load_color(int2 texel)
{
    let clamped = clamp(texel, int2(0, 0), int2(push.size) - 1);
    return bindless_textures[NonUniformResourceIndex(push.color)].Load(int3(clamped, 0)).rgb;
}

float3 sample_color(float2 uv)
{
    return sample_texture_level(push.color, push.sampler, uv).rgb;
}

// Tiefe entlang der Blickrichtung an einer Stelle im Bild (Pixel der Szene, kein Filtern über
// Kanten); der Himmel liegt sehr weit weg.
float view_depth(float2 uv)
{
    let texel = clamp(int2(uv * float2(push.input_size)), int2(0, 0), int2(push.input_size) - 1);
    let value = bindless_textures[NonUniformResourceIndex(push.depth)].Load(int3(texel, 0)).r;
    return value > 0.0 ? push.near / value : 1.0e6;
}

float smooth01(float x)
{
    let t = saturate(x);
    return t * t * (3.0 - 2.0 * t);
}

// Radius der Unschärfe in Pixeln des Ziels (wie render::circle_of_confusion()).
float coc_pixels(float depth)
{
    let focus = max(push.focus_distance, 0.01);
    let range = max(push.focus_range, 0.0);
    let near_edge = focus - range;
    let far_edge = focus + range;
    var t = 0.0;
    if (depth < near_edge)
    {
        t = smooth01((near_edge - depth) / max(near_edge * 0.5, 0.05));
    }
    else if (depth > far_edge)
    {
        t = smooth01((depth - far_edge) / max(far_edge, 0.05));
    }
    return push.blur * t * float(push.size.y);
}

// Tiefenschärfe: Proben auf einer Spirale (goldener Winkel) bis zum größten Radius; eine Probe
// zählt, wenn ihr eigener Kreis bis zur Mitte reicht. Dahinter Liegendes reicht höchstens so weit
// wie die Mitte selbst, damit scharfe Kanten im Vordergrund nicht ausbluten (nach Gustafsson,
// „Bokeh depth of field in a single pass“).
[shader("compute")]
[numthreads(8, 8, 1)]
void dof_main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= push.size.x || id.y >= push.size.y)
    {
        return;
    }
    let pixel = 1.0 / float2(push.size);
    let uv = (float2(id.xy) + 0.5) * pixel;
    let center = load_color(int2(id.xy));
    let center_depth = view_depth(uv);
    let center_size = coc_pixels(center_depth);
    let max_radius = push.blur * float(push.size.y);
    if (max_radius < 0.5)
    {
        storage_texture(push.target)[id.xy] = float4(center, 1.0);
        return;
    }
    var color = center;
    var total = 1.0;
    let count = max(push.samples, 1u);
    // Drehung je Pixel und Bild: Die TAA des nächsten Bilds glättet das Muster nicht mehr, aber
    // das Rauschen ist feiner als feste Streifen.
    let rotation = float((id.x * 7u + id.y * 13u + push.frame_index * 5u) % 16u) * (golden_angle / 16.0);
    for (uint i = 0; i < count; ++i)
    {
        let radius = max_radius * sqrt((float(i) + 0.5) / float(count));
        let angle = float(i) * golden_angle + rotation;
        let at = uv + float2(cos(angle), sin(angle)) * radius * pixel;
        let sample_depth = view_depth(at);
        var size = coc_pixels(sample_depth);
        if (sample_depth > center_depth)
        {
            size = min(size, center_size * 2.0);
        }
        let m = smoothstep(radius - 0.5, radius + 0.5, size);
        color += lerp(color / total, sample_color(at), m);
        total += 1.0;
    }
    storage_texture(push.target)[id.xy] = float4(color / total, 1.0);
}

// Bewegung an einer Stelle im Bild (Anteile, current - previous); beim Himmel aus den Matrizen.
float2 motion_at(float2 uv)
{
    let texel = clamp(int2(uv * float2(push.input_size)), int2(0, 0), int2(push.input_size) - 1);
    let depth = bindless_textures[NonUniformResourceIndex(push.depth)].Load(int3(texel, 0)).r;
    if (depth > 0.0)
    {
        return bindless_textures[NonUniformResourceIndex(push.motion)].Load(int3(texel, 0)).xy;
    }
    let frame = push.frame;
    let ndc = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
    let inv = frame.inverse_view_projection;
    let p = float4(dot(inv[0], ndc), dot(inv[1], ndc), dot(inv[2], ndc), dot(inv[3], ndc));
    let vp = frame.previous_view_projection;
    let direction = float4(p.xyz, 0.0);
    let clip = float4(dot(vp[0], direction), dot(vp[1], direction), dot(vp[2], direction),
                      dot(vp[3], direction));
    if (abs(clip.w) < 1e-8)
    {
        return float2(0.0);
    }
    let previous = clip.xy / clip.w;
    return uv - float2(previous.x * 0.5 + 0.5, 0.5 - previous.y * 0.5);
}

// Bewegungsunschärfe: Proben entlang der Bewegung des Pixels, so weit der Verschluss offen ist,
// zentriert um das Pixel. Proben, die sich deutlich weniger bewegen und näher liegen (ein ruhiger
// Gegenstand vor einem bewegten), zählen schwächer.
[shader("compute")]
[numthreads(8, 8, 1)]
void motion_main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= push.size.x || id.y >= push.size.y)
    {
        return;
    }
    let pixel = 1.0 / float2(push.size);
    let uv = (float2(id.xy) + 0.5) * pixel;
    let center = load_color(int2(id.xy));
    var motion = motion_at(uv) * push.shutter;
    // Längste Spur begrenzen (Kamerasprünge).
    let length_uv = length(motion);
    if (length_uv > push.max_length)
    {
        motion *= push.max_length / length_uv;
    }
    let length_pixels = length(motion * float2(push.size));
    if (length_pixels < 0.75)
    {
        storage_texture(push.target)[id.xy] = float4(center, 1.0);
        return;
    }
    let count = max(push.samples, 1u);
    let center_depth = view_depth(uv);
    let jitter = float((id.x * 3u + id.y * 5u + push.frame_index) % 4u) * 0.25;
    var color = center;
    var total = 1.0;
    for (uint i = 0; i < count; ++i)
    {
        let t = (float(i) + jitter + 0.5) / float(count) - 0.5;
        let at = clamp(uv - motion * t, pixel * 0.5, 1.0 - pixel * 0.5);
        let sample_depth = view_depth(at);
        var weight = 1.0;
        if (sample_depth < center_depth * 0.95)
        {
            // Näher und kaum bewegt: verdeckt das Bewegte nicht, verschmiert aber auch nicht mit.
            let own = length(motion_at(at) * push.shutter * float2(push.size));
            weight = saturate(own / max(length_pixels, 1e-3));
        }
        color += sample_color(at) * weight;
        total += weight;
    }
    storage_texture(push.target)[id.xy] = float4(color / total, 1.0);
}
