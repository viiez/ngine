// Wind (NAT-02, R6.5, ADR 0060): ein Feld aus Richtung, Stärke und Böen, das Pflanzen biegt.
// Die Böen sind Wertrauschen in der Welt, das mit dem Wind zieht; der Renderer rastet seinen
// Versatz auf eine Periode des Rauschens ein (render::wind_frame()), damit f32 auch fern vom
// Ursprung reicht. Dieselben Rechnungen stehen in render::wind_gust() und render::wind_bend()
// für Tests ohne GPU. Braucht Frame aus scene.slang.

static const float wind_tau = 6.28318530718;
// Periode des Rauschens der Böen in Zellen (wie render::wind_cells).
static const int wind_cells = 8;

// Zufallswert 0 bis 1 einer Zelle des Rauschens.
float wind_hash(int2 cell)
{
    var h = uint(cell.x & (wind_cells - 1)) * 0x8DA6B343u ^ uint(cell.y & (wind_cells - 1)) * 0xD8163841u;
    h ^= h >> 13;
    h *= 0x5BD1E995u;
    h ^= h >> 15;
    return float(h & 0xFFFFu) / 65535.0;
}

// Wertrauschen 0 bis 1, periodisch mit wind_cells Zellen.
float wind_value_noise(float2 p)
{
    let base = floor(p);
    let f = p - base;
    let u = f * f * (3.0 - 2.0 * f);
    let c = int2(base);
    let a = wind_hash(c);
    let b = wind_hash(c + int2(1, 0));
    let d = wind_hash(c + int2(0, 1));
    let e = wind_hash(c + int2(1, 1));
    return lerp(lerp(a, b, u.x), lerp(d, e, u.x), u.y);
}

// Stärke der Böen 0 bis 1 an einer Stelle des Felds (zwei Lagen).
float wind_gust(float2 p)
{
    return wind_value_noise(p) * 0.65 + wind_value_noise(p * 2.0 + float2(3.0, 5.0)) * 0.35;
}

// Biegung an der Spitze einer Pflanze in Metern je Meter Ausschlag (sway), waagerecht (x, z).
// root kamerarelativ; phase 0 bis 1 je Pflanze; previous: Zeit und Feld des letzten Frames.
float2 wind_bend(Frame* frame, float3 root, float phase, bool previous)
{
    let w = frame.wind;
    if (w.z <= 0.0)
    {
        return float2(0.0, 0.0);
    }
    let n = previous ? frame.wind_previous : frame.wind_noise;
    let gust = wind_gust((root.xz + n.xy) * frame.wind_noise.z);
    // Mittel w.z, Böen heben und senken um den Anteil w.w.
    let strength = w.z * (1.0 - w.w + 2.0 * w.w * gust);
    // Flattern: zwei Schwingungen, deren Frequenzen ein Vielfaches von 1/600 Hz sind (die Zeit
    // rastet alle 600 s ein).
    let t = n.w;
    let flutter = sin(wind_tau * (t * 0.5 + phase)) * 0.22 + sin(wind_tau * (t * 1.25 + phase * 3.0)) * 0.1;
    let across = float2(-w.y, w.x);
    return w.xy * (strength * (1.0 + flutter)) + across * (strength * flutter * 0.6);
}

// Versatz eines Punkts einer Pflanze im Wind: params x Ausschlag der Spitze in Metern (bei 10
// m/s), y Höhe der Pflanze in Einheiten von local_y, z Phase; der Punkt biegt mit dem Quadrat seiner
// Höhe. Er sinkt dabei etwas, damit die Pflanze nicht länger wird.
float3 wind_offset(Frame* frame, float4 params, float3 root, float local_y, bool previous)
{
    let h = saturate(local_y / max(params.y, 1e-3));
    let d = wind_bend(frame, root, params.z, previous) * (params.x * h * h);
    return float3(d.x, -dot(d, d) * 0.5 / max(params.y, 0.1), d.y);
}
