// Volumetrischer Nebel im Froxel-Gitter (R6.4, NAT-05, ADR 0059): dieselbe Einteilung des
// Sichtstumpfs wie die Zellen der Lichter (clusters.slang), in x und y gleichmäßig über das Bild,
// in der Tiefe exponentiell, nur feiner. Erst streut jede Zelle Licht (Dichte aus Höhe und
// Rauschen; Sonne mit Schatten aus den Kaskaden, Lichter ihrer Zelle mit Schatten aus dem Atlas,
// Umgebungslicht aus dem Himmel); dann mischt ein zweiter Pass jede Zelle mit dem letzten Bild,
// begrenzt auf das, was ihre Nachbarn jetzt zeigen (sonst ziehen bewegte Lichter Schlieren); ein
// dritter summiert die Zellen entlang jedes Blickstrahls. Flächen (pbr.slang, terrain.slang, auch
// durchsichtige) und der Himmel lesen das Ergebnis in apply_fog() (sky.slang).

#include "scene.slang"

// Wie render::detail::SkyPush (32 Bytes).
struct FogPush
{
    Frame* frame;
    // Bindlose Indizes: Ziel (Storage, 3D), Quelle (3D zum Lesen)
    uint target;
    uint source;
    uint2 size;
    // Bindloser Index der Streuung des letzten Bilds (3D zum Lesen, nur beim Glätten)
    uint history;
    uint reserved;
};

[[vk::push_constant]]
ConstantBuffer<FogPush> push;

#include "lighting.slang"

float3 view_ray(float2 uv)
{
    let frame = push.frame;
    let ndc = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 1.0, 1.0);
    let p = float4(dot(frame.inverse_view_projection[0], ndc), dot(frame.inverse_view_projection[1], ndc),
                   dot(frame.inverse_view_projection[2], ndc), dot(frame.inverse_view_projection[3], ndc));
    return normalize(p.xyz / p.w);
}

// Grenzen der Schicht k in der Tiefe (m): Schicht 0 beginnt an der Kamera.
float slice_start(Sky* sky, uint k)
{
    return k == 0 ? 0.0 : sky.fog_grid.x * exp(float(k) / sky.fog_grid.y);
}

float slice_end(Sky* sky, uint k)
{
    return sky.fog_grid.x * exp(float(k + 1) / sky.fog_grid.y);
}

float hash(float3 p)
{
    let q = frac(p * float3(0.1031, 0.1030, 0.0973));
    let d = q + dot(q, q.yxz + 33.33);
    return frac((d.x + d.y) * d.z);
}

// Gitterpunkt des Rauschens, mit Periode 256: Der Versatz aus der CPU rastet auf 256 Schwaden ein,
// das Rauschen springt dabei nicht.
float lattice(float3 i)
{
    return hash(i - 256.0 * floor(i / 256.0));
}

// Wertrauschen in [0, 1] mit weicher Interpolation, periodisch alle 256 Einheiten.
float value_noise(float3 p)
{
    let i = floor(p);
    let f = p - i;
    let u = f * f * (3.0 - 2.0 * f);
    let a = lerp(lerp(lattice(i), lattice(i + float3(1, 0, 0)), u.x),
                 lerp(lattice(i + float3(0, 1, 0)), lattice(i + float3(1, 1, 0)), u.x), u.y);
    let b = lerp(lerp(lattice(i + float3(0, 0, 1)), lattice(i + float3(1, 0, 1)), u.x),
                 lerp(lattice(i + float3(0, 1, 1)), lattice(i + float3(1, 1, 1)), u.x), u.y);
    return lerp(a, b, u.z);
}

// Stufe der Lichtmasken im Nebel (256 Texel: Stufe 3 hat 32).
static const float fog_mask_level = 3.0;
// Proben der lokalen Lichter je Zelle, über ihre Tiefe verteilt: Nah an einer Lampe ändert sich
// ihr Licht innerhalb einer Zelle stark, eine einzelne Probe mit Jitter rauschte dort (TD-76).
static const uint fog_light_samples = 4;

