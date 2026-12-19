#pragma once

// Ray Queries (R6.6, ADR 0061). Nur in Shadern, die mit NGINE_RAY_QUERY übersetzt werden (die
// Varianten *_rt.slang der Vorwärts-Pässe und die Pässe des Raytracings); die GPU braucht dafür die
// Stufe Raytracing. Die TLAS steht im Raum des Ankers der Instanzen (Frame::anchor_offset):
// Strahlen kommen kamerarelativ herein und werden dorthin verschoben. Instanzen sind
// undurchsichtig, außer Netze mit Alpha-Maske oder Durchsichtiges (ray_record_alpha): Dort
// entscheidet das Alpha des Materials am Treffer wie bei den Schattenkarten.
//
// Erwartet scene.slang (Frame) vorher.

static const float rt_pi = 3.14159265359;

// Adresse aus zwei Wörtern (scene.slang hält 64-Bit-Adressen so, damit Shader ohne Raytracing
// kein shaderInt64 brauchen).
uint64_t rt_address(uint2 words)
{
    return uint64_t(words.x) | (uint64_t(words.y) << 32);
}

bool has_tlas(Frame* frame)
{
    return any(frame.tlas != uint2(0));
}

RaytracingAccelerationStructure frame_tlas(Frame* frame)
{
    return RaytracingAccelerationStructure(rt_address(frame.tlas));
}

// Kamerarelativ in den Raum der TLAS.
float3 to_tlas(Frame* frame, float3 p)
{
    return p - frame.anchor_offset.xyz;
}

// Wie render::GpuInstance (192 Bytes), nur die Felder, die Treffer lesen.
struct RayInstance
{
    float4 model[3];
    float4 sphere;
    float4 offset;
    uint64_t vertices;
    uint64_t meshlets;
    uint64_t words;
    uint first_meshlet;
    uint meshlet_count;
    uint material;
    uint id;
    uint2 palette;
    uint first_index;
    uint flags;
    uint64_t previous_vertices;
    float4 previous_model[3];
};

// Trifft ein Strahl das Dreieck primitive der Instanz slot an den baryzentrischen Koordinaten
// barycentrics? Nur für Instanzen mit Alpha-Maske gefragt: Alpha der Grundfarbe (Material mal
// Textur in der feinsten Stufe) gegen die Schwelle des Materials, wie shadow.slang.
bool ray_alpha_hit(Frame* frame, uint slot, uint primitive, float2 barycentrics)
{
    let record = frame.ray_records[slot];
    let materials = frame.ray_materials;
    if ((record.flags & ray_record_stale) != 0 || record.indices == nullptr ||
        materials == nullptr)
    {
        return true;
    }
    let instance = ((RayInstance*)rt_address(frame.ray_instances))[slot];
    let m = materials[instance.material];
    var alpha = m.base_color.a;
    if (m.textures.x != no_texture)
    {
        let vertices = (Vertex*)instance.vertices;
        let a = vertices[record.indices[primitive * 3]];
        let b = vertices[record.indices[primitive * 3 + 1]];
        let c = vertices[record.indices[primitive * 3 + 2]];
        let w = float3(1.0 - barycentrics.x - barycentrics.y, barycentrics.x, barycentrics.y);
        let uv = float2(a.u, a.v) * w.x + float2(b.u, b.v) * w.y + float2(c.u, c.v) * w.z;
        alpha *= bindless_textures[NonUniformResourceIndex(m.textures.x)]
                     .SampleLevel(bindless_samplers[NonUniformResourceIndex(m.samplers.x)], uv, 0.0)
                     .a;
    }
    return alpha >= m.emissive_cutoff.w;
}

// 1, wenn zwischen t_min und t_max nichts mit der Maske mask liegt, sonst 0.
float trace_visibility(Frame* frame, float3 origin, float3 direction, float t_min, float t_max,
                       uint mask)
{
    RayDesc ray;
    ray.Origin = to_tlas(frame, origin);
    ray.Direction = direction;
    ray.TMin = t_min;
    ray.TMax = t_max;
    RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> query;
    query.TraceRayInline(frame_tlas(frame), RAY_FLAG_NONE, mask, ray);
    while (query.Proceed())
    {
        if (query.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE &&
            ray_alpha_hit(frame, query.CandidateInstanceID(), query.CandidatePrimitiveIndex(),
                          query.CandidateTriangleBarycentrics()))
        {
            query.CommitNonOpaqueTriangleHit();
        }
    }
    return query.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? 0.0 : 1.0;
}

