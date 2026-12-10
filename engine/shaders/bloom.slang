// Bloom (R6.2, REND-11): Eine Kette immer halb so großer Bilder aus dem geglätteten HDR-Bild
// (13 Abtastungen je Texel nach Jimenez 2014, auf der ersten Stufe gewichtet nach Karis gegen
// flackernde Glanzpunkte), danach zurück nach oben: Jede Stufe mischt sich mit der vergrößerten
// nächstkleineren (Zeltfilter 3 × 3). Ohne Schwelle: Helles strahlt mehr, weil es mehr Licht hat.
// Das Tone Mapping mischt die oberste Stufe mit einem kleinen Anteil zum Bild.

#include "bindless.slang"

// Wie render::detail::BloomPush (32 Bytes).
struct BloomPush
{
    // Quelle (sampled_index), zweite Quelle beim Hochrechnen (die Stufe selbst), Ziel (Storage)
    uint source;
    uint detail;
    uint target;
    uint sampler;
    // Größe des Ziels
    uint2 size;
    // Abwärts: 1 auf der ersten Stufe (Karis). Aufwärts: Anteil der kleineren Stufe
    uint first;
    float scatter;
};

[[vk::push_constant]]
ConstantBuffer<BloomPush> push;

float3 tap(uint texture, float2 uv)
{
    let c = sample_texture_level(texture, push.sampler, uv).rgb;
    // Ein NaN im Bild würde über alle Stufen zu einem großen Fleck (ohne TAA liest der Bloom das
    // Bild des Vorwärts-Passes direkt).
    return select(isnan(c) || isinf(c), float3(0.0), c);
}

float karis(float3 c)
{
    let luma = dot(c, float3(0.2126, 0.7152, 0.0722));
    return 1.0 / (1.0 + luma);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void downsample_main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= push.size.x || id.y >= push.size.y)
    {
        return;
    }
    let texel = 1.0 / float2(push.size * 2);
    let uv = (float2(id.xy) + 0.5) / float2(push.size);
    let a = tap(push.source, uv + texel * float2(-2.0, -2.0));
    let b = tap(push.source, uv + texel * float2(0.0, -2.0));
    let c = tap(push.source, uv + texel * float2(2.0, -2.0));
    let d = tap(push.source, uv + texel * float2(-2.0, 0.0));
    let e = tap(push.source, uv);
    let f = tap(push.source, uv + texel * float2(2.0, 0.0));
    let g = tap(push.source, uv + texel * float2(-2.0, 2.0));
    let h = tap(push.source, uv + texel * float2(0.0, 2.0));
    let i = tap(push.source, uv + texel * float2(2.0, 2.0));
    let j = tap(push.source, uv + texel * float2(-1.0, -1.0));
    let k = tap(push.source, uv + texel * float2(1.0, -1.0));
    let l = tap(push.source, uv + texel * float2(-1.0, 1.0));
    let m = tap(push.source, uv + texel * float2(1.0, 1.0));

    float3 result;
    if (push.first != 0)
    {
        // Fünf Gruppen zu vier Abtastungen, jede nach ihrer Helligkeit gewichtet.
        let g0 = (j + k + l + m) * 0.25;
        let g1 = (a + b + d + e) * 0.25;
        let g2 = (b + c + e + f) * 0.25;
        let g3 = (d + e + g + h) * 0.25;
        let g4 = (e + f + h + i) * 0.25;
        let w0 = karis(g0) * 0.5;
        let w1 = karis(g1) * 0.125;
        let w2 = karis(g2) * 0.125;
        let w3 = karis(g3) * 0.125;
        let w4 = karis(g4) * 0.125;
        result = (g0 * w0 + g1 * w1 + g2 * w2 + g3 * w3 + g4 * w4) / (w0 + w1 + w2 + w3 + w4);
    }
    else
    {
        result = e * 0.125 + (a + c + g + i) * 0.03125 + (b + d + f + h) * 0.0625 +
                 (j + k + l + m) * 0.125;
    }
    storage_texture(push.target)[id.xy] = float4(max(result, 0.0), 1.0);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void upsample_main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= push.size.x || id.y >= push.size.y)
    {
        return;
    }
    let texel = 1.0 / float2(push.size);
    let uv = (float2(id.xy) + 0.5) / float2(push.size);
    // Zeltfilter über die kleinere Stufe.
    var low = tap(push.source, uv) * 4.0;
    low += (tap(push.source, uv + texel * float2(-1.0, 0.0)) +
            tap(push.source, uv + texel * float2(1.0, 0.0)) +
            tap(push.source, uv + texel * float2(0.0, -1.0)) +
            tap(push.source, uv + texel * float2(0.0, 1.0))) *
           2.0;
    low += tap(push.source, uv + texel * float2(-1.0, -1.0)) +
           tap(push.source, uv + texel * float2(1.0, -1.0)) +
           tap(push.source, uv + texel * float2(-1.0, 1.0)) +
           tap(push.source, uv + texel * float2(1.0, 1.0));
    low /= 16.0;
    let high = bindless_textures[NonUniformResourceIndex(push.detail)].Load(int3(id.xy, 0)).rgb;
    storage_texture(push.target)[id.xy] = float4(lerp(high, low, push.scatter), 1.0);
}
