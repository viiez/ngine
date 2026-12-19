// Impostors ferner Bäume und Büsche (R6.7, REND-20, TD-77, ADR 0062). Ein Draw je Chunk mit sechs
// Eckpunkten je Pflanze (Instanz): ein Rechteck um die Kugel der Pflanze, zur Kamera gedreht und
// um einen halben Radius zu ihr hin geschoben, damit der Boden den Fuß nicht abschneidet.
// Pflanzen außerhalb ihrer Weite fallen im Vertex-Shader weg.
//
// Der Fragment-Shader wählt aus dem Atlas (impostors.cpp) die Ansicht, deren Richtung der Kamera
// am nächsten liegt (Halbkugel oktaedrisch), schneidet den Blickstrahl mit der Ebene dieser Ansicht
// und liest dort Grundfarbe, Deckung, Normale und Tiefe. Beleuchtet wird wie das Netz
// (lighting.slang). Zum Netz hin blenden beide mit demselben Rauschen gegeneinander aus (das
// Netz in pbr.slang über faded_out()), das TAA glättet den Übergang; ebenso am Ende der Weite.

#include "driven.slang"

// Wie render::detail::GpuImpostorKind (48 Bytes).
struct ImpostorKind
{
    // xyz Mitte der Kugel im Netz, w Radius
    float4 sphere;
    // x Grundfarbe, y Normale (bindlos), z Ansichten je Achse, w Sampler
    uint4 textures;
    // Einblenden von, bis; Ausblenden von, bis (Meter)
    float4 fade;
};

// Wie render::detail::GpuImpostorPlant (32 Bytes).
struct ImpostorPlant
{
    // xyz Fußpunkt relativ zum Anker, w Größe
    float4 position;
    float yaw_cos;
    float yaw_sin;
    uint kind;
    uint reserved;
};

// Wie render::detail::ImpostorPush (32 Bytes).
struct ImpostorPush
{
    Frame* frame;
    ImpostorPlant* plants;
    ImpostorKind* kinds;
    uint count;
    uint reserved;
};

[[vk::push_constant]]
ConstantBuffer<ImpostorPush> push;

#include "lighting.slang"

struct VertexOutput
{
    float4 position : SV_Position;
    // Punkt auf dem Rechteck relativ zur Kamera
    float3 world : POSITION0;
    // Fußpunkt relativ zur Kamera, Größe
    nointerpolation float4 root : POSITION1;
    // Drehung (cos, sin), Art
    nointerpolation float2 yaw : TEXCOORD0;
    nointerpolation uint kind : TEXCOORD1;
    float4 clip : POSITION2;
    float4 previous : POSITION3;
};

VertexOutput impostor_rejected()
{
    VertexOutput output = (VertexOutput)0;
    // Außerhalb des Bilds: Das Dreieck fällt beim Clipping weg.
    output.position = float4(2.0, 2.0, 2.0, 1.0);
    return output;
}

// Punkt im Netz der Pflanze zu einem Punkt relativ zur Kamera (wie die Matrix der Instanzen in
// vegetation_pass.cpp: Drehung um die Hochachse, dann Größe).
float3 impostor_to_world(float3 m, float4 root, float2 yaw)
{
    return root.xyz + float3(yaw.x * m.x + yaw.y * m.z, m.y, -yaw.y * m.x + yaw.x * m.z) * root.w;
}

// Richtung relativ zur Kamera ins Netz (ohne Größe).
float3 impostor_to_mesh(float3 v, float2 yaw)
{
    return float3(yaw.x * v.x - yaw.y * v.z, v.y, yaw.y * v.x + yaw.x * v.z);
}

float3 impostor_from_mesh(float3 v, float2 yaw)
{
    return float3(yaw.x * v.x + yaw.y * v.z, v.y, -yaw.y * v.x + yaw.x * v.z);
}

// Wie render::hemi_octahedral_decode() und hemi_octahedral_encode().
float3 hemi_octahedral_decode(float2 p)
{
    let x = (p.x + p.y) * 0.5;
    let z = (p.x - p.y) * 0.5;
    let y = 1.0 - abs(x) - abs(z);
    return normalize(float3(x, max(y, 0.0), z));
}

float2 hemi_octahedral_encode(float3 d)
{
    let up = float3(d.x, max(d.y, 0.0), d.z);
    let sum = abs(up.x) + up.y + abs(up.z);
    if (sum <= 1e-12)
    {
        return float2(0.0);
    }
    let x = up.x / sum;
    let z = up.z / sum;
    return float2(x + z, x - z);
}

// Wie render::impostor_basis(): rechts waagerecht, oben zur Hochachse.
void impostor_basis(float3 direction, out float3 right, out float3 up)
{
    right = cross(float3(0.0, 1.0, 0.0), direction);
    if (dot(right, right) < 1e-8)
    {
        right = float3(1.0, 0.0, 0.0);
    }
    else
    {
        right = normalize(right);
    }
    up = cross(direction, right);
}

// Rauschen für das Überblenden, gleich wie faded_out() in driven.slang.
float impostor_noise(float2 pixel)
{
    return fade_noise(pixel, push.frame.ray_options.y);
}