// Nächster Treffer eines Strahls.
struct RayHit
{
    bool hit;
    float t;
    // Platz der Instanz (eigene Kennung in der TLAS), Dreieck, baryzentrische Koordinaten
    uint slot;
    uint primitive;
    float2 barycentrics;
    bool front;
};

RayHit trace_closest(Frame* frame, float3 origin, float3 direction, float t_max, uint mask)
{
    RayDesc ray;
    ray.Origin = to_tlas(frame, origin);
    ray.Direction = direction;
    ray.TMin = 0.0;
    ray.TMax = t_max;
    RayQuery<RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> query;
    query.TraceRayInline(frame_tlas(frame), RAY_FLAG_NONE, mask, ray);
    while (query.Proceed())
    {
        if (query.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE &&
            ray_alpha_hit(frame, query.CandidateInstanceID(), query.CandidatePrimitiveIndex(),
                          query.CandidateTriangleBarycentrics()))
        {
            query.CommitNonOpaqueTriangleHit();
        }
    }
    RayHit result;
    result.hit = query.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
    result.t = result.hit ? query.CommittedRayT() : t_max;
    result.slot = result.hit ? query.CommittedInstanceID() : 0;
    result.primitive = result.hit ? query.CommittedPrimitiveIndex() : 0;
    result.barycentrics = result.hit ? query.CommittedTriangleBarycentrics() : float2(0.0);
    result.front = result.hit ? query.CommittedTriangleFrontFace() : true;
    return result;
}

// Zwei Zufallszahlen in [0, 1) je Pixel und Frame: Interleaved Gradient Noise, je Frame um das
// goldene Verhältnis weitergeschoben (TAA glättet über Bilder).
float2 pixel_noise(float2 pixel, uint frame_number)
{
    let f = float(frame_number & 1023u);
    let a = frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))) + f * 0.61803399);
    let b = frac(52.9829189 * frac(dot(pixel.yx + 17.0, float2(0.06711056, 0.00583715))) +
                 f * 0.75487767);
    return float2(a, b);
}

// Zwei Achsen senkrecht zu n.
void orthonormal_basis(float3 n, out float3 t, out float3 b)
{
    let s = n.z >= 0.0 ? 1.0 : -1.0;
    let a = -1.0 / (s + n.z);
    let c = n.x * n.y * a;
    t = float3(1.0 + s * n.x * n.x * a, s * c, -s * n.x);
    b = float3(c, s + n.y * n.y * a, -n.y);
}

// Richtung in einen Kegel um l mit tan des halben Öffnungswinkels tan_half (Scheibe der Sonne),
// gleichmäßig über die Scheibe.
float3 sun_cone_direction(float3 l, float tan_half, float2 u)
{
    float3 t;
    float3 b;
    orthonormal_basis(l, t, b);
    let r = sqrt(u.x) * tan_half;
    let phi = 2.0 * rt_pi * u.y;
    return normalize(l + (t * cos(phi) + b * sin(phi)) * r);
}

// Richtung über der Halbkugel um n, nach dem Kosinus verteilt.
float3 cosine_direction(float3 n, float2 u)
{
    float3 t;
    float3 b;
    orthonormal_basis(n, t, b);
    let r = sqrt(u.x);
    let phi = 2.0 * rt_pi * u.y;
    return normalize(t * (r * cos(phi)) + b * (r * sin(phi)) + n * sqrt(max(1.0 - u.x, 0.0)));
}

// --- Was ein Treffer über die Fläche weiß -------------------------------------------------------

// Eckpunkte der Netze (wie Vertex in scene.slang) und des Terrains (wie TerrainVertex in
// terrain.slang); hier nur, was Treffer brauchen.
struct RayTerrainVertex
{
    float3 position;
    uint weights_low;
    float3 normal;
    uint weights_high;
};

struct RaySurface
{
    // Normale (zur Seite des Strahls), Grundfarbe und Emission
    float3 normal;
    float3 albedo;
    float3 emissive;
    // Der Strahl traf die Rückseite (die Normalen der Eckpunkte zeigen von ihm weg): Er startete in
    // Geometrie.
    bool back;
};

float3 ray_world_normal(float4 model[3], float3 n)
{
    let c0 = float3(model[0].x, model[1].x, model[2].x);
    let c1 = float3(model[0].y, model[1].y, model[2].y);
    let c2 = float3(model[0].z, model[1].z, model[2].z);
    return cross(c1, c2) * n.x + cross(c2, c0) * n.y + cross(c0, c1) * n.z;
}