// Licht eines Lichts der Liste, das am Punkt world in Richtung der Kamera gestreut wird (ohne
// Dichte): Abfall, Kegel, Schatten aus dem Atlas, Phase.
float3 local_in_scatter(Light light, float3 world, float3 view, float g)
{
    let type = uint(light.color_type.w + 0.5);
    if (type == 0)
    {
        return light.color_type.rgb * henyey_greenstein(dot(view, light.direction.xyz), g);
    }
    let to_light = light.position_range.xyz - world;
    // Nicht näher als 0,5 m an die Lampe: Direkt davor wächst 1/d² so schnell, dass der Jitter
    // in der Tiefe einzelne Zellen grell aufblitzen ließ (Kästchen am Rand des Kegels, wenn die
    // Lampe neben der Kamera sitzt).
    let d2 = max(dot(to_light, to_light), 0.25);
    let distance = sqrt(d2);
    let l = to_light / distance;
    var attenuation = 1.0 / d2;
    let range = light.position_range.w;
    if (range > 0.0)
    {
        let ratio2 = d2 / (range * range);
        let window = saturate(1.0 - ratio2 * ratio2);
        attenuation *= window * window;
    }
    if (type == 2)
    {
        let cone = saturate(dot(light.direction.xyz, -l) * light.spot.x + light.spot.y);
        attenuation *= cone * cone;
    }
    if (attenuation <= 0.0)
    {
        return float3(0.0);
    }
    if (light.spot.z >= 0.0 && push.frame.local_shadows.x != no_texture)
    {
        var shadow_view = uint(light.spot.z + 0.5);
        if (type == 1)
        {
            shadow_view += cube_face(-l);
        }
        attenuation *= local_shadow(shadow_view, world, float3(0.0), 1.0, distance);
    }
    // Lichtmaske und Lichtprofil (R6.8): Das Muster der Taschenlampe steht auch im Nebel, aus
    // einer weichen Stufe der Maske (eine Zelle ist viel gröber als ihre Ringe).
    return light.color_type.rgb * light_mask_level(light, l, fog_mask_level) * attenuation *
           henyey_greenstein(dot(view, -l), g);
}

// Mittel von local_in_scatter() über die Tiefe einer Zelle (start bis end entlang der Blickrichtung
// view): fog_light_samples Proben in gleichen Abschnitten, alle um denselben Jitter versetzt.
float3 local_in_scatter_cell(Light light, float start, float end, float jitter, float3 view,
                             float3 forward, float g)
{
    let along = 1.0 / max(dot(view, forward), 1e-3);
    var sum = float3(0.0, 0.0, 0.0);
    for (uint k = 0; k < fog_light_samples; ++k)
    {
        let t = (float(k) + jitter) / float(fog_light_samples);
        sum += local_in_scatter(light, view * (lerp(start, end, t) * along), view, g);
    }
    return sum / float(fog_light_samples);
}

[shader("compute")]
[numthreads(4, 4, 4)]
void inject_main(uint3 id : SV_DispatchThreadID)
{
    let frame = push.frame;
    let sky = frame.sky;
    let cells = sky.fog_cells.xyz;
    if (any(id >= cells))
    {
        return;
    }
    let uv = (float2(id.xy) + 0.5) / float2(cells.xy);
    let view = view_ray(uv);
    let forward = frame.camera_forward.xyz;
    // Tiefe in der Schicht, von Bild zu Bild versetzt (über Bilder geglättet wird daraus das
    // Mittel der Schicht).
    let jitter = frac(sky.screen.z * 0.618034 + hash(float3(id.xy, 7.0)) * 0.37);
    let start = slice_start(sky, id.z);
    let end = slice_end(sky, id.z);
    let depth = lerp(start, end, jitter);
    let world = view * (depth / max(dot(view, forward), 1e-3));

    // Dichte: Höhe, dazu Schwaden aus Rauschen, die der Wind schiebt. Drei Lagen (ganzzahlige
    // Vielfache, damit das Einrasten des Versatzes nicht springt), geschärft, damit man die
    // Schwaden auch in dichtem Nebel ziehen sieht.
    var density = fog_density_at(sky, world.y);
    if (sky.fog.w > 0.0 && density > 0.0)
    {
        let p = (world + sky.fog_noise.xyz) * sky.fog_noise.w;
        let n = value_noise(p) * 0.5 + value_noise(p * 2.0 + 13.0) * 0.3 +
                value_noise(p * 4.0 + 31.0) * 0.2;
        let wisps = smoothstep(0.2, 0.8, n);
        density *= max(1.0 - sky.fog.w + sky.fog.w * 2.0 * wisps, 0.0);
    }

    var light = sky_average(sky);
    let g = sky.fog_albedo.w;
    if (density > 0.0)
    {
        // Sonne (nachts der Mond) mit Schatten aus den Kaskaden.
        var cascade = cascade_count;
        let sun = frame.sun_direction.xyz;
        let shadow = sun_shadow(world, float3(0.0), sun, depth, cascade);
        light += frame.sun_color.rgb * shadow * henyey_greenstein(dot(view, sun), g);
        // Lichter der Zelle, in der dieser Punkt liegt (Lichtkegel im Nebel).
        if ((sky.fog_cells.w & sky_fog_lights) != 0)
        {
            let grid = frame.cluster_grid;
            if ((grid.w & clusters_on) != 0)
            {
                let cell = cluster_of(uv * sky.screen.xy, depth);
                for (uint word = 0; word < cluster_words; ++word)
                {
                    var bits = frame.cluster_masks[cell * cluster_words + word];
                    while (bits != 0)
                    {
                        let i = word * 32 + firstbitlow(bits);
                        bits &= bits - 1;
                        light += local_in_scatter_cell(frame.lights[i], start, end, jitter, view,
                                                       forward, g);
                    }
                }
            }
            else
            {
                for (uint i = 0; i < frame.options.x; ++i)
                {
                    light += local_in_scatter_cell(frame.lights[i], start, end, jitter, view,
                                                   forward, g);
                }
            }
        }
    }
    bindless_storage_3d[NonUniformResourceIndex(push.target)][id] =
        float4(light * sky.fog_albedo.rgb * density, density);
}