[shader("vertex")]
VertexOutput vertex_main(uint vertex_id : SV_VertexID, uint slot : SV_VulkanInstanceID)
{
    if (slot >= push.count)
    {
        return impostor_rejected();
    }
    let plant = push.plants[slot];
    let kind = push.kinds[plant.kind];
    let root = float4(plant.position.xyz + push.frame.anchor_offset.xyz, plant.position.w);
    let yaw = float2(plant.yaw_cos, plant.yaw_sin);
    let center = impostor_to_world(kind.sphere.xyz, root, yaw);
    let radius = kind.sphere.w * root.w;
    let distance = length(center);
    // Nur zwischen dem Beginn des Überblendens und dem Ende der Weite.
    if ((kind.textures.x == 0 && kind.textures.y == 0) || distance + radius < kind.fade.x ||
        distance - radius > kind.fade.w || radius <= 0.0)
    {
        return impostor_rejected();
    }
    let view = center / max(distance, 1e-4);
    var right = cross(float3(0.0, 1.0, 0.0), view);
    right = dot(right, right) < 1e-8 ? float3(1.0, 0.0, 0.0) : normalize(right);
    let up = cross(right, view);
    // Zwei Dreiecke: (0, 1, 2), (2, 1, 3) über die Ecken (−1, −1), (1, −1), (−1, 1), (1, 1).
    static const uint corners[6] = { 0, 1, 2, 2, 1, 3 };
    let corner = corners[vertex_id % 6];
    let offset = float2(float(corner & 1) * 2.0 - 1.0, float(corner >> 1) * 2.0 - 1.0);
    let world = center - view * (radius * 0.5) + (right * offset.x + up * offset.y) * radius;

    VertexOutput output;
    let w = float4(world, 1.0);
    let vp = push.frame.view_projection;
    output.position = float4(dot(vp[0], w), dot(vp[1], w), dot(vp[2], w), dot(vp[3], w));
    output.clip = output.position;
    output.previous = previous_clip(push.frame, world);
    output.world = world;
    output.root = root;
    output.yaw = yaw;
    output.kind = plant.kind;
    return output;
}

[shader("fragment")]
ForwardOutput fragment_main(VertexOutput input)
{
    let kind = push.kinds[input.kind];
    let frames = max(kind.textures.z, 1u);

    // Kamera und Blickstrahl im Netz der Pflanze.
    let scale = max(input.root.w, 1e-4);
    let camera_mesh = impostor_to_mesh(-input.root.xyz, input.yaw) / scale;
    let ray = impostor_to_mesh(normalize(input.world), input.yaw);
    let center = kind.sphere.xyz;
    let radius = kind.sphere.w;
    // Nächste Ansicht zur Richtung von der Mitte zur Kamera (gleich für die ganze Pflanze, daher
    // stetige Texturkoordinaten und Ableitungen).
    let to_camera = normalize(camera_mesh - center);
    let grid = (hemi_octahedral_encode(to_camera) * 0.5 + 0.5) * float(frames) - 0.5;
    let cell = clamp(int2(round(grid)), int2(0), int2(int(frames) - 1));
    let direction = hemi_octahedral_decode((float2(cell) + 0.5) / float(frames) * 2.0 - 1.0);
    float3 right;
    float3 up;
    impostor_basis(direction, right, up);
    // Schnitt des Blickstrahls mit der Ebene der Ansicht durch die Mitte.
    let along = dot(ray, direction);
    let t = dot(center - camera_mesh, direction) / (abs(along) < 1e-4 ? 1e-4 : along);
    let hit = camera_mesh + ray * t - center;
    let u = dot(hit, right) / radius;
    let v = dot(hit, up) / radius;
    let tile = clamp(float2(u * 0.5 + 0.5, 0.5 - v * 0.5), 0.0, 1.0);
    let uv = (float2(cell) + tile) / float(frames);
    // Mip-Stufe aus den Ableitungen, höchstens 3: tiefere Stufen mischten benachbarte Ansichten.
    uint width;
    uint height;
    bindless_textures[NonUniformResourceIndex(kind.textures.x)].GetDimensions(width, height);
    let footprint = max(length(ddx(uv)), length(ddy(uv))) * float(width);
    let lod = clamp(log2(max(footprint, 1e-6)), 0.0, 3.0);

    // Überblenden: Wo das Netz noch steht, fehlt der Impostor (Gegenstück zu faded_out()), am Ende
    // der Weite blendet er aus.
    let distance = length(input.world);
    let noise = impostor_noise(input.position.xy);
    let mesh_keep = saturate((kind.fade.y - distance) / max(kind.fade.y - kind.fade.x, 1e-3));
    let far_keep = saturate((kind.fade.w - distance) / max(kind.fade.w - kind.fade.z, 1e-3));
    if (noise < mesh_keep || noise >= far_keep || abs(along) < 1e-4 || abs(u) > 1.0 ||
        abs(v) > 1.0)
    {
        discard;
    }
    let sampler = bindless_samplers[NonUniformResourceIndex(kind.textures.w)];
    let albedo =
        bindless_textures[NonUniformResourceIndex(kind.textures.x)].SampleLevel(sampler, uv, lod);
    if (albedo.a < 0.5)
    {
        discard;
    }
    let packed =
        bindless_textures[NonUniformResourceIndex(kind.textures.y)].SampleLevel(sampler, uv, lod);
    let n_mesh = normalize(packed.xyz * 2.0 - 1.0);
    let n = normalize(impostor_from_mesh(n_mesh, input.yaw));
    // Punkt auf der Fläche aus der Tiefe der Ansicht.
    let depth = packed.w * 2.0 - 1.0;
    let surface_mesh =
        center + right * (u * radius) + up * (v * radius) + direction * (depth * radius);
    let surface = impostor_to_world(surface_mesh, input.root, input.yaw);

    float3 ambient;
    var color = shade_split(surface, n, n, albedo.rgb, 0.0, 0.8, 1.0, input.position.xy, ambient);
    let lit = color;
    color = apply_atmosphere(push.frame, color, surface, input.position.xy);
    ForwardOutput output;
    output.color = float4(clamp_hdr(color), ambient_alpha(ambient, lit, color));
    output.motion = float4(motion_of(push.frame, input.clip, input.previous), g_indirect_signal);
    return output;
}
