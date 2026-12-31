// Probes für indirektes Licht (R6.6, ADR 0061, nach DDGI): In jedem Bild kommt jede
// update_period-te Probe dran (ProbeGrid::update). trace_main schießt ihre Strahlen (Ray Queries)
// und schreibt je Strahl, welches Licht zurückkommt und wie weit die Fläche ist; update_main
// mischt das in die Texturen der Bestrahlung und des Abstands. Licht an einem Treffer: Sonne mit
// Schattenstrahl, Emission, und was die Probes dort schon wissen (so wächst das Licht über Bilder
// in mehrere Sprünge). Strahlen, die nichts treffen, sehen den Himmel.
//
// Nur mit der Stufe Raytracing.

#define NGINE_RAY_QUERY 1
#include "scene.slang"

// Wie render::detail::ProbePush.
struct ProbePush
{
    Frame* frame;
    // Je aktualisierter Probe und Strahl: rgb Licht, w Abstand zur Fläche (negativ: Rückseite,
    // 1e30: nichts getroffen)
    float4* rays;
    Material* materials;
    TerrainMaterial* terrain_materials;
};

[[vk::push_constant]]
ConstantBuffer<ProbePush> push;

#include "lighting.slang"

static const uint probe_max_rays = 128;
static const float probe_miss = 1e30;

// Zahl in [0, 1) aus einer Ganzzahl (Hash nach Wang), für den Versatz je Probe.
float probe_hash(uint x)
{
    x = (x ^ 61u) ^ (x >> 16);
    x *= 9u;
    x = x ^ (x >> 4);
    x *= 0x27d4eb2du;
    x = x ^ (x >> 15);
    return float(x >> 8) * (1.0 / 16777216.0);
}

// Richtung des Strahls i von n der Probe probe (ProbeAt::key): geschichtet auf einer
// Fibonacci-Kugel (wie render::stratified_direction()). Jeder Strahl bleibt in seinem Band gleicher
// Fläche und wandert darin je Bild weiter (R6.7, TD-89): Versatz je Probe aus einem Hash, je Bild
// nach dem goldenen Schnitt (rotation[0].w, rotation[1].w). Danach die Drehung dieses Bilds.
float3 probe_ray_direction(ProbeGrid* grid, uint i, uint n, uint probe)
{
    let golden_angle = 2.39996323;
    let u = frac(probe_hash(probe * 2u) + grid.rotation[0].w);
    let v = frac(probe_hash(probe * 2u + 1u) + grid.rotation[1].w);
    let y = 1.0 - (float(i) + u) * 2.0 / float(max(n, 1u));
    let r = sqrt(max(1.0 - y * y, 0.0));
    let phi = float(i) * golden_angle + v * 6.28318531;
    let d = float3(cos(phi) * r, y, sin(phi) * r);
    return normalize(float3(dot(grid.rotation[0].xyz, d), dot(grid.rotation[1].xyz, d),
                            dot(grid.rotation[2].xyz, d)));
}

// Die u-te Probe dieses Bilds: Platz im Speicher (je Achse), Kaskade und Zelle der Welt, die der
// Platz jetzt hält, und ihre Lage relativ zur Kamera.
struct ProbeAt
{
    uint linear;
    // Nummer der Probe in ihrer Kaskade nach ihrer Lage im Gitter um die Kamera (nicht nach dem
    // Platz im Speicher): Schlüssel für den Versatz ihrer Strahlen, damit dieselbe Szene fern vom
    // Ursprung dieselben Strahlen schießt.
    uint key;
    int3 slot;
    uint cascade;
    int3 cell;
    float3 position;
    float spacing;
};

ProbeAt probe_at(ProbeGrid* grid, uint u)
{
    ProbeAt probe;
    let counts = int3(grid.counts.xyz);
    let per_cascade = probes_in_cascade(grid);
    probe.linear = grid.update.z + u * grid.update.y;
    probe.cascade = probe.linear / per_cascade;
    let local = probe.linear % per_cascade;
    let size = grid.counts.xyz;
    probe.slot = int3(uint3(local % size.x, (local / size.x) % size.y, local / (size.x * size.y)));
    let cascade = grid.cascades[probe.cascade];
    let index = probe_grid_index(cascade, probe.slot, counts);
    probe.cell = cascade.cell.xyz + index;
    probe.key = probe.cascade * per_cascade +
                uint(index.x + counts.x * (index.y + counts.y * index.z));
    probe.spacing = cascade.origin.w;
    probe.position = cascade.origin.xyz + float3(index) * probe.spacing;
    return probe;
}

