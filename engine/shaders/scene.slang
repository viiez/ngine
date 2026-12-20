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

// Wie render::detail::GpuSky (R6.4): Atmosphäre, Sonne und Mond, Nebel und die Texturen von
// Himmel und Nebel. Strecken der Atmosphäre in km, des Nebels in m.
struct Sky
{
    // x: Radius des Planeten, y: Radius der Oberkante der Luft, z: Skalenhöhe Rayleigh, w: Mie
    float4 planet;
    // rgb: Streuung Rayleigh je km, w: Anisotropie des Dunsts
    float4 rayleigh;
    // x: Streuung Mie je km, y: Absorption Mie je km, z: Höhe der Kamera über dem Meer in km
    float4 mie;
    // rgb: Absorption Ozon je km
    float4 ozone;
    // rgb: Albedo des Bodens, w: Mindestmaß des Umgebungslichts (Strahldichte)
    float4 ground;
    // xyz: Richtung zur Sonne, w: Sonne über dem Horizont sichtbar (0 bis 1)
    float4 sun;
    // rgb: Sonne über der Atmosphäre (Farbe mal Stärke), w: Helligkeit der Sterne
    float4 sun_illuminance;
    // xyz: Richtung zum Mond, w: sichtbar (0 bis 1)
    float4 moon;
    // rgb: Mond über der Atmosphäre
    float4 moon_illuminance;
    // Zeilen der Drehung von der Welt in den Raum der Sterne
    float4 star_rows[3];
    // x: Dichte des Nebels unterhalb seiner Höhe (1/m, mit Morgennebel), y: Höhe des Nebels
    // relativ zur Kamera (m), z: Abfall je m darüber, w: Anteil des Rauschens
    float4 fog;
    // xyz: Versatz des Rauschens (m, kamerarelativ, eingerastet), w: 1 / Größe der Schwaden
    float4 fog_noise;
    // rgb: Albedo des Nebels, w: Anisotropie
    float4 fog_albedo;
    // Gitter des Nebels: x nahe Grenze, y Z / ln(far / near), z ferne Grenze, w Anteil des neuen
    // Bilds beim Glätten über Bilder
    float4 fog_grid;
    // xyz: Zellen des Nebels, w: Schalter (sky_fog, sky_aerial, sky_fog_lights, sky_fog_history,
    // sky_ambient_sh)
    uint4 fog_cells;
    // Bindlose Indizes: Durchlässigkeit, Mehrfachstreuung, Himmelsansicht, Sampler linear
    // geklemmt
    uint4 textures;
    // Bindlose Indizes (3D): integrierter Nebel, Luftperspektive, Streuung des letzten Bilds;
    // w: Sampler der Himmelsansicht (linear, wiederholt in u)
    uint4 volumes;
    // x: Tiefe der Luftperspektive in km, yz: 1 / Größe des Bilds, w: frei
    float4 aerial;
    // xy: Größe des Bilds, z: Nummer des Bilds (Jitter), w: frei
    float4 screen;
    // Bestrahlung aus dem Himmel als sphärische Harmonische (neun float4) für das Umgebungslicht
    float4* sh;
    uint2 reserved;
};

// Wie render::GpuRayRecord (R6.6, 32 Bytes): BLAS der Instanz in der TLAS (0: keine), erster
// Index ihrer Dreiecke (Adresse), Maske, Art der Eckpunkte und Schalter.
struct RayRecord
{
    // Adresse als zwei Wörter: 64-Bit-Zahlen brauchen shaderInt64, das nur die Stufe Raytracing
    // verlangt (rt.slang: rt_address()).
    uint2 blas;
    uint* indices;
    uint mask;
    uint flags;
    uint2 reserved;
};

static const uint ray_mask_shadow = 1;
static const uint ray_mask_light = 2;
// Schalter in RayRecord::flags (wie render::ray_record_*): ältere Fassung der BLAS, Alpha-Maske.
static const uint ray_record_stale = 0x100;
static const uint ray_record_alpha = 0x200;
static const uint ray_kind_mesh = 0;
static const uint ray_kind_terrain = 1;

// Eine Kaskade der Probes (wie render::detail::GpuProbeCascade, 32 Bytes): Lage der Probe mit der
// kleinsten Zelle relativ zur Kamera (xyz) und Abstand (w); ihre Zelle im Raster der Welt.
struct ProbeCascade
{
    float4 origin;
    int4 cell;
};

