// GPU-Partikel (R6.8, REND-21, ADR 0063). Jeder Emitter hat einen festen Bereich im Puffer der
// Partikel und schreibt neue Partikel reihum hinein. Ein Bild läuft so:
//   clear_main     Fächer der Sortierung und Zähler leeren
//   simulate_main  je Emitter: neue Partikel anlegen, alle bewegen, beleuchten (Sonne, Lichter der
//                  Zelle, Himmel) und Nebel davor rechnen; lebende kommen mit ihrem Fach der Tiefe
//                  in eine Liste
//   prefix_main    Anfang jedes Fachs (fern zuerst) und der Befehl zum Zeichnen
//   scatter_main   Liste nach Fächern sortiert
//   vertex_main    vier Ecken je Partikel zur Kamera gedreht (Funken entlang der Bewegung)
//   fragment_main  Bild aus dem Flipbook, weich vor Flächen, vormultipliziertes Alpha
// Zufall und Zeitpunkte kommen aus der Zeit der Welt und dem Emitter (render::particle_random()),
// so rechnen alle Clients dieselben Partikel.

#include "scene.slang"

// Wie render::detail::GpuParticle (96 Bytes).
struct Particle
{
    // xyz: Lage relativ zum Anker der Instanzen, w: Alter in Sekunden
    float4 position_age;
    // xyz: Geschwindigkeit (m/s), w: Lebensdauer (0: frei)
    float4 velocity_life;
    // x: Faktor auf die Größe, y: Drehung, z: Drehgeschwindigkeit, w: Emitter (Bits eines uint)
    float4 params;
    // rgb: Licht am Partikel (wie eine Strahldichte auf weißem Grund), w: frei
    float4 light;
    // rgb: Durchlässigkeit von Luftperspektive und Nebel bis zur Kamera, w: frei
    float4 fog_scale;
    // rgb: Licht, das Luftperspektive und Nebel davor streuen, w: frei
    float4 fog_add;
};

// Wie render::detail::GpuEmitter (160 Bytes).
struct Emitter
{
    // xyz: Lage relativ zum Anker, w: Radius der Kugel, in der Partikel entstehen
    float4 position;
    // xyz: Richtung (+y des Emitters), w: halber Öffnungswinkel
    float4 axis;
    // x: Geschwindigkeit, y: ihre Streuung, z: Schwerkraft (m/s², nach unten), w: Luftwiderstand
    float4 motion;
    // x: Lebensdauer, y: ihre Streuung, z: Anteil des Winds, w: Unruhe (m/s)
    float4 life;
    // x: Größe am Anfang, y: am Ende, z: Drehgeschwindigkeit, w: Abstand für weiches Ausblenden
    float4 size;
    // rgb, a: Farbe und Deckung am Anfang und am Ende
    float4 color_start;
    float4 color_end;
    // x: Selbstleuchten, y: Einblenden, z: Ausblenden (Anteile des Lebens), w: Form (Kachel)
    float4 look;
    // x: erster Platz, y: Zahl der Plätze, z: erster neuer Platz (im Bereich), w: neue Partikel
    uint4 range;
    // x: Seed, y: Nummer des ersten neuen Partikels, z: Schalter, w: davon aus dem Ausbruch
    uint4 seed;
};

static const uint emitter_additive = 1;
static const uint emitter_stretch = 2;
static const uint emitter_fresh = 4;

static const uint sort_bins = 1024;
// Plätze am Anfang des Sortierpuffers: Fächer, Zahl der lebenden, frei.
static const uint sort_header = sort_bins + 4;
static const float particle_near = 0.05;
static const float particle_far = 2000.0;
static const uint flipbook_columns = 4;
static const uint flipbook_frames = 16;
static const uint particle_shapes = 5;

