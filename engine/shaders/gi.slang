#pragma once

// Indirektes Licht aus dem Gitter der Probes (R6.6, ADR 0061, nach DDGI). Jede Probe hält in zwei
// Texturen, was aus jeder Richtung ankommt: Bestrahlung (geteilt durch π, wirkt wie eine
// Strahldichte; Alpha 0, wenn die Probe in Geometrie steckt) und Abstand zur nächsten Fläche
// (Mittelwert und Mittel der Quadrate für den Test nach Tschebyschow gegen Lecks durch Wände).
// Richtungen liegen oktaedrisch abgebildet in einer Kachel mit einem Texel Rand.
//
// Die Probes liegen in Kaskaden um die Kamera, eingerastet auf deren Raster; gespeichert ist jede
// Zelle der Welt ringförmig (Platz = Zelle modulo Zahl je Achse), damit sie beim Bewegen ihre Werte
// behält. ProbeGrid::cells sagt je Platz, welche Zelle seine Werte hält (w = 0: noch keine).
//
// Erwartet scene.slang (Frame, ProbeGrid) und bindless.slang vorher.

static const uint gi_irradiance_texels = 8;
static const uint gi_distance_texels = 12;

float2 gi_sign_not_zero(float2 v)
{
    return float2(v.x >= 0.0 ? 1.0 : -1.0, v.y >= 0.0 ? 1.0 : -1.0);
}

// Richtung (Länge 1) auf das Quadrat [-1, 1]² (Oktaeder, z oben).
float2 octahedral_encode(float3 n)
{
    let p = n.xy / (abs(n.x) + abs(n.y) + abs(n.z));
    return n.z >= 0.0 ? p : (1.0 - abs(p.yx)) * gi_sign_not_zero(p);
}

float3 octahedral_decode(float2 p)
{
    var n = float3(p.x, p.y, 1.0 - abs(p.x) - abs(p.y));
    if (n.z < 0.0)
    {
        n.xy = (1.0 - abs(n.yx)) * gi_sign_not_zero(n.xy);
    }
    return normalize(n);
}

// Platz einer Zelle der Welt im ringförmigen Speicher je Achse (immer 0 bis Zahl − 1).
// Mit Absicht ohne % auf negativen Zahlen: Vulkan lässt das Ergebnis von OpSRem dann offen. Auf der
// RTX 4060 passte deshalb keine Probe zu ihrer Zelle, und das indirekte Licht fehlte (R7.4).
// ~cell ist −cell − 1, hier also nie negativ.
int3 probe_slot(int3 cell, int3 counts)
{
    let size = uint3(counts);
    let negative = cell < 0;
    let rest = uint3(select(negative, ~cell, cell)) % size;
    return int3(select(negative, size - 1 - rest, rest));
}

uint probe_linear(int3 slot, int3 counts, uint cascade)
{
    return uint(slot.x + counts.x * (slot.y + counts.y * slot.z)) +
           cascade * uint(counts.x * counts.y * counts.z);
}

// Ecke der Kachel einer Probe in Texeln: Spalte x + nx·y, Zeile z + nz·Kaskade.
uint2 probe_tile(int3 slot, int3 counts, uint cascade, uint texels)
{
    return uint2(uint(slot.x + counts.x * slot.y), uint(slot.z) + uint(counts.z) * cascade) * texels;
}

// Lage einer Richtung in der Kachel einer Probe, in Texeln der ganzen Textur.
float2 probe_uv(int3 slot, int3 counts, uint cascade, uint texels, float3 direction)
{
    let tile = float2(probe_tile(slot, counts, cascade, texels));
    let inner = float(texels - 2);
    return tile + (octahedral_encode(direction) * 0.5 + 0.5) * inner + 1.0;
}

// Probes je Kaskade.
uint probes_in_cascade(ProbeGrid* grid)
{
    return grid.counts.x * grid.counts.y * grid.counts.z;
}

// Zelle der Welt, die der Platz slot (je Achse) in einer Kaskade gerade hält, und ihre Lage im
// Gitter der Kaskade (0 bis Zahl − 1 je Achse).
int3 probe_grid_index(ProbeCascade cascade, int3 slot, int3 counts)
{
    return probe_slot(slot - cascade.cell.xyz, counts);
}