// Gitter der Probes für indirektes Licht (R6.6, wie render::detail::GpuProbes, 192 Bytes).
struct ProbeGrid
{
    // xyz: Probes je Achse, w: Kaskaden
    uint4 counts;
    // Bindlose Indizes zum Lesen: Bestrahlung, Abstand, Sampler (linear, geklemmt), frei
    uint4 textures;
    // x: Strahlen je Probe, y: Abstand zwischen aktualisierten Probes, z: erste davon, w: Zahl
    uint4 update;
    // x: Anteil des alten Werts, y: Versatz entlang der Normale (m), z: Versatz zur Kamera (m),
    // w: Helligkeit des indirekten Lichts
    float4 params;
    // Zeilen einer Drehung der Strahlen in diesem Frame
    float4 rotation[3];
    // Zelle der Welt, deren Werte jede Probe hält (int4 je Probe und Kaskade; w = 0: keine)
    int4* cells;
    // Bindlose Indizes zum Schreiben (Storage): Bestrahlung, Abstand
    uint2 storage;
    ProbeCascade cascades[2];
};

static const uint sky_fog = 1;
static const uint sky_aerial = 2;
static const uint sky_fog_lights = 4;
static const uint sky_fog_history = 8;
static const uint sky_ambient_sh = 16;

// Ein Decal (R6.8, wie render::GpuDecal, 112 Bytes): Box, in die ein Bild aus dem Atlas
// projiziert wird.
struct Decal
{
    // Zeilen der Abbildung von kamerarelativen Weltkoordinaten in die Box [-0,5; 0,5]³
    float4 rows[3];
    // xyz: +y der Box in der Welt, w: cos des Winkels, ab dem das Decal ausblendet
    float4 axis;
    // rgb: Farbe, a: Deckung
    float4 color;
    // x: Form (Kachel im Atlas), y: Roughness (negativ: unverändert), zw: cos und sin der Drehung
    float4 params;
    // xyz: Mitte relativ zur Kamera, w: Radius
    float4 bounds;
};

static const uint decal_words = 2;
static const uint decal_shape_count = 5;
// Schalter in Frame::decal_flags: Decals stehen in den Zellen hinter den Lichtern.
static const uint frame_decal_cells = 1;

// Wie render::GpuFrame (848 Bytes).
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
    // Himmel und Nebel (R6.4); null ohne Atmosphäre in der Welt
    Sky* sky;
    // Wind (R6.5, wind.slang). xy: Richtung in der Welt (x, z, normiert), z: Stärke (mittlere
    // Geschwindigkeit / 10 m/s), w: Anteil der Böen
    float4 wind;
    // Feld der Böen dieses Frames: xy Versatz in Metern (x, z, kamerarelativ, eingerastet), z: 1 /
    // Größe der Böen in Metern, w: Zeit in Sekunden (eingerastet)
    float4 wind_noise;
    // Dasselbe für den letzten Frame (Bewegungsvektoren), relativ zur Kamera dieses Frames
    float4 wind_previous;
    // Raytracing (R6.6, rt.slang): Adresse der TLAS (0 ohne, zwei Wörter wie RayRecord::blas) und
    // Gitter der Probes (null ohne)
    uint2 tlas;
    ProbeGrid* probes;
    // x: tan des halben Winkels der Sonne, y: Länge der Schattenstrahlen (m), z: Weite der TLAS
    // (m), w: Schatten der Pflanzen bis (m)
    float4 ray_params;
    // x: Schalter (frame_ray_shadows, frame_ray_probes, frame_ambient_alpha), y: Nummer des
    // Frames (0 ohne TAA), z: Strahlen je Pixel der weichen Schatten, w: frei
    uint4 ray_options;
    // Einträge der Strahlen je Instanz und Instanzen dieses Frames (für Treffer)
    RayRecord* ray_records;
    uint2 ray_instances;
    // Materialien der Netze für die Alpha-Maske in Strahlen (null ohne Raytracing)
    Material* ray_materials;
    uint2 ray_reserved;
    // Feuer, Spuren und Kamera (R6.8): Decals dieses Bilds, Schalter (frame_decal_cells), frei;
    // x: Zahl der Decals, y: Atlas der Decals, z: Sampler linear geklemmt (Decals, Lichtmasken),
    // w: Sampler linear, in u wiederholt (Lichtprofile)
    Decal* decals;
    uint decal_flags;
    uint effects_reserved;
    uint4 effects;
};

static const uint frame_ray_shadows = 1;
static const uint frame_ray_probes = 2;
static const uint frame_ambient_alpha = 4;
// Prüfung: nur das diffuse Umgebungslicht zeigen bzw. die Verdeckung (R6.6).
static const uint frame_show_indirect = 8;
static const uint frame_show_occlusion = 16;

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