[shader("compute")]
[numthreads(64, 1, 1)]
void trace_main(uint3 id : SV_DispatchThreadID)
{
    let frame = push.frame;
    let grid = frame.probes;
    let rays = grid.update.x;
    if (id.x >= grid.update.w * rays)
    {
        return;
    }
    let u = id.x / rays;
    let r = id.x % rays;
    let probe = probe_at(grid, u);
    let direction = probe_ray_direction(grid, r, rays, probe.key);
    let hit = trace_closest(frame, probe.position, direction, frame.ray_params.z, ray_mask_light);
    var result = float4(hemisphere(direction), probe_miss);
    if (hit.hit)
    {
        let surface = ray_surface(frame, hit, direction, push.materials, push.terrain_materials);
        if (surface.back)
        {
            // In Geometrie: kein Licht, Abstand kurz (DDGI), damit die Probe als verdeckt gilt.
            result = float4(0.0, 0.0, 0.0, -hit.t);
        }
        else
        {
            let point = probe.position + direction * hit.t;
            let n = surface.normal;
            let l = frame.sun_direction.xyz;
            var light = float3(0.0);
            let n_dot_l = dot(n, l);
            if (n_dot_l > 0.0)
            {
                let visible = trace_visibility(frame, point + n * 0.02, l, 0.0, frame.ray_params.z,
                                               ray_mask_shadow);
                light += frame.sun_color.rgb * (n_dot_l * visible / pi);
            }
            // Was die Probes dort schon wissen (letztes Bild), sonst der Himmel.
            let sky = hemisphere(n);
            let known = probe_irradiance(frame, point, n);
            light += known.a > 0.0 ? lerp(sky, known.rgb, known.a) : sky;
            // Kleine, helle Leuchter treffen nur einzelne Strahlen und ließen die Probes
            // flackern: Jeder Strahl bringt höchstens ein Vielfaches dessen, was Sonne und Himmel
            // auf eine weiße Fläche geben (gegen „Glühwürmchen“).
            var radiance = surface.albedo * light + surface.emissive;
            let luminance_weights = float3(0.2126, 0.7152, 0.0722);
            let ceiling =
                4.0 * max(dot(frame.sun_color.rgb, luminance_weights) / pi +
                              dot(hemisphere(float3(0.0, 1.0, 0.0)), luminance_weights),
                          0.02);
            let luminance = dot(radiance, luminance_weights);
            if (luminance > ceiling)
            {
                radiance *= ceiling / luminance;
            }
            result = float4(radiance, hit.t);
        }
    }
    push.rays[id.x] = result;
}

groupshared float4 probe_ray_values[probe_max_rays];
groupshared float3 probe_ray_directions[probe_max_rays];

// Richtung eines Texels einer Kachel mit texels × texels (mit Rand): Randtexel wiederholen das
// gespiegelte Texel innen (wie DDGI), damit bilineares Filtern über den Rand stimmt.
float3 probe_texel_direction(uint2 texel, uint texels)
{
    let last = texels - 1;
    var source = texel;
    let on_x = texel.x == 0 || texel.x == last;
    let on_y = texel.y == 0 || texel.y == last;
    if (on_x && on_y)
    {
        source = uint2(texel.x == 0 ? last - 1 : 1, texel.y == 0 ? last - 1 : 1);
    }
    else if (on_y)
    {
        source = uint2(last - texel.x, texel.y == 0 ? 1 : last - 1);
    }
    else if (on_x)
    {
        source = uint2(texel.x == 0 ? 1 : last - 1, last - texel.y);
    }
    let inner = float(texels - 2);
    let p = (float2(source - 1) + 0.5) / inner * 2.0 - 1.0;
    return octahedral_decode(p);
}

