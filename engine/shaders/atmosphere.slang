// Atmosphäre nach Hillaire (2020, "A Scalable and Production Ready Sky and Atmosphere Rendering
// Technique"), R6.4, NAT-04, ADR 0059: Tabellen für die Durchlässigkeit und die Mehrfachstreuung
// (nur neu, wenn sich die Luft ändert), die Himmelsansicht je Bild in geringer Auflösung, die
// Luftperspektive als kleines 3D-Gitter vor der Kamera und das Umgebungslicht als sphärische
// Harmonische. Dazu der Himmel selbst als Vollbild mit Sonne, Mond und Sternen. Sonne und Mond
// beleuchten beide die Luft.

#include "scene.slang"
#include "sky.slang"

// Wie render::detail::SkyPush (32 Bytes).
struct SkyPush
{
    Frame* frame;
    // Bindloser Index des Ziels (Storage, 2D oder 3D)
    uint target;
    uint reserved;
    // Größe des Ziels
    uint2 size;
    uint4 reserved2;
};

[[vk::push_constant]]
ConstantBuffer<SkyPush> push;

// Richtung (kamerarelativ, normiert) durch einen Punkt des Bilds (uv: 0 oben links).
float3 view_direction(float2 uv)
{
    let frame = push.frame;
    let ndc = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 1.0, 1.0);
    let p = float4(dot(frame.inverse_view_projection[0], ndc), dot(frame.inverse_view_projection[1], ndc),
                   dot(frame.inverse_view_projection[2], ndc), dot(frame.inverse_view_projection[3], ndc));
    return normalize(p.xyz / p.w);
}

// Streuung aus einer Richtung entlang eines Strahls ab (r, mu) über length km mit steps Schritten,
// beleuchtet von Sonne und Mond. Liefert das gestreute Licht (rgb) und die Durchlässigkeit.
struct MarchResult
{
    float3 luminance;
    float3 transmittance;
};

MarchResult march(Sky* sky, float3 origin, float3 direction, float distance, uint steps)
{
    MarchResult result;
    result.luminance = float3(0.0);
    result.transmittance = float3(1.0);
    let dt = distance / float(steps);
    let sun = sky.sun.xyz;
    let moon = sky.moon.xyz;
    let cos_sun = dot(direction, sun);
    let cos_moon = dot(direction, moon);
    let g = sky.rayleigh.w;
    let phase_r_sun = rayleigh_phase(cos_sun);
    let phase_m_sun = henyey_greenstein(cos_sun, g);
    let phase_r_moon = rayleigh_phase(cos_moon);
    let phase_m_moon = henyey_greenstein(cos_moon, g);
    for (uint i = 0; i < steps; ++i)
    {
        let t = (float(i) + 0.3) * dt;
        let p = origin + direction * t;
        let r = length(p);
        let up = p / r;
        let m = medium_at(sky, r - sky.planet.x);
        let mu_sun = dot(up, sun);
        let mu_moon = dot(up, moon);
        let sun_light = sky.sun_illuminance.rgb * light_at(sky, r, mu_sun);
        let moon_light = sky.moon_illuminance.rgb * light_at(sky, r, mu_moon);
        let scattering = m.rayleigh + m.mie;
        var s = sun_light * (m.rayleigh * phase_r_sun + m.mie * phase_m_sun) +
                moon_light * (m.rayleigh * phase_r_moon + m.mie * phase_m_moon);
        s += scattering * (multiple_scattering(sky, r, mu_sun) * sky.sun_illuminance.rgb +
                           multiple_scattering(sky, r, mu_moon) * sky.moon_illuminance.rgb);
        let step_transmittance = exp(-m.extinction * dt);
        // Energieerhaltend über den Schritt integriert (Hillaire 2015).
        let integral = (s - s * step_transmittance) / max(m.extinction, float3(1e-7));
        result.luminance += result.transmittance * integral;
        result.transmittance *= step_transmittance;
    }
    return result;
}

// Länge eines Strahls in der Luft bis zum Boden oder zur Oberkante (km), 0 wenn keine.
float ray_length(Sky* sky, float r, float mu, out bool ground)
{
    let to_ground = ray_to_ground(r, mu, sky.planet.x);
    ground = to_ground > 0.0;
    if (ground)
    {
        return to_ground;
    }
    return max(ray_to_sphere(r, mu, sky.planet.y), 0.0);
}