float4 ray_unpack_weights(uint packed)
{
    return float4(float(packed & 0xFF), float((packed >> 8) & 0xFF), float((packed >> 16) & 0xFF),
                  float(packed >> 24)) *
           (1.0 / 255.0);
}

// Fläche am Treffer: Normale aus den Eckpunkten, Farbe aus dem Material (Netze: Grundfarbe mal
// grobe Stufe der Textur; Terrain: Farben der Materialien nach den Gewichten). Kennt der Treffer
// seine Dreiecke nicht (ältere BLAS), eine graue Fläche zum Strahl hin.
RaySurface ray_surface(Frame* frame, RayHit hit, float3 direction, Material* materials,
                       TerrainMaterial* terrain_materials)
{
    RaySurface surface;
    surface.normal = -direction;
    surface.albedo = float3(0.3);
    surface.emissive = float3(0.0);
    surface.back = false;
    let record = frame.ray_records[hit.slot];
    if ((record.flags & ray_record_stale) != 0 || record.indices == nullptr)
    {
        return surface;
    }
    let instance = ((RayInstance*)rt_address(frame.ray_instances))[hit.slot];
    let i0 = record.indices[hit.primitive * 3];
    let i1 = record.indices[hit.primitive * 3 + 1];
    let i2 = record.indices[hit.primitive * 3 + 2];
    let w = float3(1.0 - hit.barycentrics.x - hit.barycentrics.y, hit.barycentrics.x,
                   hit.barycentrics.y);
    float3 n;
    float3 p0;
    float3 p1;
    float3 p2;
    if ((record.flags & 0xFF) == ray_kind_terrain)
    {
        let vertices = (RayTerrainVertex*)instance.vertices;
        let a = vertices[i0];
        let b = vertices[i1];
        let c = vertices[i2];
        p0 = a.position;
        p1 = b.position;
        p2 = c.position;
        n = a.normal * w.x + b.normal * w.y + c.normal * w.z;
        let low = ray_unpack_weights(a.weights_low) * w.x + ray_unpack_weights(b.weights_low) * w.y +
                  ray_unpack_weights(c.weights_low) * w.z;
        let high = ray_unpack_weights(a.weights_high) * w.x +
                   ray_unpack_weights(b.weights_high) * w.y +
                   ray_unpack_weights(c.weights_high) * w.z;
        float weights[8] = {low.x, low.y, low.z, low.w, high.x, high.y, high.z, high.w};
        var albedo = float3(0.0);
        var total = 0.0;
        for (uint slot = 0; slot < 8; ++slot)
        {
            if (weights[slot] < 1.0 / 64.0)
            {
                continue;
            }
            let word = instance.palette[slot / 4];
            let material = (word >> ((slot % 4) * 8)) & 0xFF;
            albedo += terrain_materials[material].color.rgb * weights[slot];
            total += weights[slot];
        }
        surface.albedo = total > 0.0 ? albedo / total : float3(0.3);
    }
    else
    {
        let vertices = (Vertex*)instance.vertices;
        let a = vertices[i0];
        let b = vertices[i1];
        let c = vertices[i2];
        p0 = float3(a.px, a.py, a.pz);
        p1 = float3(b.px, b.py, b.pz);
        p2 = float3(c.px, c.py, c.pz);
        n = float3(a.nx, a.ny, a.nz) * w.x + float3(b.nx, b.ny, b.nz) * w.y +
            float3(c.nx, c.ny, c.nz) * w.z;
        let uv = float2(a.u, a.v) * w.x + float2(b.u, b.v) * w.y + float2(c.u, c.v) * w.z;
        let m = materials[instance.material];
        var base = m.base_color.rgb;
        if (m.textures.x != no_texture)
        {
            // Grobe Stufe: Für indirektes Licht zählt nur die mittlere Farbe.
            base *= bindless_textures[NonUniformResourceIndex(m.textures.x)]
                        .SampleLevel(bindless_samplers[NonUniformResourceIndex(m.samplers.x)], uv,
                                     5.0)
                        .rgb;
        }
        surface.albedo = base;
        surface.emissive = m.emissive_cutoff.xyz;
    }
    // Normale der Eckpunkte, wenn es sie gibt, sonst die des Dreiecks; immer zum Strahl hin.
    var normal = ray_world_normal(instance.model, n);
    if (dot(normal, normal) < 1e-12)
    {
        normal = ray_world_normal(instance.model, cross(p1 - p0, p2 - p0));
    }
    normal = dot(normal, normal) > 1e-12 ? normalize(normal) : -direction;
    surface.back = dot(normal, direction) > 0.0;
    surface.normal = surface.back ? -normal : normal;
    return surface;
}