// Wie render::detail::ParticlePush (96 Bytes).
struct ParticlePush
{
    Frame* frame;
    Particle* particles;
    Emitter* emitters;
    // Fächer, Zähler, Liste (capacity Einträge) und sortierte Plätze (capacity)
    uint* sort;
    // DrawIndexedCommand (5 Wörter), ab Wort 8 die Zahl der Befehle
    uint* command;
    // Emitter dieses Aufrufs, Plätze im Puffer
    uint emitter;
    uint capacity;
    // Zeit seit dem letzten Bild (s), Atlas der Flipbooks, Sampler, Tiefe der Szene
    float dt;
    uint atlas;
    uint sampler;
    uint depth;
    // xyz: Sprung des Ankers (wird zu allen Lagen addiert), w: Zeit der Welt (s, auf eine Stunde
    // gekürzt)
    float4 shift;
    // xy: Größe der Szene, z: nahe Ebene als Bits, w: Schalter (1: weich)
    uint4 view;
};

[[vk::push_constant]]
ConstantBuffer<ParticlePush> push;

#include "lighting.slang"

// --- Zufall (wie render::particle_random()) --------------------------------------------------

uint hash32(uint x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float particle_random(uint seed, uint index)
{
    return float(hash32(seed ^ hash32(index)) >> 8) * (1.0 / 16777216.0);
}

// Fach der Tiefe, das fernste zuerst (wie render::particle_depth_bin()).
uint depth_bin(float view_depth)
{
    if (!(view_depth > particle_near))
    {
        return sort_bins - 1;
    }
    let t = log(view_depth / particle_near) / log(particle_far / particle_near);
    let step = uint(clamp(t, 0.0, 0.999999) * float(sort_bins));
    return sort_bins - 1 - min(step, sort_bins - 1);
}

float3 orthogonal(float3 v)
{
    return abs(v.y) < 0.99 ? normalize(cross(v, float3(0.0, 1.0, 0.0)))
                           : normalize(cross(v, float3(1.0, 0.0, 0.0)));
}

// --- Leeren -------------------------------------------------------------------------------------

[shader("compute")]
[numthreads(64, 1, 1)]
void clear_main(uint3 id : SV_DispatchThreadID)
{
    if (id.x < sort_header)
    {
        push.sort[id.x] = 0;
    }
}

// --- Simulation ---------------------------------------------------------------------------------

// Licht, das ein Partikel am Punkt world (kamerarelativ) zur Kamera streut: Sonne mit Schatten,
// Lichter der Zelle (mit Maske und Schatten), Himmel. Wie eine weiße, raue Fläche, die jedem Licht
// zugewandt ist.
float3 particle_light(float3 world, float2 pixel, float view_depth)
{
    let frame = push.frame;
    var cascade = cascade_count;
    let sun = frame.sun_direction.xyz;
    var light = frame.sun_color.rgb * sun_shadow(world, float3(0.0), sun, view_depth, cascade) / pi;
    light += (hemisphere(float3(0.0, 1.0, 0.0)) + hemisphere(float3(0.0, -1.0, 0.0))) * 0.5;

    let grid = frame.cluster_grid;
    let all = (grid.w & clusters_on) == 0;
    let cell = all ? 0 : cluster_of(pixel, view_depth);
    let count = all ? frame.options.x : cluster_words * 32;
    for (uint i = 0; i < count; ++i)
    {
        if (!all)
        {
            let word = frame.cluster_masks[cell * cluster_words + i / 32];
            if ((word & (1u << (i % 32))) == 0)
            {
                if (word == 0)
                {
                    i = (i / 32) * 32 + 31;
                }
                continue;
            }
        }
        let l = frame.lights[i];
        let type = uint(l.color_type.w + 0.5);
        if (type == 0)
        {
            light += l.color_type.rgb / pi;
            continue;
        }
        let to_light = l.position_range.xyz - world;
        let d2 = max(dot(to_light, to_light), 0.04);
        let distance = sqrt(d2);
        let dir = to_light / distance;
        var attenuation = 1.0 / d2;
        let range = l.position_range.w;
        if (range > 0.0)
        {
            let ratio2 = d2 / (range * range);
            let window = saturate(1.0 - ratio2 * ratio2);
            attenuation *= window * window;
        }
        if (type == 2)
        {
            let cone = saturate(dot(l.direction.xyz, -dir) * l.spot.x + l.spot.y);
            attenuation *= cone * cone;
        }
        if (attenuation <= 0.0)
        {
            continue;
        }
        if (l.spot.z >= 0.0 && frame.local_shadows.x != no_texture)
        {
            var view = uint(l.spot.z + 0.5);
            if (type == 1)
            {
                view += cube_face(-dir);
            }
            attenuation *= local_shadow(view, world, float3(0.0), 1.0, distance);
        }
        light += l.color_type.rgb * light_mask(l, dir) * attenuation / pi;
    }
    return light;
}

// Lage eines kamerarelativen Punkts im Bild (Pixel) und seine Tiefe; false hinter der Kamera.
bool project(float3 world, out float2 pixel, out float view_depth)
{
    let frame = push.frame;
    let vp = frame.view_projection;
    let p = float4(world, 1.0);
    let clip = float4(dot(vp[0], p), dot(vp[1], p), dot(vp[2], p), dot(vp[3], p));
    view_depth = dot(world, frame.camera_forward.xyz);
    if (clip.w <= 1e-4)
    {
        pixel = float2(0.0);
        return false;
    }
    let ndc = clip.xy / clip.w;
    pixel = float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5) * float2(push.view.xy);
    return true;
}