// --- Durchlässigkeit (256 × 64) -----------------------------------------------------------------

[shader("compute")]
[numthreads(8, 8, 1)]
void transmittance_main(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= push.size))
    {
        return;
    }
    let sky = push.frame.sky;
    let uv = (float2(id.xy) + 0.5) / float2(push.size);
    float r;
    float mu;
    transmittance_params(sky, uv, r, mu);
    let ray = max(ray_to_sphere(r, mu, sky.planet.y), 0.0);
    let steps = 40u;
    let dt = ray / float(steps);
    var optical = float3(0.0);
    for (uint i = 0; i < steps; ++i)
    {
        let t = (float(i) + 0.5) * dt;
        let height = sqrt(r * r + t * t + 2.0 * r * t * mu) - sky.planet.x;
        optical += medium_at(sky, height).extinction * dt;
    }
    storage_texture(push.target)[id.xy] = float4(exp(-optical), 1.0);
}

// --- Mehrfachstreuung (32 × 32) ----------------------------------------------------------------

[shader("compute")]
[numthreads(8, 8, 1)]
void multiscatter_main(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= push.size))
    {
        return;
    }
    let sky = push.frame.sky;
    let uv = (float2(id.xy) + 0.5) / float2(push.size);
    let mu_sun = uv.x * 2.0 - 1.0;
    let r = sky.planet.x + uv.y * (sky.planet.y - sky.planet.x) + 0.01;
    let origin = float3(0.0, r, 0.0);
    let sun = float3(sqrt(max(1.0 - mu_sun * mu_sun, 0.0)), mu_sun, 0.0);
    let isotropic = 1.0 / (4.0 * sky_pi);
    var second = float3(0.0);
    var f_ms = float3(0.0);
    // 8 × 8 Richtungen gleichmäßig über die Kugel.
    for (uint j = 0; j < 8; ++j)
    {
        for (uint i = 0; i < 8; ++i)
        {
            let cos_theta = 1.0 - 2.0 * (float(j) + 0.5) / 8.0;
            let sin_theta = sqrt(max(1.0 - cos_theta * cos_theta, 0.0));
            let phi = 2.0 * sky_pi * (float(i) + 0.5) / 8.0;
            let direction = float3(sin_theta * cos(phi), cos_theta, sin_theta * sin(phi));
            bool ground;
            let ray = ray_length(sky, r, direction.y, ground);
            let steps = 20u;
            let dt = ray / float(steps);
            var luminance = float3(0.0);
            var multi = float3(0.0);
            var transmittance = float3(1.0);
            for (uint s = 0; s < steps; ++s)
            {
                let t = (float(s) + 0.3) * dt;
                let p = origin + direction * t;
                let pr = length(p);
                let m = medium_at(sky, pr - sky.planet.x);
                let scattering = m.rayleigh + m.mie;
                let light = light_at(sky, pr, dot(p / pr, sun));
                let step_transmittance = exp(-m.extinction * dt);
                let extinction = max(m.extinction, float3(1e-7));
                let in_scatter = scattering * light * isotropic;
                luminance += transmittance * (in_scatter - in_scatter * step_transmittance) / extinction;
                multi += transmittance * (scattering - scattering * step_transmittance) / extinction;
                transmittance *= step_transmittance;
            }
            if (ground)
            {
                // Licht, das der Boden zurückwirft (lambertsch).
                let p = origin + direction * ray;
                let up = normalize(p);
                let mu = dot(up, sun);
                luminance += transmittance * light_at(sky, sky.planet.x + 0.001, mu) * saturate(mu) *
                             sky.ground.rgb / sky_pi;
            }
            second += luminance / 64.0;
            f_ms += multi / 64.0;
        }
    }
    // Unendlich viele Ordnungen als geometrische Reihe (Hillaire 2020, Gleichung 9).
    let psi = second / max(1.0 - f_ms, float3(1e-3));
    storage_texture(push.target)[id.xy] = float4(psi, 1.0);
}

// --- Himmelsansicht (192 × 108) -----------------------------------------------------------------

