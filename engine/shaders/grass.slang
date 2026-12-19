// Gras (NAT-01, R6.5, ADR 0060): Halme entstehen im Vertex-Shader auf den Dreiecken eines Chunks
// des Terrains. Ein Draw je Chunk in der Nähe, ohne Indexpuffer: je Dreieck und Platz (Instanz)
// ein Halm aus drei Dreiecken (neun Eckpunkte). Ein Hash aus Chunk, Dreieck und Platz wählt Ort,
// Richtung und Größe; ob der Halm wächst, entscheiden das Gewicht der Gras-Materialien an den
// Eckpunkten, die Neigung, die Fläche des Dreiecks und der Abstand (Ausdünnen in der Ferne).
// Abgelehnte Halme fallen aus dem Bild. Der Wind biegt die Spitzen (wind.slang); Bewegungsvektoren
// rechnen mit dem Wind des letzten Frames.

#include "driven.slang"

// Wie voxel::Vertex (32 Bytes).
struct TerrainVertex
{
    float3 position;
    uint weights_low;
    float3 normal;
    uint weights_high;
};

// Wie render::detail::GpuGrass (80 Bytes).
struct GrassParams
{
    // rgb: Farbe am Fuß, w: Höhe eines Halms in Metern
    float4 color_base;
    // rgb: Farbe an der Spitze, w: Breite eines Halms in Metern
    float4 color_tip;
    // x: Halme je Quadratmeter, y: kleinstes y der Normale, z: Ausschlag der Spitze, w: Ende (m)
    float4 params;
    // x: Beginn des Ausdünnens (m), yzw: frei
    float4 fade;
    // x, y: Bitmaske der Materialien 0 bis 31 und 32 bis 63
    uint4 materials;
};

// Wie render::detail::GrassPush (80 Bytes).
struct GrassPush
{
    Frame* frame;
    GrassParams* params;
    TerrainVertex* vertices;
    uint* indices;
    // xyz: Ecke des Chunks relativ zur Kamera, w: Meter pro Voxel
    float4 corner;
    // Materialnummern der acht Palettenplätze, vier je Wort
    uint2 palette;
    uint triangles;
    // Startwert des Chunks (aus seiner Koordinate)
    uint seed;
    // Plätze je Dreieck (Instanzen des Draws, render::grass_slots())
    uint slots;
    uint reserved[3];
};

[[vk::push_constant]]
ConstantBuffer<GrassPush> push;

#include "lighting.slang"

struct VertexOutput
{
    float4 position : SV_Position;
    float3 world : POSITION0;
    float3 normal : NORMAL0;
    float3 color : COLOR0;
    // Höhe im Halm 0 bis 1 (Verdeckung am Fuß)
    float height : TEXCOORD0;
    float4 clip : POSITION1;
    float4 previous : POSITION2;
};

