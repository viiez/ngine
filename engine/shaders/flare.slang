// Linsenreflexe (Lens Flare) nach dem Bloom (R6.8, REND-24, ADR 0063): Helle Stellen einer Stufe
// des Bloom (ein Viertel der Größe) spiegeln sich als Geisterbilder durch die Bildmitte und als
// Ring um sie, mit leichtem Farbversatz wie in einer echten Linse (nach John Chapman, „Pseudo
// Lens Flare“). Das Ergebnis addiert tonemap.slang auf das HDR-Bild, zusammen mit dem
// Linsenschmutz.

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
    // Faktor auf das Bild (Kamera), Schwelle nach der Belichtung, Zahl und Abstand der Geister
    float exposure;
    float threshold;
    uint ghosts;
    float spacing;
};

[[vk::push_constant]]
ConstantBuffer<FlarePush> push;

// Abstand einer Ecke von der Mitte (in Einheiten des Bilds).
static const float corner = 0.70710678;
// Radius des Rings (Anteil der Bildhöhe), Versatz der Farben (Anteil des Bilds) und Anteil des
// Lichts über der Schwelle, der als Reflex erscheint (abgestimmt auf dem Spielplatz bei Tag und
// Nacht).
static const float halo_radius = 0.42;
static const float dispersion = 0.006;
static const float strength = 0.2;

// Was nach der Belichtung über der Schwelle liegt, in Einheiten der Szene.
float3 bright(float2 uv, float threshold)
{
    let color = sample_texture_level(push.source, push.sampler, uv).rgb;
    return max(color - threshold, 0.0);
}

// Rot, Grün und Blau entlang der Richtung zur Mitte leicht gegeneinander versetzt.
float3 dispersed(float2 uv, float2 direction, float threshold)
{
    let shift = direction * dispersion;
    return float3(bright(frac(uv - shift), threshold).r, bright(uv, threshold).g,
                  bright(frac(uv + shift), threshold).b);
}

// Farbe eines Geists: wie die Vergütung einer Linse mal bläulich, mal warm.
float3 ghost_tint(uint index)
{
    switch (index % 4)
    {
    case 0: return float3(1.0, 0.85, 0.65);
    case 1: return float3(0.55, 0.8, 1.0);
    case 2: return float3(0.8, 1.0, 0.7);
    default: return float3(1.0, 0.65, 0.85);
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
    // max(c · e − s, 0) / e: die Schwelle in Einheiten der Szene.
    let threshold = push.threshold / max(exposure, 1.0e-6);

    let uv = (float2(id.xy) + 0.5) / float2(push.size);
    // Ein Pixel sieht, was an der durch die Mitte gespiegelten Stelle hell ist, und weiter auf
    // der Geraden zur Mitte (wie render::lens_flare_ghost()).
    let flipped = 1.0 - uv;
    let to_center = 0.5 - flipped;
    // Richtung zur Mitte, rund im Bild (Seitenverhältnis), zurück in Einheiten des Bilds.
    let aspect = float2(float(push.size.x) / float(push.size.y), 1.0);
    let reach = length(to_center * aspect);
    let direction = reach > 1.0e-4 ? to_center / reach : float2(0.0, 0.0);

    var flare = float3(0.0, 0.0, 0.0);
    for (uint i = 0; i < push.ghosts; ++i)
    {
        let at = frac(flipped + to_center * push.spacing * float(i));
        // Geister nahe der Mitte hell, zum Rand hin aus.
        let weight = pow(saturate(1.0 - length(0.5 - at) / corner), 10.0);
        flare += dispersed(at, direction, threshold) * weight * ghost_tint(i);
    }
    // Ring: Eine helle Stelle in der Mitte erscheint auf einem Kreis um sie, eine am Rand als Bogen.
    let halo_at = frac(flipped + direction * halo_radius);
    let halo_weight = pow(saturate(1.0 - length(0.5 - halo_at) / corner), 5.0);
    flare += dispersed(halo_at, direction, threshold) * halo_weight * float3(1.0, 0.8, 0.65) * 0.3;

    storage_texture(push.target)[id.xy] = float4(flare * strength, 1.0);
}