[shader("compute")]
[numthreads(8, 8, 1)]
void sky_view_main(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= push.size))
    {
        return;
    }
    let sky = push.frame.sky;
    let uv = (float2(id.xy) + 0.5) / float2(push.size);
    let direction = sky_view_direction(sky, uv);
    let r = sky.planet.x + max(sky.mie.z, 0.001);
    let origin = float3(0.0, r, 0.0);
    bool ground;
    let ray = ray_length(sky, r, direction.y, ground);
    let result = march(sky, origin, direction, ray, 30);
    storage_texture(push.target)[id.xy] = float4(result.luminance, 1.0);
}

// --- Luftperspektive (32 × 32 × 32) -------------------------------------------------------------

[shader("compute")]
[numthreads(8, 8, 1)]
void aerial_main(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= push.size))
    {
        return;
    }
    let sky = push.frame.sky;
    let uv = (float2(id.xy) + 0.5) / float2(push.size);
    let direction = view_direction(uv);
    let r = sky.planet.x + max(sky.mie.z, 0.001);
    let origin = float3(0.0, r, 0.0);
    let slices = 32u;
    var luminance = float3(0.0);
    var transmittance = float3(1.0);
    var travelled = 0.0;
    for (uint k = 0; k < slices; ++k)
    {
        // Schichten wachsen quadratisch bis aerial.x km (Lesen mit w = sqrt(d / aerial.x)).
        let w = (float(k) + 0.5) / float(slices);
        let end = w * w * sky.aerial.x;
        let part_length = max(end - travelled, 0.0);
        let p = origin + direction * travelled;
        let part = march(sky, p, direction, part_length, 2);
        luminance += transmittance * part.luminance;
        transmittance *= part.transmittance;
        travelled = end;
        let t = dot(transmittance, float3(1.0 / 3.0));
        bindless_storage_3d[NonUniformResourceIndex(push.target)][uint3(id.xy, k)] = float4(luminance, t);
    }
}

// --- Umgebungslicht als sphärische Harmonische ---------------------------------------------------

groupshared float3 sh_partial[64][9];

[shader("compute")]
[numthreads(64, 1, 1)]
void sky_sh_main(uint3 id : SV_GroupThreadID)
{
    let sky = push.frame.sky;
    let thread = id.x;
    float3 sums[9];
    for (uint c = 0; c < 9; ++c)
    {
        sums[c] = float3(0.0);
    }
    // 16 × 16 Richtungen gleichmäßig über die Kugel, vier je Thread.
    let r = sky.planet.x + max(sky.mie.z, 0.001);
    for (uint n = 0; n < 4; ++n)
    {
        let index = thread * 4 + n;
        let i = index % 16;
        let j = index / 16;
        let cos_theta = 1.0 - 2.0 * (float(j) + 0.5) / 16.0;
        let sin_theta = sqrt(max(1.0 - cos_theta * cos_theta, 0.0));
        let phi = 2.0 * sky_pi * (float(i) + 0.5) / 16.0;
        let direction = float3(sin_theta * cos(phi), cos_theta, sin_theta * sin(phi));
        var radiance = sample_texture_level(sky.textures.z, sky.volumes.w,
                                            sky_view_uv(sky, direction)).rgb;
        if (direction.y < 0.0)
        {
            // Unter dem Horizont: Boden, beleuchtet von Sonne und Mond (ohne Himmelslicht).
            let sun = sky.sun_illuminance.rgb * light_at(sky, r, sky.sun.y) * saturate(sky.sun.y);
            let moon = sky.moon_illuminance.rgb * light_at(sky, r, sky.moon.y) * saturate(sky.moon.y);
            radiance += (sun + moon) * sky.ground.rgb / sky_pi;
        }
        float basis[9];
        sh_basis(direction, basis);
        // Gewicht: Raumwinkel je Richtung (4π / 256).
        let weight = 4.0 * sky_pi / 256.0;
        for (uint c = 0; c < 9; ++c)
        {
            sums[c] += radiance * basis[c] * weight;
        }
    }
    for (uint c = 0; c < 9; ++c)
    {
        sh_partial[thread][c] = sums[c];
    }
    GroupMemoryBarrierWithGroupSync();
    if (thread < 9)
    {
        var total = float3(0.0);
        for (uint t = 0; t < 64; ++t)
        {
            total += sh_partial[t][thread];
        }
        // Faltung mit dem Kosinus (wie render::irradiance_sh()).
        let band = thread == 0 ? sky_pi : (thread < 4 ? 2.0 * sky_pi / 3.0 : sky_pi / 4.0);
        sky.sh[thread] = float4(total * band, 0.0);
    }
}