uint grass_hash(uint x)
{
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

float unit_of(uint h)
{
    return float(h & 0xFFFFFFu) / 16777216.0;
}

float4 unpack_weights(uint packed)
{
    return float4(float(packed & 0xFF), float((packed >> 8) & 0xFF), float((packed >> 16) & 0xFF),
                  float(packed >> 24));
}

// Anteil der Gras-Materialien an einem Eckpunkt (0 bis 1).
float grass_weight(TerrainVertex v, uint2 masks)
{
    var total = 0.0;
    let low = unpack_weights(v.weights_low);
    let high = unpack_weights(v.weights_high);
    for (uint slot = 0; slot < 8; ++slot)
    {
        let material = (push.palette[slot / 4] >> ((slot % 4) * 8)) & 0xFF;
        let mask = material < 32 ? masks.x : masks.y;
        if (material < 64 && ((mask >> (material % 32)) & 1) != 0)
        {
            total += slot < 4 ? low[slot] : high[slot - 4];
        }
    }
    return total / 255.0;
}

// Punkte eines Halms: 0, 1 Fuß links und rechts, 2, 3 Mitte, 4 Spitze; drei Dreiecke.
static const uint blade_points[9] = { 0, 1, 2, 1, 3, 2, 2, 3, 4 };
// Je Punkt: Höhe im Halm (0 bis 1) und Lage quer zum Halm (Anteil der Breite).
static const float2 blade_shape[5] = { float2(0.0, -0.5), float2(0.0, 0.5), float2(0.55, -0.32),
                                       float2(0.55, 0.32), float2(1.0, 0.0) };

VertexOutput rejected()
{
    VertexOutput output = (VertexOutput)0;
    // Außerhalb des Bilds: Das Dreieck fällt beim Clipping weg.
    output.position = float4(2.0, 2.0, 2.0, 1.0);
    return output;
}

[shader("vertex")]
VertexOutput vertex_main(uint vertex_id : SV_VertexID, uint slot : SV_VulkanInstanceID)
{
    let params = *push.params;
    let triangle = vertex_id / 9;
    let point = blade_points[vertex_id % 9];
    if (triangle >= push.triangles)
    {
        return rejected();
    }
    let h = grass_hash(push.seed ^ grass_hash(triangle * 16 + slot));

    let ia = push.indices[triangle * 3];
    let ib = push.indices[triangle * 3 + 1];
    let ic = push.indices[triangle * 3 + 2];
    let a = push.vertices[ia];
    let b = push.vertices[ib];
    let c = push.vertices[ic];
    let scale = push.corner.w;
    let pa = push.corner.xyz + a.position * scale;
    let pb = push.corner.xyz + b.position * scale;
    let pc = push.corner.xyz + c.position * scale;

    // Zufälliger Ort im Dreieck (gleichverteilt).
    var r1 = unit_of(grass_hash(h ^ 0x9E3779B9u));
    var r2 = unit_of(grass_hash(h ^ 0x85EBCA6Bu));
    if (r1 + r2 > 1.0)
    {
        r1 = 1.0 - r1;
        r2 = 1.0 - r2;
    }
    let r0 = 1.0 - r1 - r2;
    let root = pa * r0 + pb * r1 + pc * r2;
    let normal = normalize(a.normal * r0 + b.normal * r1 + c.normal * r2);

    let weight = grass_weight(a, params.materials.xy) * r0 + grass_weight(b, params.materials.xy) * r1 +
                 grass_weight(c, params.materials.xy) * r2;
    let area = 0.5 * length(cross(pb - pa, pc - pa));
    let distance = length(root);
    let end = params.params.w;
    let thin = saturate((end - distance) / max(end - params.fade.x, 1e-3));
    let chance = params.params.x * area / float(max(push.slots, 1u)) * weight * thin;
    let pick = unit_of(grass_hash(h ^ 0xC2B2AE35u));
    if (pick >= chance || normal.y < params.params.y || distance > end)
    {
        return rejected();
    }

    // Halm: steht etwas aufrechter als der Boden, dreht zufällig, neigt sich ein wenig.
    let up = normalize(lerp(normal, float3(0.0, 1.0, 0.0), 0.6));
    let yaw = unit_of(grass_hash(h ^ 0x27D4EB2Fu)) * wind_tau;
    let facing = float3(cos(yaw), 0.0, sin(yaw));
    let side = normalize(cross(up, facing));
    let size = 0.6 + 0.8 * unit_of(grass_hash(h ^ 0x165667B1u));
    let height = params.color_base.w * size * lerp(0.75, 1.0, thin);
    let width = params.color_tip.w * (0.7 + 0.6 * unit_of(grass_hash(h ^ 0xD3A2646Cu)));
    let lean = (unit_of(grass_hash(h ^ 0xFD7046C5u)) - 0.3) * 0.35 * height;

    let shape = blade_shape[point];
    let t = shape.x;
    let base_point = root + up * (height * t) + facing * (lean * t * t) + side * (width * shape.y);
    let phase = unit_of(grass_hash(h ^ 0xB55A4F09u));
    let sway = float4(params.params.z, height, phase, 0.0);
    let world = base_point + wind_offset(push.frame, sway, root, t * height, false);
    let before = base_point + wind_offset(push.frame, sway, root, t * height, true);

    VertexOutput output;
    let w = float4(world, 1.0);
    let vp = push.frame.view_projection;
    output.position = float4(dot(vp[0], w), dot(vp[1], w), dot(vp[2], w), dot(vp[3], w));
    output.clip = output.position;
    output.previous = previous_clip(push.frame, before);
    output.world = world;
    // Licht wie auf dem Boden, etwas zur Fläche des Halms gedreht.
    let face = cross(side, up);
    output.normal = normalize(lerp(normal, dot(face, world) > 0.0 ? -face : face, 0.35));
    output.color = lerp(params.color_base.rgb, params.color_tip.rgb, t) * (0.8 + 0.4 * size * 0.5);
    output.height = t;
    return output;
}

[shader("fragment")]
ForwardOutput fragment_main(VertexOutput input)
{
    let n = normalize(input.normal);
    let occlusion = lerp(0.45, 1.0, input.height);
    float3 ambient;
    var color =
        shade_split(input.world, n, n, input.color, 0.0, 0.85, occlusion, input.position.xy, ambient);
    let lit = color;
    color = apply_atmosphere(push.frame, color, input.world, input.position.xy);
    ForwardOutput output;
    output.color = float4(clamp_hdr(color), ambient_alpha(ambient, lit, color));
    output.motion = float4(motion_of(push.frame, input.clip, input.previous), g_indirect_signal);
    return output;
}