// Ein neues Partikel: Kegel um die Achse, Kugel um den Emitter, Lebensdauer und Größe gestreut.
Particle spawn(Emitter e, uint serial, uint emitter_index)
{
    let seed = e.seed.x;
    let base = serial * 8u;
    let r = float4(particle_random(seed, base), particle_random(seed, base + 1u),
                   particle_random(seed, base + 2u), particle_random(seed, base + 3u));
    let q = float4(particle_random(seed, base + 4u), particle_random(seed, base + 5u),
                   particle_random(seed, base + 6u), particle_random(seed, base + 7u));
    let axis = e.axis.xyz;
    let right = orthogonal(axis);
    let up = cross(axis, right);
    let cos_theta = 1.0 - r.x * (1.0 - cos(e.axis.w));
    let sin_theta = sqrt(max(1.0 - cos_theta * cos_theta, 0.0));
    let phi = r.y * 2.0 * pi;
    let direction = axis * cos_theta + (right * cos(phi) + up * sin(phi)) * sin_theta;
    // Punkt in der Kugel: Richtung aus zwei Zufallszahlen, Abstand mit der dritten Wurzel.
    let z = q.x * 2.0 - 1.0;
    let a = q.y * 2.0 * pi;
    let ring = sqrt(max(1.0 - z * z, 0.0));
    let offset = float3(ring * cos(a), z, ring * sin(a)) * e.position.w * pow(r.z, 1.0 / 3.0);
    let speed = e.motion.x * (1.0 + e.motion.y * (r.w * 2.0 - 1.0));

    Particle p;
    // Über das Bild verteilt entstanden: Ein Teil des Bilds ist schon vergangen.
    let age = q.z * push.dt;
    p.position_age = float4(e.position.xyz + offset + direction * speed * age, age);
    p.velocity_life = float4(direction * speed, max(e.life.x * (1.0 - e.life.y * q.w), 0.01));
    p.params = float4(0.75 + 0.5 * particle_random(seed, base + 8u),
                      particle_random(seed, base + 9u) * 2.0 * pi,
                      e.size.z * (particle_random(seed, base + 10u) * 2.0 - 1.0),
                      asfloat(emitter_index));
    p.light = float4(0.0);
    p.fog_scale = float4(1.0);
    p.fog_add = float4(0.0);
    return p;
}

