// GPU-getriebenes Zeichnen (R3.5, ADR 0043): Jedes Netz, das der Renderer zeichnet, ist eine Instanz
// im Instanzpuffer des Frames; seine Dreiecke liegen in Meshlets (ngine.meshlet). Ein Task-Shader
// (Mesh-Shader-Pfad) oder ein Compute-Shader (Rückfallpfad) prüft je Gruppe bis zu 32 Meshlets einer
// Instanz gegen Stumpf, Normalenkegel und Hi-Z (cull.slang). Sichtbare Meshlets zeichnet ein
// Mesh-Shader bzw. ein indirekter Draw mit Indexpuffer. Beide Pfade lesen dieselben Puffer, und die
// Shader der Netze rechnen einen Eckpunkt in beiden Pfaden gleich (vertex_main und mesh_main).

#include "scene.slang"
#include "wind.slang"

// Meshlets je Gruppe, Threads je Arbeitsgruppe von Task-, Mesh- und Compute-Shader.
static const uint group_meshlets = 32;
static const uint mesh_threads = 32;
static const uint max_meshlet_vertices = 64;
static const uint max_meshlet_triangles = 124;

// Instanz ohne Kegeltest (doppelseitiges Material).
static const uint instance_double_sided = 1;
// Instanz wirft keine Schatten (R6.3).
static const uint instance_no_shadow = 2;
// Pflanze im Wind (R6.5): offset hält x Ausschlag der Spitze, y Höhe in Objektkoordinaten, z Phase,
// w größten Versatz in Metern (Prüfung der Meshlets).
static const uint instance_wind = 4;
// Ausblenden in der Ferne (R6.5): palette hält Beginn und Ende als Bits von f32 (Meter).
static const uint instance_fade = 8;
// Bekommt keine Decals (R6.8): verformte Figuren.
static const uint instance_no_decals = 16;

// Wie render::GpuMeshlet (48 Bytes).
struct Meshlet
{
    // xyz: Mittelpunkt der Hüllkugel in Koordinaten der Eckpunkte, w: Radius
    float4 sphere;
    // xyz: Achse des Normalenkegels, w: Grenze (1: kein Test)
    float4 cone;
    // Wort, an dem die Eckpunkte des Meshlets beginnen (Indizes ins Netz)
    uint vertex_offset;
    // Wort, an dem seine Dreiecke beginnen (drei lokale Indizes je Wort)
    uint triangle_offset;
    // Erstes Dreieck im umsortierten Indexpuffer des Teilnetzes
    uint first_triangle;
    // Bits 0–7: Eckpunkte, 8–15: Dreiecke
    uint counts;
};

// Wie render::GpuInstance (192 Bytes). V ist die Art der Eckpunkte. Lage relativ zum Anker
// (load_instance()).
struct InstanceT<V>
{
    // Zeilen der affinen Matrix von Objekt- in Weltkoordinaten relativ zum Anker (nach
    // load_instance() kamerarelativ)
    float4 model[3];
    // xyz: Mittelpunkt der Hüllkugel relativ zum Anker in Metern, w: Radius
    float4 sphere;
    // Nur Terrain: xyz Ecke des Chunks relativ zum Terrain in Metern, w Meter pro Voxel. Pflanzen
    // (instance_wind): Werte des Winds
    float4 offset;
    V* vertices;
    // Meshlets des Netzes und dieselbe Adresse als Wörter (Eckpunkte und Dreiecke der Meshlets)
    Meshlet* meshlets;
    uint* words;
    uint first_meshlet;
    uint meshlet_count;
    // Material im MaterialStore (Meshes)
    uint material;
    // Kennung der Entity für den ID-Puffer
    uint id;
    // Nur Terrain: Materialnummern der acht Palettenplätze, vier je Wort. Mit instance_fade:
    // Beginn und Ende des Ausblendens (Bits von f32)
    uint2 palette;
    // Erster Index des Teilnetzes im Indexpuffer seines Blocks (Rückfallpfad)
    uint first_index;
    uint flags;
    // Eckpunkte und Zeilen der Matrix des letzten Frames (R6.2, Bewegungsvektoren); die Matrix
    // relativ zum Anker wie model
    V* previous_vertices;
    float4 previous_model[3];
};

