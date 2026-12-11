// Automatische Belichtung (R6.2, REND-11): Ein Histogramm der Helligkeit des geglätteten Bilds
// (log2, 256 Fächer), daraus das Mittel ohne die dunkelsten und hellsten Anteile. Die Belichtung
// strebt auf eine mittlere Helligkeit zu (key, mit der Korrektur der Kamera), begrenzt auf die
// Grenzen der Szene in Blendenstufen (EV), und folgt mit einer Zeitkonstante. Das Ergebnis bleibt
// in einem Puffer auf der GPU; das Tone Mapping liest es dort.

#include "bindless.slang"

static const uint bins = 256;

// Wie render::detail::ExposurePush (64 Bytes).
struct ExposurePush
{
    // 256 Zähler; Zustand: x Belichtung, y mittlere Helligkeit, z gültig, w Ziel
    uint* histogram;
    float4* state;
    uint2 size;
    uint source;
    // Bereich des Histogramms in log2: Anfang und Breite
    float log_min;
    float log_range;
    // Grenzen der Belichtung als Faktor, Anteil der Anpassung in diesem Frame
    float exposure_min;
    float exposure_max;
    float adapt;
    // Anteile, die unten und oben nicht zählen (oben: bis zu diesem Anteil zählt es)
    float low_percent;
    float high_percent;
    // Mittlere Helligkeit, auf die die Belichtung zielt
    float key;
    uint reserved;
};

[[vk::push_constant]]
ConstantBuffer<ExposurePush> push;

groupshared uint local_bins[bins];

[shader("compute")]
[numthreads(16, 16, 1)]
void histogram_main(uint3 id : SV_DispatchThreadID, uint index : SV_GroupIndex)
{
    local_bins[index] = 0;
    GroupMemoryBarrierWithGroupSync();
    if (id.x < push.size.x && id.y < push.size.y)
    {
        let c = bindless_textures[NonUniformResourceIndex(push.source)].Load(int3(id.xy, 0)).rgb;
        let luma = dot(c, float3(0.2126, 0.7152, 0.0722));
        // Fach 0 für fast Schwarz; der Rest gleichmäßig in log2.
        uint bin = 0;
        if (luma > exp2(push.log_min))
        {
            let t = saturate((log2(luma) - push.log_min) / push.log_range);
            bin = uint(t * 254.0 + 1.0);
        }
        InterlockedAdd(local_bins[bin], 1);
    }
    GroupMemoryBarrierWithGroupSync();
    if (local_bins[index] != 0)
    {
        InterlockedAdd(push.histogram[index], local_bins[index]);
    }
}

groupshared uint counts[bins];

[shader("compute")]
[numthreads(256, 1, 1)]
void average_main(uint index : SV_GroupIndex)
{
    counts[index] = push.histogram[index];
    GroupMemoryBarrierWithGroupSync();
    if (index != 0)
    {
        return;
    }
    // Fach 0 (Schwarz) zählt mit, damit dunkle Bilder dunkel bleiben, steht aber am unteren Ende.
    uint total = 0;
    for (uint i = 0; i < bins; ++i)
    {
        total += counts[i];
    }
    let skip_low = float(total) * push.low_percent;
    let keep_high = float(total) * push.high_percent;
    var seen = 0.0;
    var sum = 0.0;
    var weight = 0.0;
    for (uint i = 0; i < bins; ++i)
    {
        let count = float(counts[i]);
        // Anteil dieses Fachs zwischen den beiden Grenzen.
        let begin = max(seen, skip_low);
        let end = min(seen + count, keep_high);
        seen += count;
        if (end <= begin)
        {
            continue;
        }
        let log_luma = i == 0 ? push.log_min
                              : push.log_min + (float(i) - 0.5) / 254.0 * push.log_range;
        sum += log_luma * (end - begin);
        weight += end - begin;
    }
    let average = weight > 0.0 ? exp2(sum / weight) : push.key;
    let target = clamp(push.key / max(average, 1e-6), push.exposure_min, push.exposure_max);
    var state = push.state[0];
    // Belichtung in log2 anpassen: gleich schnell heller wie dunkler.
    let current = state.z > 0.5 ? state.x : target;
    let adapted = exp2(lerp(log2(current), log2(target), push.adapt));
    push.state[0] = float4(adapted, average, 1.0, target);
}