// Streuung einer Zelle dieses Bilds (ohne Glätten).
float4 fresh_cell(int3 cell)
{
    return bindless_textures_3d[NonUniformResourceIndex(push.source)].Load(int4(cell, 0));
}

// Über Bilder glätten: Die Streuung dieses Bilds mischt sich mit der des letzten an derselben
// Stelle der Welt. Das letzte Bild zählt nur so weit, wie es in die Spanne der Nachbarn dieses
// Bilds passt (3 × 3 im Bild, die Schichten davor und dahinter): Zieht ein Licht weiter, ist die
// alte Helligkeit sofort weg, statt über Bilder auszuklingen.
[shader("compute")]
[numthreads(4, 4, 4)]
void resolve_main(uint3 id : SV_DispatchThreadID)
{
    let frame = push.frame;
    let sky = frame.sky;
    let cells = sky.fog_cells.xyz;
    if (any(id >= cells))
    {
        return;
    }
    let cell = int3(id);
    var current = fresh_cell(cell);
    if ((sky.fog_cells.w & sky_fog_history) != 0)
    {
        var low = current;
        var high = current;
        let last = int3(cells) - 1;
        for (int y = -1; y <= 1; ++y)
        {
            for (int x = -1; x <= 1; ++x)
            {
                if (x != 0 || y != 0)
                {
                    let n = fresh_cell(clamp(cell + int3(x, y, 0), int3(0), last));
                    low = min(low, n);
                    high = max(high, n);
                }
            }
        }
        for (int z = -1; z <= 1; z += 2)
        {
            let n = fresh_cell(clamp(cell + int3(0, 0, z), int3(0), last));
            low = min(low, n);
            high = max(high, n);
        }

        // Wo lag die Mitte dieser Zelle im letzten Bild?
        let uv = (float2(id.xy) + 0.5) / float2(cells.xy);
        let view = view_ray(uv);
        let depth = sky.fog_grid.x * exp((float(id.z) + 0.5) / sky.fog_grid.y);
        let world = view * (depth / max(dot(view, frame.camera_forward.xyz), 1e-3));
        let previous = world + frame.previous_offset.xyz;
        let clip = float4(dot(frame.previous_view_projection[0], float4(previous, 1.0)),
                          dot(frame.previous_view_projection[1], float4(previous, 1.0)),
                          dot(frame.previous_view_projection[2], float4(previous, 1.0)),
                          dot(frame.previous_view_projection[3], float4(previous, 1.0)));
        if (clip.w > 1e-3)
        {
            let ndc = clip.xy / clip.w;
            let w = log(max(clip.w, sky.fog_grid.x) / sky.fog_grid.x) * sky.fog_grid.y / float(cells.z);
            let uvw = float3(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5, w);
            if (all(uvw >= 0.0) && all(uvw <= 1.0))
            {
                let history = bindless_textures_3d[NonUniformResourceIndex(push.history)].SampleLevel(
                    bindless_samplers[sky.textures.w], uvw, 0.0);
                current = lerp(clamp(history, low, high), current, sky.fog_grid.w);
            }
        }
    }
    bindless_storage_3d[NonUniformResourceIndex(push.target)][id] = current;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void integrate_main(uint3 id : SV_DispatchThreadID)
{
    let frame = push.frame;
    let sky = frame.sky;
    let cells = sky.fog_cells.xyz;
    if (any(id.xy >= cells.xy))
    {
        return;
    }
    let uv = (float2(id.xy) + 0.5) / float2(cells.xy);
    let view = view_ray(uv);
    // Länge des Strahls je Meter Tiefe.
    let stretch = 1.0 / max(dot(view, frame.camera_forward.xyz), 1e-3);
    var scattered = float3(0.0);
    var transmittance = 1.0;
    for (uint k = 0; k < cells.z; ++k)
    {
        let cell = bindless_textures_3d[NonUniformResourceIndex(push.source)].Load(int4(id.xy, k, 0));
        let length = (slice_end(sky, k) - slice_start(sky, k)) * stretch;
        let extinction = max(cell.a, 1e-7);
        let step_transmittance = exp(-extinction * length);
        // Energieerhaltend über die Schicht integriert (Hillaire 2015).
        scattered += transmittance * (cell.rgb - cell.rgb * step_transmittance) / extinction;
        transmittance *= step_transmittance;
        bindless_storage_3d[NonUniformResourceIndex(push.target)][uint3(id.xy, k)] =
            float4(scattered, transmittance);
    }
}