[shader("compute")]
[numthreads(64, 1, 1)]
void simulate_main(uint3 id : SV_DispatchThreadID)
{
    let e = push.emitters[push.emitter];
    let count = e.range.y;
    if (id.x >= count)
    {
        return;
    }
    let slot = e.range.x + id.x;
    let k = (id.x + count - e.range.z) % count;
    var p = push.particles[slot];
    let dt = push.dt;
    if (k < e.range.w)
    {
        // Ausbruch zuerst, dann die Partikel aus der Rate, nummeriert nach der Zeit der Welt.
        let serial = k < e.seed.w ? (0x80000000u | (e.seed.y + k)) : (e.seed.y + k - e.seed.w);
        p = spawn(e, serial, push.emitter);
    }
    else if ((e.seed.z & emitter_fresh) != 0)
    {
        // Neuer Bereich: alte Partikel eines anderen Emitters sind ungültig.
        p.velocity_life.w = 0.0;
    }
    else if (p.velocity_life.w > 0.0)
    {
        p.position_age.xyz += push.shift.xyz;
        var v = p.velocity_life.xyz;
        // Luft: Wind der Welt und Wirbel; der Widerstand zieht die Geschwindigkeit dorthin.
        let frame = push.frame;
        let wind = float3(frame.wind.x, 0.0, frame.wind.y) * frame.wind.z * 10.0 * e.life.z;
        let x = p.position_age.xyz * 0.7 + float3(push.shift.w * 0.6);
        let seed = float(e.seed.x & 1023u);
        let swirl = float3(sin(x.y * 1.3 + x.z * 0.7 + seed), sin(x.z * 1.1 + x.x * 0.9 + seed * 1.7),
                           sin(x.x * 1.2 + x.y * 0.8 + seed * 2.3)) * e.life.w;
        let air = wind + swirl;
        v = air + (v - air) * exp(-e.motion.w * dt);
        v.y -= e.motion.z * dt;
        p.velocity_life.xyz = v;
        p.position_age.xyz += v * dt;
        p.position_age.w += dt;
        if (p.position_age.w >= p.velocity_life.w)
        {
            p.velocity_life.w = 0.0;
        }
    }
    if (p.velocity_life.w > 0.0)
    {
        p.params.w = asfloat(push.emitter);
        // Licht und Nebel am Partikel, einmal je Bild statt je Pixel.
        let world = p.position_age.xyz + push.frame.anchor_offset.xyz;
        float2 pixel;
        float view_depth;
        if (project(world, pixel, view_depth))
        {
            let clamped = clamp(pixel, float2(0.0), float2(push.view.xy) - 1.0);
            p.light = float4(particle_light(world, clamped, view_depth), 0.0);
            let none = apply_atmosphere(push.frame, float3(0.0), world, clamped);
            let full = apply_atmosphere(push.frame, float3(1.0), world, clamped);
            p.fog_add = float4(none, 0.0);
            p.fog_scale = float4(full - none, 0.0);
            let bin = depth_bin(view_depth);
            InterlockedAdd(push.sort[bin], 1u);
            uint index;
            InterlockedAdd(push.sort[sort_bins], 1u, index);
            push.sort[sort_header + index] = (bin << 22) | slot;
        }
    }
    push.particles[slot] = p;
}

// --- Sortieren ----------------------------------------------------------------------------------

// Ein Thread: Anfang jedes Fachs und der Befehl zum Zeichnen (sechs Indizes je Partikel).
[shader("compute")]
[numthreads(1, 1, 1)]
void prefix_main(uint3 id : SV_DispatchThreadID)
{
    var sum = 0u;
    for (uint bin = 0; bin < sort_bins; ++bin)
    {
        let count = push.sort[bin];
        push.sort[bin] = sum;
        sum += count;
    }
    let alive = min(push.sort[sort_bins], push.capacity);
    push.command[0] = alive * 6u;
    push.command[1] = 1u;
    push.command[2] = 0u;
    push.command[3] = 0u;
    push.command[4] = 0u;
    push.command[8] = 1u;
}

[shader("compute")]
[numthreads(64, 1, 1)]
void scatter_main(uint3 id : SV_DispatchThreadID)
{
    let alive = min(push.sort[sort_bins], push.capacity);
    if (id.x >= alive)
    {
        return;
    }
    let entry = push.sort[sort_header + id.x];
    uint at;
    InterlockedAdd(push.sort[entry >> 22], 1u, at);
    push.sort[sort_header + push.capacity + at] = entry & 0x3FFFFFu;
}

// --- Zeichnen -----------------------------------------------------------------------------------

struct VertexOutput
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    // Farbe vor dem Nebel (Licht mal Farbe plus Selbstleuchten), Deckung
    float4 color : COLOR0;
    float3 fog_scale : COLOR1;
    float3 fog_add : COLOR2;
    // x: Tiefe entlang der Blickrichtung, y: Abstand für weiches Ausblenden, z: 1 wenn additiv
    float3 depth : TEXCOORD1;
};