// Wie render::GpuView (384 Bytes): eine Sicht, gegen die geprüft wird.
struct View
{
    // Ebenen des Stumpfs (kamerarelativ, Normalen nach innen, normiert)
    float4 planes[6];
    // Matrix dieses Frames und des letzten (für Hi-Z), Versatz vom Ursprung dieses Frames zu dem des
    // letzten (xyz)
    float4 view_projection[4];
    float4 previous_view_projection[4];
    float4 previous_offset;
    // Bindlose Indizes der Stufen des Hi-Z dieses und des letzten Frames
    uint4 hiz_current[4];
    uint4 hiz_previous[4];
    // x: Schalter (view_*), y: Zahl der Stufen, z, w: Größe der Stufe 0
    uint4 params;
};

static const uint view_cone = 1;
static const uint view_previous_hiz = 2;
static const uint view_phase_two = 4;
// Sicht einer Schattenkarte (R6.3).
static const uint view_shadow = 8;

// Wie rhi::DrawIndexedCommand (20 Bytes).
struct DrawCommand
{
    uint index_count;
    uint instance_count;
    uint first_index;
    int vertex_offset;
    uint first_instance;
};

// Wie render::detail::DrivenPush (104 Bytes), gemeinsam für alle Stufen.
struct DrivenPushT<V>
{
    Frame* frame;
    InstanceT<V>* instances;
    // Je Gruppe: Instanz, erstes Meshlet in der Instanz, Anfang des Bereichs der Befehle, Zähler
    uint4* groups;
    View* view;
    Material* materials;
    TerrainMaterial* terrain_materials;
    DrawCommand* commands;
    uint* counters;
    // Zähler der Sicht: geprüft, Stumpf, Kegel, verdeckt, gezeichnet, Dreiecke
    uint* stats;
    uint first_group;
    uint command_base;
    uint counter_base;
    // Nur Schatten: die Kaskade, in die gezeichnet wird
    uint cascade;
    uint reserved0;
    uint reserved1;
    uint reserved2;
    uint reserved3;
};

// Instanz index mit ihrer Lage relativ zur Kamera (R6.1, TD-46): Der Renderer hält Instanzen
// dauerhaft relativ zu einem Anker, der der Kamera nur in Sprüngen folgt; der Frame trägt den
// Versatz des Ankers zur Kamera. Danach rechnet alles kamerarelativ wie bisher.
InstanceT<V> load_instance<V>(InstanceT<V>* instances, uint index, Frame* frame)
{
    var instance = instances[index];
    let offset = frame.anchor_offset.xyz;
    instance.model[0].w += offset.x;
    instance.model[1].w += offset.y;
    instance.model[2].w += offset.z;
    instance.previous_model[0].w += offset.x;
    instance.previous_model[1].w += offset.y;
    instance.previous_model[2].w += offset.z;
    instance.sphere.xyz += offset;
    return instance;
}

// Ort eines Eckpunkts in der Welt (kamerarelativ), bei Pflanzen mit Wind (R6.5).
float3 instance_point<V>(Frame* frame, InstanceT<V> instance, float3 local)
{
    var world = transform_point(instance.model, local);
    if ((instance.flags & instance_wind) != 0)
    {
        let root = float3(instance.model[0].w, instance.model[1].w, instance.model[2].w);
        world += wind_offset(frame, instance.offset, root, local.y, false);
    }
    return world;
}

// Dasselbe im letzten Frame (Bewegungsvektoren): Matrix und Wind des letzten Frames.
float3 instance_previous_point<V>(Frame* frame, InstanceT<V> instance, float3 local)
{
    var world = transform_point(instance.previous_model, local);
    if ((instance.flags & instance_wind) != 0)
    {
        let root = float3(instance.previous_model[0].w, instance.previous_model[1].w,
                          instance.previous_model[2].w);
        world += wind_offset(frame, instance.offset, root, local.y, true);
    }
    return world;
}

