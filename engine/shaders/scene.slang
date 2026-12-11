// Gemeinsame Daten der Szenen-Shader (pbr.slang, shadow.slang, id.slang, terrain.slang, debug.slang): Eckpunkte,
// Materialien, Lichter und die Daten des Frames, wie der Renderer sie in Puffer schreibt. Alle
// Strukturen bestehen aus float4/uint4 oder sind so ausgerichtet, dass die Ausrichtungsregeln
// keine Rolle spielen.

#include "bindless.slang"

static const uint no_texture = 0xFFFFFFFF;
static const uint cascade_count = 4;

// Wie asset::Vertex: 12 Floats ohne Lücken.
struct Vertex
{
    float px, py, pz;
    float nx, ny, nz;
    float tx, ty, tz, tw;
    float u, v;
};

// Wie render::GpuMaterial (96 Bytes).
struct Material
{
    float4 base_color;
    // xyz: Emission, w: Schwelle der Alpha-Maske
    float4 emissive_cutoff;
    // x: Metallic, y: Roughness, z: Stärke der Normalenkarte, w: Stärke der Okklusion
    float4 params;
    // Texturen: Grundfarbe, Metallic-Roughness, Normalen, Okklusion
    uint4 textures;
    // Sampler in derselben Reihenfolge
    uint4 samplers;
    // x: Emissionstextur, y: ihr Sampler, z: Alpha-Modus (0 undurchsichtig, 1 Maske, 2 Blend)
    uint4 extra;
};

// Wie render::GpuLight (64 Bytes).
struct Light
{
    // xyz: Position relativ zur Kamera, w: Reichweite (0 = unbegrenzt)
    float4 position_range;
    // rgb: Farbe mal Stärke, w: Art (0 gerichtet, 1 Punkt, 2 Spot)
    float4 color_type;
    // xyz: Richtung, in die das Licht leuchtet
    float4 direction;
    // x: Faktor, y: Versatz für den Rand des Spotkegels
    float4 spot;
};

// Wie render::GpuShadowView (96 Bytes, R6.3): Blick einer Schattenkarte, Kaskade oder Kachel des
// Atlas.
struct ShadowView
{
    // Zeilen der Matrix von kamerarelativen Welt- in Clip-Koordinaten (bei Kacheln in den Atlas
    // abgebildet)
    float4 rows[4];
    // Kachel im Atlas in Texturkoordinaten: min (xy), max (zw)
    float4 rect;
    // x: Kantenlänge eines Texels in Metern je Meter Abstand, y: nahe Ebene
    float4 params;
};

// Wie render::GpuFrame (688 Bytes).
struct Frame
{
    // Zeilen der Matrix von kamerarelativen Welt- in Clip-Koordinaten
    float4 view_projection[4];
    // xyz: Richtung zur Sonne (normiert)
    float4 sun_direction;
    // rgb: Farbe mal Stärke der Sonne
    float4 sun_color;
    float4 sky_color;
    float4 ground_color;
    // xyz: Blickrichtung der Kamera
    float4 camera_forward;
    // Ende jeder Kaskade und Beginn ihres Übergangs in die nächste (Entfernung entlang der
    // Blickrichtung), Kantenlänge eines Texels in Metern
    float4 cascade_far;
    float4 cascade_blend;
    float4 cascade_texel;
    // Je drei Zeilen der Matrix von kamerarelativen Welt- in Schattenkoordinaten
    float4 cascade_rows[12];
    // Bindlose Indizes der Schattenkarten
    uint4 shadow_maps;
    // x: Zahl der Lichter, y: Schatten an, z: Kaskaden einfärben, w: Sampler für Schattenkarten
    uint4 options;
    // x: Versatz entlang der Normale in Texeln, y: 1 / Auflösung, z: Auflösung
    float4 shadow_params;
    Light* lights;
    // Blicke aller Schattenkarten (R6.3): vier Kaskaden, dahinter die Kacheln des Atlas
    ShadowView* shadow_views;
    // xyz: Anker der Instanzen relativ zur Kamera (R6.1); Instanzen stehen relativ zum Anker
    float4 anchor_offset;
    // Matrix des letzten Frames ohne Jitter (R6.2) und Umkehrung der Matrix dieses Frames ohne
    // Jitter
    float4 previous_view_projection[4];
    float4 inverse_view_projection[4];
    // xyz: Kamera dieses Frames minus Kamera des letzten
    float4 previous_offset;
    // xy: Jitter dieses Frames in NDC, zw: des letzten
    float4 jitter;
    // Lichter im Dunkeln (R6.3). xyz: Zellen des Gitters, w: Schalter (1 Zellen lesen, 2 Zahl der
    // Lichter zeigen)
    uint4 cluster_grid;
    // x: nahe Grenze, y: Z / ln(far / near), zw: Zellen je Pixel in x und y
    float4 cluster_params;
    // x: Atlas der lokalen Schatten (Index), y: seine Kantenlänge, z: Versatz entlang der Normale in
    // Texeln (Bits eines float), w: Zahl der Blicke in shadow_views
    uint4 local_shadows;
    // Bitmasken der Zellen, cluster_words Wörter je Zelle
    uint* cluster_masks;
    uint2 reserved;
};

static const uint cluster_words = 8;
static const uint clusters_on = 1;
static const uint clusters_show_count = 2;

// Wie render::GpuTerrainMaterial (48 Bytes).
struct TerrainMaterial
{
    // xyz: Farbe (linear, Faktor auf die Textur), w: Roughness
    float4 color;
    // x: Meter pro Wiederholung, y: Stärke der Normalen
    float4 params;
    // x: Grundfarbe, y: Normalen, z: Sampler, w: frei
    uint4 textures;
};

float3 transform_point(float4 rows[3], float3 position)
{
    let p = float4(position, 1.0);
    return float3(dot(rows[0], p), dot(rows[1], p), dot(rows[2], p));
}