// Eine Arbeitsgruppe je aktualisierter Probe: 144 Threads für die Texel des Abstands, die ersten 64
// auch für die der Bestrahlung.
[shader("compute")]
[numthreads(144, 1, 1)]
void update_main(uint3 group : SV_GroupID, uint thread : SV_GroupIndex)
{
    let frame = push.frame;
    let grid = frame.probes;
    let rays = min(grid.update.x, probe_max_rays);
    let u = group.x;
    let probe = probe_at(grid, u);
    for (uint i = thread; i < rays; i += 144)
    {
        probe_ray_values[i] = push.rays[u * grid.update.x + i];
        probe_ray_directions[i] = probe_ray_direction(grid, i, grid.update.x, probe.key);
    }
    // Hielt der Platz bisher eine andere Zelle, zählt nur das Neue. Alle Threads lesen das vor der
    // Barriere: Danach trägt Thread 0 die neue Zelle ein, und wer sie erst dann läse, mischte den
    // alten Inhalt der Texturen ein (R7.2).
    let stored = grid.cells[probe.linear];
    let fresh = stored.w == 0 || any(stored.xyz != probe.cell);
    AllMemoryBarrierWithGroupSync();

    let counts = int3(grid.counts.xyz);
    let hysteresis = fresh ? 0.0 : grid.params.x;
    var backfaces = 0u;
    for (uint i = 0; i < rays; ++i)
    {
        backfaces += probe_ray_values[i].w < 0.0 ? 1u : 0u;
    }
    // Viele Rückseiten: Die Probe steckt in Geometrie und gibt kein Licht.
    let inside = float(backfaces) > float(rays) * 0.25;
    let max_distance = probe.spacing * 2.0;

    if (thread < gi_irradiance_texels * gi_irradiance_texels)
    {
        let texel = uint2(thread % gi_irradiance_texels, thread / gi_irradiance_texels);
        let direction = probe_texel_direction(texel, gi_irradiance_texels);
        var sum = float3(0.0);
        var total = 0.0;
        for (uint i = 0; i < rays; ++i)
        {
            let weight = max(dot(direction, probe_ray_directions[i]), 0.0);
            sum += probe_ray_values[i].rgb * weight;
            total += weight;
        }
        let irradiance = total > 0.0 ? sum / total : float3(0.0);
        let at = probe_tile(probe.slot, counts, probe.cascade, gi_irradiance_texels) + texel;
        let target = storage_texture(grid.storage.x);
        let old = fresh ? float3(0.0) : target[at].rgb;
        // Große Änderungen (Licht an, gegraben) schneller übernehmen, kleine glätten: Weicht das
        // Neue um mehr als die Hälfte und spürbar ab, zählt das Alte höchstens zu 0,7. Schwächer
        // ließ es das Rauschen einzelner Strahlen in der Dämmerung flackern.
        let change = max(abs(irradiance - old).r, max(abs(irradiance - old).g,
                                                       abs(irradiance - old).b));
        let level = max(max(irradiance.r, max(irradiance.g, irradiance.b)),
                        max(old.r, max(old.g, old.b)));
        let keep = change > level * 0.5 + 0.01 ? min(hysteresis, 0.7) : hysteresis;
        target[at] = float4(lerp(irradiance, old, keep), inside ? 0.0 : 1.0);
    }
    {
        let texel = uint2(thread % gi_distance_texels, thread / gi_distance_texels);
        let direction = probe_texel_direction(texel, gi_distance_texels);
        var sum = float2(0.0);
        var total = 0.0;
        for (uint i = 0; i < rays; ++i)
        {
            let weight = pow(max(dot(direction, probe_ray_directions[i]), 0.0), 50.0);
            let value = probe_ray_values[i].w;
            // Rückseiten zählen kürzer (DDGI), damit Punkte dahinter verdeckt sind.
            let distance = min(value < 0.0 ? -value * 0.2 : value, max_distance);
            sum += float2(distance, distance * distance) * weight;
            total += weight;
        }
        let moments = total > 1e-6 ? sum / total : float2(max_distance, max_distance * max_distance);
        let at = probe_tile(probe.slot, counts, probe.cascade, gi_distance_texels) + texel;
        let target = storage_texture(grid.storage.y);
        let old = fresh ? float2(0.0) : target[at].rg;
        target[at] = float4(lerp(moments, old, hysteresis), 0.0, 1.0);
    }
    if (thread == 0)
    {
        grid.cells[probe.linear] = int4(probe.cell, 1);
    }
}