// --- Himmel als Vollbild ------------------------------------------------------------------------

struct SkyVertexOutput
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

[shader("vertex")]
SkyVertexOutput sky_vertex_main(uint vertex_id : SV_VertexID)
{
    let corner = float2(float((vertex_id << 1) & 2), float(vertex_id & 2));
    SkyVertexOutput output;
    output.position = float4(corner * 2.0 - 1.0, 0.0, 1.0);
    output.uv = float2(corner.x, 1.0 - corner.y);
    return output;
}

// Pseudozufall in [0, 1) aus einer Zelle.
float hash3(float3 p)
{
    let q = frac(p * float3(0.1031, 0.1030, 0.0973));
    let d = q + dot(q, q.yxz + 33.33);
    return frac((d.x + d.y) * d.z);
}

// Sterne: Zellen auf den Seiten eines Würfels um den Raum der Sterne, in jeder Zelle höchstens
// ein Stern mit zufälliger Lage und Helligkeit (wenige helle, viele schwache).
float stars(Sky* sky, float3 direction)
{
    let d = float3(dot(sky.star_rows[0].xyz, direction), dot(sky.star_rows[1].xyz, direction),
                   dot(sky.star_rows[2].xyz, direction));
    let a = abs(d);
    let m = max(a.x, max(a.y, a.z));
    let cube = d / m;
    let cells = 220.0;
    let cell = floor(cube * cells);
    let h = hash3(cell + 17.0);
    if (h < 0.92)
    {
        return 0.0;
    }
    let center = (cell + float3(hash3(cell + 3.1), hash3(cell + 5.7), hash3(cell + 9.3)) * 0.6 + 0.2) / cells;
    let offset = length(cube - center) * cells;
    let brightness = pow((h - 0.92) / 0.08, 3.0);
    return brightness * exp(-offset * offset * 8.0);
}

[shader("fragment")]
float4 sky_fragment_main(SkyVertexOutput input) : SV_Target
{
    let frame = push.frame;
    let sky = frame.sky;
    let direction = view_direction(input.uv);
    var color = sample_texture_level(sky.textures.z, sky.volumes.w, sky_view_uv(sky, direction)).rgb;
    let r = sky.planet.x + max(sky.mie.z, 0.001);
    let above = ray_to_ground(r, direction.y, sky.planet.x) < 0.0;
    if (above)
    {
        let to_space = transmittance_to_space(sky, r, direction.y);
        // Sonnenscheibe (gut ein halbes Grad) mit weichem Rand; hell, aber begrenzt, damit Bloom
        // und Belichtung nicht kippen.
        let cos_sun = dot(direction, sky.sun.xyz);
        let sun_disk = smoothstep(0.99996, 0.99999, cos_sun);
        color += sky.sun_illuminance.rgb * to_space * sun_disk * 40.0 * sky.sun.w;
        // Mond: hellgraue Scheibe mit dunklerem Rand.
        let cos_moon = dot(direction, sky.moon.xyz);
        let moon_disk = smoothstep(0.99994, 0.99997, cos_moon);
        color += sky.moon_illuminance.rgb * to_space * moon_disk * 60.0 * sky.moon.w;
        // Sterne, sobald die Sonne gut unter dem Horizont steht (bürgerliche Dämmerung). Sie kommen
        // zum Himmel dazu: Vor dem Licht des Monds bleiben nur die hellen sichtbar.
        let night = 1.0 - smoothstep(-0.1, 0.0, sky.sun.y);
        color += sky.sun_illuminance.w * stars(sky, direction) * night * to_space;
    }
    // Nebel bis zur Tiefe des Gitters und dahinter geschlossen bis 20 km.
    color = apply_fog(frame, color, direction * 20000.0, input.position.xy);
    return float4(clamp(color, float3(0.0), float3(60000.0)), 1.0);
}