// Bestrahlung aus einer Kaskade: rgb und Anteil der Probes mit Werten (0 bis 1).
float4 probe_cascade_irradiance(ProbeGrid* grid, uint k, float3 world, float3 n, float3 v)
{
    let cascade = grid.cascades[k];
    let spacing = cascade.origin.w;
    let counts = int3(grid.counts.xyz);
    let p = world + (n * grid.params.y + v * grid.params.z) * spacing;
    let local = (p - cascade.origin.xyz) / spacing;
    let base = clamp(int3(floor(local)), int3(0), counts - 2);
    let alpha = saturate(local - float3(base));
    let size_irradiance = float2(float(counts.x * counts.y), float(counts.z * int(grid.counts.w))) *
                          float(gi_irradiance_texels);
    let size_distance = float2(float(counts.x * counts.y), float(counts.z * int(grid.counts.w))) *
                        float(gi_distance_texels);
    let sampler = bindless_samplers[grid.textures.z];
    var sum = float3(0.0);
    var total = 0.0;
    var present = 0.0;
    for (uint i = 0; i < 8; ++i)
    {
        let offset = int3(int(i & 1), int((i >> 1) & 1), int((i >> 2) & 1));
        let index = base + offset;
        let cell = cascade.cell.xyz + index;
        let slot = probe_slot(cell, counts);
        let stored = grid.cells[probe_linear(slot, counts, k)];
        if (stored.w == 0 || any(stored.xyz != cell))
        {
            continue;
        }
        let corner = lerp(1.0 - alpha, alpha, float3(offset));
        let trilinear = corner.x * corner.y * corner.z;
        present += trilinear;

        let probe = cascade.origin.xyz + float3(index) * spacing;
        // Flächen, die von der Probe wegschauen, bekommen wenig von ihr.
        let to_probe = probe - world;
        let to_probe_length = length(to_probe);
        let facing = to_probe_length > 1e-4 ? dot(to_probe / to_probe_length, n) : 1.0;
        let wrap = (facing + 1.0) * 0.5;
        var weight = wrap * wrap + 0.2;

        // Sieht die Probe den Punkt? Tschebyschow gegen den Abstand zur nächsten Fläche.
        let to_point = p - probe;
        let distance = max(length(to_point), 1e-4);
        let direction = to_point / distance;
        let moments = bindless_textures[NonUniformResourceIndex(grid.textures.y)]
                          .SampleLevel(sampler,
                                       probe_uv(slot, counts, k, gi_distance_texels, direction) /
                                           size_distance,
                                       0.0)
                          .rg;
        if (distance > moments.x)
        {
            let variance = abs(moments.x * moments.x - moments.y);
            let d = distance - moments.x;
            let chebyshev = variance / (variance + d * d);
            weight *= max(chebyshev * chebyshev * chebyshev, 0.05);
        }
        // Sehr kleine Gewichte noch kleiner, damit Lecks verschwinden.
        weight = max(weight, 1e-6);
        if (weight < 0.2)
        {
            weight *= weight * weight * (1.0 / (0.2 * 0.2));
        }
        let irradiance = bindless_textures[NonUniformResourceIndex(grid.textures.x)].SampleLevel(
            sampler, probe_uv(slot, counts, k, gi_irradiance_texels, n) / size_irradiance, 0.0);
        // Alpha 0: Die Probe steckt in Geometrie und weiß nichts.
        weight *= trilinear * irradiance.a;
        // Mittel über die Wurzel: weichere Übergänge zwischen hellen und dunklen Probes.
        sum += sqrt(max(irradiance.rgb, float3(0.0))) * weight;
        total += weight;
    }
    if (total <= 1e-8)
    {
        return float4(0.0);
    }
    let mean = sum / total;
    return float4(mean * mean, saturate(present));
}

// Bestrahlung an world (relativ zur Kamera) mit Normale n: rgb wie eine Strahldichte, a wie sicher
// (0: keine Probe weiß etwas, dann gilt der Himmel). Die feinste Kaskade, die den Punkt enthält,
// zählt; zu ihrem Rand hin geht sie über zwei Zellen in die nächste über.
float4 probe_irradiance(Frame* frame, float3 world, float3 n)
{
    let grid = frame.probes;
    let counts = float3(grid.counts.xyz);
    let v = normalize(-world);
    var color = float3(0.0);
    var remaining = 1.0;
    for (uint k = 0; k < grid.counts.w && remaining > 1e-3; ++k)
    {
        let cascade = grid.cascades[k];
        let local = (world - cascade.origin.xyz) / cascade.origin.w;
        let low = min(local, counts - 1.0 - local);
        let edge = min(low.x, min(low.y, low.z));
        if (edge <= 0.0)
        {
            continue;
        }
        let sample = probe_cascade_irradiance(grid, k, world, n, v);
        let weight = saturate(edge * 0.5) * sample.a;
        color += sample.rgb * weight * remaining;
        remaining *= 1.0 - weight;
    }
    let confidence = 1.0 - remaining;
    return confidence > 1e-4 ? float4(color / confidence, confidence) : float4(0.0);
}
