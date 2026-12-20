// Linsenreflexe (Lens Flare) nach dem Bloom (R6.8, REND-24, ADR 0063), wie der bildbasierte Lens
// Flare in Unreal und der Screen Space Lens Flare in Unitys HDRP: Die hellen Stellen einer Stufe
// des Bloom (ein Viertel der Größe) erscheinen als um die Bildmitte skalierte, meist
// gespiegelte Kopien (Geister) und als schwacher Ring, mit leichtem Farbversatz. Nur was nach der
// Belichtung über der Schwelle liegt zählt, und davon höchstens cap: Ein Feuer direkt vor der
// Kamera füllt das Bild sonst mit Reflexen. Das Ergebnis addiert tonemap.slang auf das HDR-Bild,
// zusammen mit dem Linsenschmutz.

#include "bindless.slang"

// Wie render::detail::FlarePush (48 Bytes).
struct FlarePush
{
    // Zustand der automatischen Belichtung (x: Faktor), gilt nur mit auto_exposure; der Zeiger ist
    // immer gültig.
    float4* exposure_state;
    // Bindlose Indizes: Stufe des Bloom, Ziel (Storage), Sampler
    uint source;
    uint target;
    uint sampler;
    uint auto_exposure;
    uint2 size;
    // Faktor auf das Bild (Kamera), Schwelle und größter Anteil darüber (beide nach der
    // Belichtung), Zahl der Geister
    float exposure;
    float threshold;
    float cap;
    uint ghosts;
};

[[vk::push_constant]]
ConstantBuffer<FlarePush> push;

// Radius des Rings (Anteil der Bildhöhe), Versatz der Farben (Anteil des Bilds) und Anteil des
// Lichts über der Schwelle, der als Reflex erscheint (abgestimmt auf dem Spielplatz bei Tag und
// Nacht, auch mit dem Feuer direkt vor der Kamera).
static const float halo_radius = 0.42;
static const float dispersion = 0.004;
static const float strength = 0.18;

// Was nach der Belichtung über der Schwelle liegt, höchstens cap (nach Helligkeit, die Farbe
// bleibt), in Einheiten der Szene. Außerhalb des Bilds nichts, zum Rand hin weich.
float3 bright(float2 uv, float exposure)
{
    let edge = smoothstep(0.0, 0.08, uv) * smoothstep(1.0, 0.92, uv);
    let inside = edge.x * edge.y;
    if (inside <= 0.0)
    {
        return float3(0.0, 0.0, 0.0);
    }
    let color = sample_texture_level(push.source, push.sampler, uv).rgb * exposure;
    var excess = max(color - push.threshold, 0.0);
    let luminance = dot(excess, float3(0.2126, 0.7152, 0.0722));
    if (luminance > push.cap)
    {
        excess *= push.cap / luminance;
    }
    // Halb entsättigt: Die Farbe eines Reflexes kommt mehr von der Vergütung der Linse als von der
    // Quelle, und ein oranges Feuer kippt im Tone Mapping sonst ins Rote.
    excess = lerp(excess, float3(min(luminance, push.cap)), 0.5);
    return excess * inside / exposure;
}

// Rot, Grün und Blau entlang der Richtung zur Mitte leicht gegeneinander versetzt.
float3 dispersed(float2 uv, float2 direction, float exposure)
{
    let shift = direction * dispersion;
    return float3(bright(uv - shift, exposure).r, bright(uv, exposure).g,
                  bright(uv + shift, exposure).b);
}

// Faktor eines Geists (wie render::lens_flare_scale()): negativ gespiegelt, |Faktor| ≥ 1 kleiner
// als die Quelle und näher an der Mitte.
float ghost_scale(uint index)
{
    switch (index % 5)
    {
    case 0: return -1.0;
    case 1: return -1.6;
    case 2: return -2.7;
    case 3: return 1.8;
    default: return 3.5;
    }
}

// Farbe und Stärke eines Geists: wie die Vergütung einer Linse mal bläulich, mal warm, nicht
// gesättigt (gesättigte Geister kippen im Tone Mapping ins Rote).
float3 ghost_tint(uint index)
{
    switch (index % 5)
    {
    case 0: return float3(0.9, 0.8, 0.7) * 0.6;
    case 1: return float3(0.7, 0.85, 1.0) * 0.8;
    case 2: return float3(0.85, 1.0, 0.8) * 1.0;
    case 3: return float3(1.0, 0.8, 0.9) * 0.7;
    default: return float3(0.8, 0.9, 1.0) * 1.0;
    }
}

[shader("compute")]
[numthreads(8, 8, 1)]
void flare_main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= push.size.x || id.y >= push.size.y)
    {
        return;
    }
    var exposure = push.exposure;
    if (push.auto_exposure != 0)
    {
        exposure *= push.exposure_state[0].x;
    }
    exposure = max(exposure, 1.0e-6);

    let uv = (float2(id.xy) + 0.5) / float2(push.size);
    let from_center = uv - 0.5;
    // Richtung von der Mitte, rund im Bild (Seitenverhältnis), in Einheiten des Bilds.
    let aspect = float2(float(push.size.x) / float(push.size.y), 1.0);
    let reach = length(from_center * aspect);
    let direction = reach > 1.0e-4 ? from_center / reach : float2(0.0, 0.0);

    var flare = float3(0.0, 0.0, 0.0);
    for (uint i = 0; i < push.ghosts; ++i)
    {
        let at = 0.5 + from_center * ghost_scale(i);
        flare += dispersed(at, direction, exposure) * ghost_tint(i);
    }
    // Ring: Eine helle Stelle nahe der Mitte erscheint auf einem Kreis um sie, weiter außen als
    // Bogen auf der anderen Seite; zum Rand des Bilds hin schwächer.
    let halo_at = 0.5 - from_center + direction * halo_radius;
    let halo_weight = pow(saturate(1.0 - length(0.5 - halo_at) / 0.70710678), 5.0);
    flare += dispersed(halo_at, direction, exposure) * halo_weight * float3(1.0, 0.85, 0.7) * 0.15;

    storage_texture(push.target)[id.xy] = float4(flare * strength, 1.0);
}