[shader("vertex")]
VertexOutput vertex_main(uint vertex_id : SV_VertexID)
{
    let frame = push.frame;
    let slot = push.sort[sort_header + push.capacity + vertex_id / 4u];
    let corner = vertex_id % 4u;
    let p = push.particles[slot];
    let e = push.emitters[asuint(p.params.w)];
    let t = saturate(p.position_age.w / max(p.velocity_life.w, 1e-4));

    let world = p.position_age.xyz + frame.anchor_offset.xyz;
    let to_camera = normalize(-world);
    var right = orthogonal(to_camera);
    var up = cross(to_camera, right);
    let size = lerp(e.size.x, e.size.y, t) * p.params.x;
    var half_size = float2(size * 0.5);
    if ((e.seed.z & emitter_stretch) != 0)
    {
        // Funken: entlang der Bewegung auf dem Bild gestreckt.
        let v = p.velocity_life.xyz;
        let across = v - to_camera * dot(v, to_camera);
        let speed = length(across);
        if (speed > 1e-3)
        {
            up = across / speed;
            right = cross(up, to_camera);
            half_size.y += speed * 0.03;
        }
    }
    else
    {
        let angle = p.params.y + p.params.z * p.position_age.w;
        let c = cos(angle);
        let s = sin(angle);
        let r = right * c + up * s;
        up = up * c - right * s;
        right = r;
    }
    let local = float2((corner & 1u) != 0u ? 1.0 : -1.0, (corner & 2u) != 0u ? 1.0 : -1.0);
    let position = world + right * (local.x * half_size.x) + up * (local.y * half_size.y);
    let vp = frame.view_projection;
    let w4 = float4(position, 1.0);

    VertexOutput output;
    output.position = float4(dot(vp[0], w4), dot(vp[1], w4), dot(vp[2], w4), dot(vp[3], w4));
    let frame_index = min(uint(t * float(flipbook_frames)), flipbook_frames - 1u);
    let cell = float2(float(frame_index % flipbook_columns), float(frame_index / flipbook_columns));
    let tile_uv = (cell + float2(local.x * 0.5 + 0.5, 0.5 - local.y * 0.5)) / float(flipbook_columns);
    output.uv = float2((e.look.w + tile_uv.x) / float(particle_shapes), tile_uv.y);
    let fade = saturate(t / max(e.look.y, 1e-4)) * saturate((1.0 - t) / max(e.look.z, 1e-4));
    let color = lerp(e.color_start, e.color_end, t);
    output.color = float4(color.rgb * (p.light.rgb + e.look.x), color.a * fade);
    output.fog_scale = p.fog_scale.rgb;
    output.fog_add = p.fog_add.rgb;
    output.depth = float3(dot(world, frame.camera_forward.xyz), e.size.w,
                          (e.seed.z & emitter_additive) != 0 ? 1.0 : 0.0);
    return output;
}

[shader("fragment")]
float4 fragment_main(VertexOutput input) : SV_Target
{
    let texel = sample_texture(push.atlas, push.sampler, input.uv);
    var alpha = texel.a * input.color.a;
    // Tiefe der Szene: umgekehrt und unendlich fern, also Tiefe entlang der Blickrichtung =
    // nahe Ebene / Wert (0 ist der Himmel).
    let scene = bindless_textures[NonUniformResourceIndex(push.depth)]
                    .Load(int3(int2(input.position.xy), 0)).r;
    let near = asfloat(push.view.z);
    let scene_depth = scene > 0.0 ? near / scene : 1.0e9;
    let gap = scene_depth - input.depth.x;
    if (gap <= 0.0)
    {
        discard;
    }
    if ((push.view.w & 1u) != 0 && input.depth.y > 0.0)
    {
        alpha *= saturate(gap / input.depth.y);
    }
    if (alpha <= 1.0 / 512.0)
    {
        discard;
    }
    let lit = input.color.rgb * texel.rgb * input.fog_scale + input.fog_add;
    // Vormultipliziert: additiv deckt nichts ab (Alpha 0).
    return float4(lit * alpha, input.depth.z > 0.5 ? 0.0 : alpha);
}