// Ob ein Pixel einer ausgeblendeten Instanz wegfällt (R6.5): Raster aus Rauschen über das Bild,
// der Anteil wächst vom Beginn bis zum Ende des Ausblendens.
// Rauschen je Pixel für das Ausblenden (Interleaved Gradient Noise). Seit R6.7 wandert es mit der
// Nummer des Frames (ray_options.y, 0 ohne TAA), damit das TAA Netz und Impostor ineinander
// überblendet statt ein festes Muster zu zeigen.
float fade_noise(float2 pixel, uint frame_index)
{
    let base = frac(52.9829189 * frac(dot(floor(pixel), float2(0.06711056, 0.00583715))));
    return frac(base + float(frame_index & 1023u) * 0.61803399);
}

bool faded_out(uint flags, uint2 palette, float distance, float2 pixel, uint frame_index)
{
    if ((flags & instance_fade) == 0)
    {
        return false;
    }
    let start = asfloat(palette.x);
    let end = asfloat(palette.y);
    let keep = saturate((end - distance) / max(end - start, 1e-3));
    return fade_noise(pixel, frame_index) >= keep;
}

// Clip-Koordinaten eines kamerarelativen Punkts des letzten Frames (R6.2): Lage relativ zur Kamera
// dieses Frames, Matrix des letzten Frames ohne Jitter.
float4 previous_clip(Frame* frame, float3 position)
{
    let w = float4(position + frame.previous_offset.xyz, 1.0);
    let vp = frame.previous_view_projection;
    return float4(dot(vp[0], w), dot(vp[1], w), dot(vp[2], w), dot(vp[3], w));
}

// Bewegung eines Pixels in Texturkoordinaten von seinem Ort im letzten Frame zum jetzigen (R6.2),
// aus den Clip-Koordinaten beider Frames; der Jitter dieses Frames fällt heraus.
float2 motion_of(Frame* frame, float4 current, float4 previous)
{
    if (current.w <= 0.0 || previous.w <= 1e-6)
    {
        return float2(0.0, 0.0);
    }
    let d = (current.xy / current.w - frame.jitter.xy) - previous.xy / previous.w;
    return float2(d.x * 0.5, -d.y * 0.5);
}

// Ausgabe der Vorwärts-Pässe: Farbe und Bewegung (R6.2).
struct ForwardOutput
{
    float4 color : SV_Target0;
    // xy Bewegung (R6.2); z Leuchtdichte des indirekten Lichts, w 1, wo es aus den Probes kommt
    // (R6.7, der Denoiser filtert es)
    float4 motion : SV_Target1;
};

// Größter Wert, den das HDR-Ziel (RGBA16F, bis 65504) sicher fasst. Darüber würde ein Pixel
// unendlich, im Tone Mapping schwarz und in TAA und Bloom zu NaN, das sich ausbreitet (R6.2). Ein
// NaN aus der Beleuchtung wird schwarz, nicht zum hellsten Wert.
static const float max_hdr = 60000.0;

float3 clamp_hdr(float3 color)
{
    return select(isnan(color), float3(0.0), min(color, float3(max_hdr)));
}

// Was der Task-Shader an die Mesh-Shader seiner Gruppe gibt.
struct Payload
{
    uint instance;
    uint meshlets[group_meshlets];
};

// Lokale Indizes eines Dreiecks aus seinem Wort.
uint3 unpack_triangle(uint packed)
{
    return uint3(packed & 0xFF, (packed >> 8) & 0xFF, (packed >> 16) & 0xFF);
}

uint meshlet_vertex_count(Meshlet m)
{
    return m.counts & 0xFF;
}

uint meshlet_triangle_count(Meshlet m)
{
    return (m.counts >> 8) & 0xFF;
}
