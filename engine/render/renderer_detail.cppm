module;

#include <array>
#include <atomic>
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

// Innenleben des Renderers (TD-36, R3.2): RendererCore (Zustand hinter Renderer::Impl) und die
// Daten der Draws, geteilt von renderer.cpp (Ablauf eines Frames), pipelines.cpp (Shader und
// Pipelines), passes.cpp (Schatten, Vorwärts, Tone Mapping, Auswahl), terrain_pass.cpp (Terrain
// und seine Materialien) und driven.cpp (Instanzen, Gruppen, Prüfen der Meshlets, Hi-Z; R3.5). Eine
// interne Partition (wie :console in ngine.core): Nur die Implementierungen importieren sie, wer
// ngine.render importiert, sieht nichts davon. Renderer::Impl selbst wird erst in renderer.cpp
// vervollständigt (MSVC, siehe dort).
module ngine.render:renderer_detail;

import ngine.core;
import ngine.math;
import ngine.rhi;
import ngine.asset;
import ngine.voxel;
import ngine.world;
import ngine.animation;
import :debug_draw;
import :geometry;
import :graph;
import :clusters;
import :local_shadows;
import :materials;
import :meshes;
import :culling;
import :instances;
import :renderer;
import :settings;
import :components;
import :shadows;
import :sky;
import :terrain;
import :vegetation;
import :raytracing;
import :post;
import :impostors;
import :effects;

namespace ngine::render::detail {

inline constexpr rhi::Format hdr_format = rhi::Format::RGBA16Float;
inline constexpr rhi::Format depth_format = rhi::Format::D32Float;
inline constexpr rhi::Format id_format = rhi::Format::R32Uint;
// Bewegung je Pixel in Texturkoordinaten (R6.2); seit R6.7 dazu die Leuchtdichte des indirekten
// Lichts und ob es aus den Probes kommt (für den Denoiser).
inline constexpr rhi::Format motion_format = rhi::Format::RGBA16Float;

// Wie PushConstants in tonemap.slang (96 Bytes).
struct TonemapPush {
    u64 exposure_state = 0;
    u32 hdr = 0;
    u32 bloom = 0;
    u32 lut = 0;
    u32 sampler = 0;
    f32 exposure = 1.0f;
    f32 bloom_intensity = 0.0f;
    f32 sharpen = 0.0f;
    u32 encode_srgb = 0;
    u32 size[2] = {};
    u32 lut_size = 0;
    u32 auto_exposure = 0;
    // Bewegungsvektoren statt des Bilds zeigen (Renderer::show_motion), ihr Index.
    u32 show_motion = 0;
    u32 motion = 0;
    // Kameraeffekte (R6.8): Linsenschmutz (Index), Vignette, Filmkorn, chromatische Aberration,
    // Linsenschmutz (Stärke), Nummer des Bilds, Linsenreflexe (Index und Stärke).
    u32 dirt = 0;
    f32 vignette = 0.0f;
    f32 grain = 0.0f;
    f32 aberration = 0.0f;
    f32 lens_dirt = 0.0f;
    u32 frame_index = 0;
    u32 flare = 0;
    f32 lens_flare = 0.0f;
};
static_assert(sizeof(TonemapPush) == 96);

// Wie FlarePush in flare.slang (48 Bytes, R6.8): Linsenreflexe aus einer Stufe des Bloom.
struct FlarePush {
    u64 exposure_state = 0;
    u32 source = 0;
    u32 target = 0;
    u32 sampler = 0;
    u32 auto_exposure = 0;
    u32 size[2] = {};
    // Faktor auf das Bild (Kamera), Schwelle und größter Anteil darüber (beide nach der
    // Belichtung), Zahl der Geister.
    f32 exposure = 1.0f;
    f32 threshold = 12.0f;
    f32 cap = 2.0f;
    u32 ghosts = 5;
};
static_assert(sizeof(FlarePush) == 48);

// Wie TaaPush in taa.slang (64 Bytes). size ist die Größe des Ziels, input_size die der Szene
// (R6.7, kleiner beim Hochskalieren).
struct TaaPush {
    u64 frame = 0;
    u32 color = 0;
    u32 depth = 0;
    u32 motion = 0;
    u32 history = 0;
    u32 target = 0;
    u32 sampler = 0;
    u32 size[2] = {};
    u32 valid = 0;
    f32 current_weight = 0.1f;
    u32 input_size[2] = {};
    u32 reserved[2] = {};
};
static_assert(sizeof(TaaPush) == 64);

// Wie BloomPush in bloom.slang (32 Bytes).
struct BloomPush {
    u32 source = 0;
    u32 detail = 0;
    u32 target = 0;
    u32 sampler = 0;
    u32 size[2] = {};
    u32 first = 0;
    f32 scatter = 0.7f;
};
static_assert(sizeof(BloomPush) == 32);

// Wie ExposurePush in exposure.slang (64 Bytes).
struct ExposurePush {
    u64 histogram = 0;
    u64 state = 0;
    u32 size[2] = {};
    u32 source = 0;
    f32 log_min = -10.0f;
    f32 log_range = 20.0f;
    f32 exposure_min = 1.0f;
    f32 exposure_max = 1.0f;
    f32 adapt = 1.0f;
    f32 low_percent = 0.5f;
    f32 high_percent = 0.95f;
    // Mittlere Helligkeit, auf die die Belichtung zielt.
    f32 key = 0.4f;
    u32 reserved = 0;
};
static_assert(sizeof(ExposurePush) == 64);

// Was die Nachbearbeitung in einem Frame tut (R6.2), aus Renderer und PostProcess der Kamera.
struct PostFrame {
    bool taa = false;
    f32 sharpen = 0.0f;
    bool bloom = false;
    u32 bloom_levels = 0;
    f32 bloom_intensity = 0.0f;
    bool auto_exposure = false;
    f32 exposure_min = 1.0f;
    f32 exposure_max = 1.0f;
    // Mittlere Helligkeit, auf die die Belichtung zielt (mit der Korrektur der Kamera).
    f32 exposure_key = 0.4f;
    // Anteil, um den sich die Belichtung in diesem Frame dem Ziel nähert.
    f32 adapt = 1.0f;
    bool grading = false;
    // Bewegungsvektoren statt des Bilds zeigen.
    bool show_motion = false;
    // Einstellungen der Kamera, wenn sie welche hat (für die Farbtabelle).
    std::optional<PostProcess> settings;
    // Kameraeffekte (R6.8, nur mit Renderer::camera_effects): eigene Pässe für Tiefenschärfe und
    // Bewegungsunschärfe mit ihren Proben, der Rest im Tone Mapping. near_plane: nahe Ebene der
    // Kamera (Tiefe aus dem Tiefenpuffer).
    bool depth_of_field = false;
    bool motion_blur = false;
    u32 dof_samples = 16;
    u32 motion_blur_samples = 8;
    f32 vignette = 0.0f;
    f32 grain = 0.0f;
    f32 aberration = 0.0f;
    f32 lens_dirt = 0.0f;
    // Linsenreflexe (nur mit Bloom): eigener Pass auf einer Stufe des Bloom.
    f32 lens_flare = 0.0f;
    f32 near_plane = 0.1f;
};

// Wie CameraPush in camera.slang (80 Bytes, R6.8).
struct CameraPush {
    u64 frame = 0;
    u32 color = 0;
    u32 depth = 0;
    u32 motion = 0;
    u32 target = 0;
    u32 sampler = 0;
    u32 samples = 1;
    u32 size[2] = {};
    u32 input_size[2] = {};
    f32 focus_distance = 10.0f;
    f32 focus_range = 4.0f;
    f32 blur = 0.0f;
    f32 near = 0.1f;
    f32 shutter = 0.0f;
    f32 max_length = 0.05f;
    u32 frame_index = 0;
    u32 reserved = 0;
};
static_assert(sizeof(CameraPush) == 80);

// --- Partikel (R6.8, REND-21, ADR 0063) ----------------------------------------------------------

// Wie Particle in particles.slang (96 Bytes).
struct GpuParticle {
    math::Vec4 position_age;
    math::Vec4 velocity_life;
    math::Vec4 params;
    math::Vec4 light;
    math::Vec4 fog_scale;
    math::Vec4 fog_add;
};
static_assert(sizeof(GpuParticle) == 96);

// Wie Emitter in particles.slang (160 Bytes).
struct GpuEmitter {
    math::Vec4 position;
    math::Vec4 axis;
    math::Vec4 motion;
    math::Vec4 life;
    math::Vec4 size;
    math::Vec4 color_start;
    math::Vec4 color_end;
    math::Vec4 look;
    u32 range[4] = {};
    u32 seed[4] = {};
};
static_assert(sizeof(GpuEmitter) == 160);

// Schalter in GpuEmitter::seed[2] (wie in particles.slang).
inline constexpr u32 emitter_additive = 1;
inline constexpr u32 emitter_stretch = 2;
inline constexpr u32 emitter_fresh = 4;
// Wörter am Anfang des Sortierpuffers: Fächer, Zahl der lebenden, frei (wie sort_header).
inline constexpr u32 particle_sort_header = particle_sort_bins + 4;
// Wörter des Befehlspuffers: DrawIndexedCommand, ab Wort 8 die Zahl der Befehle.
inline constexpr u64 particle_command_bytes = 12 * sizeof(u32);
inline constexpr u64 particle_count_offset = 8 * sizeof(u32);

// Wie ParticlePush in particles.slang (96 Bytes).
struct ParticlePush {
    u64 frame = 0;
    u64 particles = 0;
    u64 emitters = 0;
    u64 sort = 0;
    u64 command = 0;
    u32 emitter = 0;
    u32 capacity = 0;
    f32 dt = 0.0f;
    u32 atlas = 0;
    u32 sampler = 0;
    u32 depth = 0;
    math::Vec4 shift;
    u32 view[4] = {};
};
static_assert(sizeof(ParticlePush) == 96);
static_assert(sizeof(ParticlePush) <= rhi::max_push_constant_size);

// Ein Emitter über Bilder: sein Bereich im Puffer, wie viele Partikel er nach der Zeit der Welt
// schon erzeugt hat, wo er als Nächstes schreibt, Seed, ob der Bereich neu ist (alte Partikel
// ungültig), ob er im letzten Bild lief (Ausbruch beim Einschalten) und wann er zuletzt gebraucht
// wurde.
struct EmitterState {
    ParticleRange range;
    u64 emitted = 0;
    u32 next = 0;
    u32 seed = 0;
    bool fresh = true;
    bool was_active = false;
    u64 last_used = 0;
};

// Was die Partikel in einem Frame tun, festgelegt in prepare_particles().
struct ParticleFrame {
    bool active = false;
    // Emitter dieses Bilds (in emitter_buffers[slot]) und ihre größte Zahl an Plätzen.
    u32 emitters = 0;
    u32 largest = 0;
    f32 dt = 0.0f;
    // xyz: Sprung des Ankers seit dem letzten Bild der Partikel, w: Zeit der Welt (gekürzt).
    math::Vec4 shift;
    bool soft = true;
    f32 near_plane = 0.1f;
};

// Wie ClusterPush in clusters.slang (112 Bytes, R6.3).
struct ClusterPush {
    u64 frame = 0;
    u64 masks = 0;
    math::Vec4 right;
    math::Vec4 up;
    math::Vec4 forward;
    // tan der halben Breite und Höhe, nahe Grenze, ln(far / near).
    math::Vec4 params;
    // Zellen in x, y, z und Zahl der Lichter.
    u32 grid[4] = {};
    // Zahl der Decals (R6.8), ihre Bitmasken hinter denen der Lichter.
    u32 decals[4] = {};
};
static_assert(sizeof(ClusterPush) == 112);
static_assert(sizeof(ClusterPush) <= rhi::max_push_constant_size);

// Himmel und Nebel eines Frames (R6.4), wie Sky in scene.slang (352 Bytes). Strecken der
// Atmosphäre in km, des Nebels in m.
struct GpuSky {
    math::Vec4 planet;
    math::Vec4 rayleigh;
    math::Vec4 mie;
    math::Vec4 ozone;
    math::Vec4 ground;
    math::Vec4 sun;
    math::Vec4 sun_illuminance;
    math::Vec4 moon;
    math::Vec4 moon_illuminance;
    math::Vec4 star_rows[3];
    math::Vec4 fog;
    math::Vec4 fog_noise;
    math::Vec4 fog_albedo;
    math::Vec4 fog_grid;
    u32 fog_cells[4] = {};
    u32 textures[4] = {};
    u32 volumes[4] = {};
    math::Vec4 aerial;
    math::Vec4 screen;
    u64 sh = 0;
    u64 reserved = 0;
};
static_assert(sizeof(GpuSky) == 352);

// Schalter in GpuSky::fog_cells[3] (wie in scene.slang).
inline constexpr u32 sky_fog = 1;
inline constexpr u32 sky_aerial = 2;
inline constexpr u32 sky_fog_lights = 4;
inline constexpr u32 sky_fog_history = 8;
inline constexpr u32 sky_ambient_sh = 16;

// Größen der Tabellen und Gitter der Atmosphäre (Hillaire 2020).
inline constexpr rhi::Extent2D transmittance_size{256, 64};
inline constexpr rhi::Extent2D multiscatter_size{32, 32};
inline constexpr rhi::Extent2D sky_view_size{192, 108};
inline constexpr u32 aerial_cells = 32;
// Tiefe der Luftperspektive in km.
inline constexpr f32 aerial_distance = 32.0f;

// Wie SkyPush in atmosphere.slang und FogPush in fog.slang (je 32 Bytes).
struct SkyPush {
    u64 frame = 0;
    u32 target = 0;
    u32 source = 0;
    u32 size[2] = {};
    // Streuung des letzten Bilds (nur FogPush beim Glätten).
    u32 history = 0;
    u32 reserved = 0;
};
static_assert(sizeof(SkyPush) == 32);

// Was Himmel und Nebel in einem Frame tun (R6.4), festgelegt in Renderer::add_passes().
struct SkyFrame {
    // Die Welt hat Tageszeit und Atmosphäre, und der Himmel ist an.
    bool active = false;
    // Tabellen der Durchlässigkeit und Mehrfachstreuung neu rechnen.
    bool tables = false;
    bool aerial = false;
    bool fog = false;
    // Über Bilder glätten (Renderer::fog_temporal); fog_history: das letzte Bild gilt.
    bool fog_temporal = false;
    bool fog_history = false;
    u32 fog_cells[3] = {};
    // Streuung dieses Frames und des letzten im Wechsel (Index in RendererCore::fog_scatter).
    u32 fog_current = 0;
};

// Eine Kachel im Atlas der lokalen Schatten in diesem Frame (R6.3): ihre Aufgabe beim Prüfen und
// Zeichnen, ihr Blick in GpuFrame::shadow_views und ihr Rechteck.
struct LocalShadowTile {
    u32 job = 0;
    u32 view = 0;
    AtlasTile tile;
};

struct DebugPush {
    u64 lines = 0;
    u64 frame = 0;
    f32 viewport[2] = {};
    f32 width = 1.0f;
    u32 reserved = 0;
};

struct PickRequest {
    u32 x = 0;
    u32 y = 0;
};

// --- GPU-getriebenes Zeichnen (R3.5, ADR 0043) -----------------------------------------------

// Kategorien der Gruppen von Meshlets. Jede hat eigene Pipelines: Vorwärts, Schatten, ID-Puffer.
// Durchsichtige Teilnetze (seit R6.1, TD-43) haben je Instanz einen eigenen Bereich: Geprüft werden
// sie wie alle anderen, gezeichnet nach dem Undurchsichtigen sortiert von hinten nach vorn
// (BlendDraw); Schatten werfen sie mit Alpha-Maske.
enum class Category : u8 {
    Terrain,
    Opaque,
    Masked,
    OpaqueDoubleSided,
    MaskedDoubleSided,
    Blend,
    BlendDoubleSided
};
inline constexpr u32 category_count = 7;

[[nodiscard]] constexpr bool is_blend(Category category) {
    return category == Category::Blend || category == Category::BlendDoubleSided;
}

// Push Constants aller Stufen des GPU-getriebenen Zeichnens, wie driven.slang sie liest.
struct DrivenPush {
    u64 frame = 0;
    u64 instances = 0;
    u64 groups = 0;
    u64 view = 0;
    u64 materials = 0;
    u64 terrain_materials = 0;
    u64 commands = 0;
    u64 counters = 0;
    u64 stats = 0;
    u32 first_group = 0;
    u32 command_base = 0;
    u32 counter_base = 0;
    // Nur Schatten: die Kaskade, in die gezeichnet wird.
    u32 cascade = 0;
    u32 reserved[4] = {};
};
static_assert(sizeof(DrivenPush) == 104);
static_assert(sizeof(DrivenPush) <= rhi::max_push_constant_size);

// Wie SkinningPush in skinning.slang (48 Bytes).
struct SkinningPush {
    u64 source = 0;
    u64 skin = 0;
    u64 target = 0;
    u64 palette = 0;
    u32 vertex_count = 0;
    u32 joint_count = 0;
    u32 reserved[2] = {};
};
static_assert(sizeof(SkinningPush) == 48);

// Ein Netz, das der Skinning-Pass in diesem Frame verformt.
struct SkinJob {
    SkinningPush push;
    // Block des Geometriepuffers mit dem Ziel (für die Barriere danach).
    const rhi::Buffer* target = nullptr;
};

struct HizPush {
    u32 source = 0;
    u32 target = 0;
    u32 source_size[2] = {};
    u32 target_size[2] = {};
    u32 reserved[2] = {};
};

// Wer Meshlets prüft und zeichnet: jede Aufgabe mit eigener Sicht, eigenen Befehlen und Zählern.
// Hinter den festen Aufgaben folgen seit R6.3 die Kacheln der lokalen Schatten (first_local_job +
// Nummer der Kachel); RendererCore::job_total zählt alle eines Frames.
enum class Job : u8 { Forward, ForwardLate, Shadow0, Shadow1, Shadow2, Shadow3, Pick };
inline constexpr u32 job_count = 7;
inline constexpr u32 first_local_job = job_count;
// Blicke in GpuFrame::shadow_views: vier Kaskaden, dann die Kacheln (höchstens 8 Spots und
// 5 Punktlichter zu je 6 Seiten).
inline constexpr u32 max_shadow_views = 4 + atlas_spot_tiles + atlas_point_lights * 6;

// Blöcke der Statistik (je stat_words Zähler): Kamera, Schatten (alle Kaskaden), ID-Puffer. Die
// Zähler eines Blocks wie in cull.slang: geprüft, Stumpf, Kegel, verdeckt, gezeichnet, Dreiecke.
inline constexpr u32 stat_block_count = 3;
inline constexpr u32 stat_words = 8;
inline constexpr u64 stat_bytes = u64{stat_block_count} * stat_words * sizeof(u32);

// Gruppen einer Kategorie, deren Indizes in einem Block der Geometrie liegen: im Rückfallpfad ein
// indirekter Draw mit Zähler, Befehle ab command_start.
struct Region {
    Category category = Category::Terrain;
    u32 block = 0;
    const rhi::Buffer* index_buffer = nullptr;
    u32 command_start = 0;
    u32 max_commands = 0;
    // Gruppen des Bereichs (für durchsichtige im Mesh-Shader-Pfad ein eigener Aufruf).
    u32 first_group = 0;
    u32 group_count = 0;
};

// Gruppen einer Kategorie (im Mesh-Shader-Pfad ein Aufruf von draw_mesh_tasks()).
struct GroupRange {
    u32 first = 0;
    u32 count = 0;
};

// Ein durchsichtiges Teilnetz dieses Frames: seine Instanz und der Abstand der Mitte des
// Teilnetzes zur Kamera (Reihenfolge beim Zeichnen).
struct BlendDraw {
    u32 instance = 0;
    f32 distance = 0.0f;
};

// Pipelines je Kategorie für eine Art von Pass.
using CategoryPipelines = std::array<const rhi::Pipeline*, category_count>;

// Puffer eines Frame-Platzes für das GPU-getriebene Zeichnen.
struct DrivenBuffers {
    std::unique_ptr<rhi::Buffer> instances;
    std::unique_ptr<rhi::Buffer> groups;
    std::unique_ptr<rhi::Buffer> views;
    // GPU: Befehle des Rückfallpfads; Statistik und Zähler der Befehle.
    std::unique_ptr<rhi::Buffer> commands;
    std::unique_ptr<rhi::Buffer> counters;
    // CPU: Kopie der Statistik.
    std::unique_ptr<rhi::Buffer> readback;
    bool readback_pending = false;
    // Struktur der Instanzen, deren Gruppen in groups stehen (TD-46); leer: neu schreiben.
    std::optional<u64> groups_structure;
};

// Eine Tiefenpyramide (Hi-Z): je Stufe eine Textur.
struct HizSet {
    std::vector<std::unique_ptr<rhi::Texture>> levels;
    // Inhalt gültig (die Texturen sind im Zustand ShaderRead).
    bool valid = false;
};

// --- Raytracing und globale Beleuchtung (R6.6, ADR 0061) ---------------------------------------

// Wie TlasPush in raytracing.slang (48 Bytes).
struct TlasPush {
    u64 instances = 0;
    u64 records = 0;
    u64 output = 0;
    u32 count = 0;
    // Weite der TLAS in Metern.
    f32 distance = 0.0f;
    // Kamera relativ zum Anker.
    math::Vec4 camera;
    // BLAS für leere Plätze (Maske 0).
    u64 empty = 0;
    u64 reserved = 0;
};
static_assert(sizeof(TlasPush) == 64);
static_assert(sizeof(TlasPush) <= rhi::max_push_constant_size);

// Wie ProbePush in probes.slang (32 Bytes).
struct ProbePush {
    u64 frame = 0;
    u64 rays = 0;
    u64 materials = 0;
    u64 terrain_materials = 0;
};
static_assert(sizeof(ProbePush) == 32);

// Wie OcclusionPush in occlusion.slang (64 Bytes).
struct OcclusionPush {
    u64 frame = 0;
    u32 depth = 0;
    u32 source = 0;
    u32 occlusion = 0;
    u32 target = 0;
    u32 size[2] = {};
    f32 radius = 1.0f;
    f32 strength = 1.0f;
    u32 samples = 1;
    // Verlauf über Bilder (TD-85): Bewegungsvektoren, letzter Verlauf, neuer Verlauf (Storage);
    // history_flags Bit 0: der letzte gilt, Bit 1: neuen schreiben.
    u32 motion = 0;
    u32 history = 0;
    u32 history_target = 0;
    u32 history_flags = 0;
    u32 reserved = 0;
};
static_assert(sizeof(OcclusionPush) == 64);

// Wie DenoisePush in denoise.slang (96 Bytes, R6.7).
struct DenoisePush {
    u64 frame = 0;
    u32 depth = 0;
    u32 motion = 0;
    u32 occlusion = 0;
    u32 history_a = 0;
    u32 history_b = 0;
    u32 tiles = 0;
    u32 source = 0;
    u32 hdr = 0;
    u32 geometry = 0;
    u32 target = 0;
    u32 target_a = 0;
    u32 target_b = 0;
    u32 size[2] = {};
    u32 flags = 0;
    u32 step = 1;
    f32 max_history = 32.0f;
    f32 strength = 1.0f;
    u32 tile_size[2] = {};
    u32 reserved = 0;
};
static_assert(sizeof(DenoisePush) == 96);
static_assert(sizeof(DenoisePush) <= rhi::max_push_constant_size);
inline constexpr u32 denoise_valid = 1;
inline constexpr u32 denoise_occlusion = 2;
inline constexpr u32 denoise_indirect = 4;
inline constexpr u32 denoise_apply = 8;
// Kantenlänge der Kacheln der Bewegung (wie denoise_tile in denoise.slang).
inline constexpr u32 denoise_tile = 8;

// Wie ProbeCascade in scene.slang (32 Bytes): Lage der Probe mit der kleinsten Zelle relativ zur
// Kamera (xyz), Abstand (w), ihre Zelle in der Welt.
struct GpuProbeCascade {
    math::Vec4 origin;
    i32 cell[4] = {};
};
static_assert(sizeof(GpuProbeCascade) == 32);

// Wie ProbeGrid in scene.slang (192 Bytes).
struct GpuProbes {
    // Probes je Achse, Kaskaden.
    u32 counts[4] = {};
    // Bindlose Indizes zum Lesen: Bestrahlung, Abstand, Sampler (linear, geklemmt).
    u32 textures[4] = {};
    // Strahlen je Probe, Schritt, erste und Zahl der Probes dieses Bilds.
    u32 update[4] = {};
    // Anteil des alten Werts, Versatz entlang der Normale und zur Kamera (in Abständen der
    // Probes), Helligkeit.
    math::Vec4 params;
    math::Vec4 rotation[3];
    u64 cells = 0;
    // Bindlose Indizes zum Schreiben: Bestrahlung, Abstand.
    u32 storage[2] = {};
    GpuProbeCascade cascades[max_probe_cascades];
};
static_assert(sizeof(GpuProbes) == 192);

// Ein BLAS-Bau dieses Frames: Ziel, Dreiecke, Art und Platz im Arbeitsspeicher; barrier: vorher
// auf frühere Bauten warten (der Arbeitsspeicher wird wiederverwendet).
struct BlasJob {
    rhi::AccelerationStructure* target = nullptr;
    rhi::BlasTriangles triangles;
    rhi::BuildPreference preference = rhi::BuildPreference::FastTrace;
    u64 scratch_offset = 0;
    bool barrier = false;
};

// Was Raytracing und globale Beleuchtung in einem Frame tun, festgelegt in prepare_rays().
struct RayFrame {
    // TLAS wird gebaut (Stufe Raytracing da, eingeschaltet, Kamera vorhanden).
    bool active = false;
    // Plätze in der TLAS (Instanzen der Tabelle), ihre Weite in Metern und die Kamera relativ
    // zum Anker.
    u32 instances = 0;
    f32 distance = 0.0f;
    math::Vec4 camera;
    // Weiche Schatten per Strahl, Probes (ohne: Umgebungslicht aus dem Himmel).
    bool shadows = false;
    bool probes = false;
    // Verdeckung: 0 aus, 1 im Bildraum, 2 per Strahl; Weite (m), Stärke, Proben bzw. Strahlen
    // je Pixel.
    u32 occlusion = 0;
    f32 occlusion_radius = 1.0f;
    f32 occlusion_strength = 1.0f;
    u32 occlusion_samples = 1;
    // Probes dieses Bilds.
    ProbeUpdate probe_update;
    u32 probe_rays = 0;
    // Adresse der Werte der Probes in diesem Platz.
    u64 probe_address = 0;
    // Denoiser (R6.7): läuft (mit Verdeckung und/oder indirektem Licht), filtert das indirekte
    // Licht (nur mit Probes), Stufen des Filters im Bild, längster Verlauf in Bildern.
    bool denoise = false;
    bool denoise_indirect = false;
    u32 denoise_passes = 0;
    f32 denoise_history = 32.0f;

    // Der Vorwärts-Pass lässt das Umgebungslicht für einen Pass danach offen (Alpha des HDR-Ziels):
    // Verdeckung oder Denoiser.
    [[nodiscard]] bool ambient_pass() const noexcept {
        return occlusion != 0 || (denoise && denoise_indirect);
    }
};

// Was die Passes eines Frames brauchen, festgelegt in Renderer::add_passes().
struct FrameInfo {
    rhi::Buffer* frame_buffer = nullptr;
    u64 frame_address = 0;
    bool shadows_on = false;
    u32 shadow_resolution = 0;
    // Größe der Szene (alles bis zum TAA) und des Ziels (TAA, Nachbearbeitung, Tone Mapping); seit
    // R6.7 ist die Szene beim Hochskalieren kleiner.
    rhi::Extent2D extent;
    rhi::Extent2D output_extent;
    u64 lines_address = 0;
    math::Vec3 sky_color;
    f32 exposure = 1.0f;
    u64 terrain_materials = 0;
    // Puffer des GPU-getriebenen Zeichnens in diesem Frame.
    DrivenBuffers* driven = nullptr;
    bool mesh_shaders = false;
    // Hi-Z: dieser Frame baut hiz[hiz_current], phase zwei läuft.
    bool occlusion = false;
    u32 hiz_current = 0;
    rhi::Extent2D hiz_extent;
    u32 hiz_levels = 0;
    // Lichter im Dunkeln (R6.3): Atlas der lokalen Schatten (Kantenlänge, 0 ohne Kacheln), Zellen
    // der Lichter (0: kein Pass) und die Werte ihres Compute-Passes.
    u32 atlas_resolution = 0;
    u32 cluster_count = 0;
    ClusterPush clusters;
    // Himmel und Nebel (R6.4).
    SkyFrame sky;
    // Raytracing und globale Beleuchtung (R6.6).
    RayFrame rays;
    // Partikel (R6.8).
    ParticleFrame particles;
};

// --- Vegetation (R6.5, ADR 0060) ---------------------------------------------------------------

// Wie GrassParams in grass.slang (80 Bytes).
struct GpuGrass {
    // rgb: Farbe am Fuß, w: Höhe eines Halms in Metern.
    math::Vec4 color_base;
    // rgb: Farbe an der Spitze, w: Breite eines Halms in Metern.
    math::Vec4 color_tip;
    // Halme je m², kleinstes y der Normale, Ausschlag der Spitze, Ende in Metern.
    math::Vec4 params;
    // x: Beginn des Ausdünnens in Metern.
    math::Vec4 fade;
    // Bitmaske der Materialien 0 bis 31 und 32 bis 63.
    u32 materials[4] = {};
};
static_assert(sizeof(GpuGrass) == 80);

// Wie GrassPush in grass.slang (80 Bytes).
struct GrassPush {
    u64 frame = 0;
    u64 params = 0;
    u64 vertices = 0;
    u64 indices = 0;
    // xyz: Ecke des Chunks relativ zur Kamera, w: Meter pro Voxel.
    math::Vec4 corner;
    u32 palette[2] = {};
    u32 triangles = 0;
    u32 seed = 0;
    u32 slots = 0;
    u32 reserved[3] = {};
};
static_assert(sizeof(GrassPush) == 80);
static_assert(sizeof(GrassPush) <= rhi::max_push_constant_size);

// Höchstens so viele Tabellen der Vegetation gleichzeitig (Werte des Grases je Tabelle).
inline constexpr u32 max_plant_sets = 4;

// Ein Chunk mit Gras in diesem Frame; frame und params setzt der Pass.
struct GrassDraw {
    GrassPush push;
    // Index der Werte im Puffer dieses Frames (eine Tabelle der Vegetation).
    u32 params = 0;
};

// Ein Chunk, den collect_terrain() in diesem Frame gesetzt hat; Pflanzen und Gras folgen ihm.
struct DrawnChunk {
    const world::TerrainData* data = nullptr;
    u64 entity = 0;
    math::DVec3 base;
    voxel::ChunkCoord coord;
    const TerrainChunkGpu* gpu = nullptr;
};

// Eine Pflanzenart auf der GPU: Netz im MeshStore (Teilnetz 0 Stamm, 1 Krone; leere fehlen) und
// was die Instanzen brauchen.
// Atlas eines Impostors, der im Hintergrund entsteht (R6.7), in kleinen Jobs: einer baut die
// Form aus desc und legt den Atlas an, je Ansicht einer rastert ihre Kachel, die letzte Ansicht
// startet je Textur einen Job für die Mip-Stufen, der letzte davon setzt baked. So hält auch ein
// Hauptthread, der beim Warten auf andere Jobs einen davon übernimmt, nur kurz an. Der
// Hauptthread liest die Ergebnisse erst, wenn baked gilt, lädt sie im Hintergrund hoch (ticket)
// und gibt den Impostor frei, sobald der Upload erledigt ist.
struct ImpostorBake {
    world::VegetationKind desc;
    // Form und ihre Teile (Spannen in model).
    PlantModel model;
    std::vector<ImpostorPart> parts;
    // Ergebnis: Kugel und Ansichten, Mip-Ketten beider Texturen (RGBA8).
    ImpostorAtlas atlas;
    u32 levels = 0;
    std::vector<std::byte> albedo;
    std::vector<std::byte> normal;
    // Offene Ansichten bzw. Mip-Ketten.
    std::atomic<u32> views_left{0};
    std::atomic<u32> chains_left{0};
    std::atomic<bool> baked{false};
    // Nur im Hauptthread: Texturen im MaterialStore, solange ihr Upload läuft.
    std::optional<u32> albedo_texture;
    std::optional<u32> normal_texture;
    rhi::UploadTicket ticket;
};

struct PlantKindGpu {
    std::optional<u32> mesh;
    f32 height = 0.0f;
    f32 radius = 0.0f;
    // Impostor (R6.7): Atlas mit Grundfarbe und Normale im MaterialStore (nur eingebaute Formen),
    // Ansichten je Achse, Kugel um das Netz. Gilt erst, wenn der Atlas fertig und hochgeladen ist;
    // bis dahin ist die Art bis zum Ende ihrer Weite ein Netz.
    std::optional<u32> impostor_albedo;
    std::optional<u32> impostor_normal;
    u32 impostor_frames = 0;
    math::Vec4 impostor_sphere;
    // Atlas, der gerade entsteht, und ob es einmal misslang (dann kein neuer Versuch).
    std::shared_ptr<ImpostorBake> impostor_bake;
    bool impostor_failed = false;
};

// Höchstens so viele Arten je Tabelle zeichnet der Renderer.
inline constexpr u32 max_plant_kinds = 32;

// Wie ImpostorKind in impostor.slang (48 Bytes, R6.7).
struct GpuImpostorKind {
    // Mitte (im Netz) und Radius der Kugel.
    math::Vec4 sphere;
    // Grundfarbe, Normale (bindlos), Ansichten je Achse, Sampler.
    u32 textures[4] = {};
    // Einblenden von, bis (dort endet das Netz), Ausblenden von, bis (Ende der Weite der Art).
    f32 fade[4] = {};
};
static_assert(sizeof(GpuImpostorKind) == 48);

// Wie ImpostorPlant in impostor.slang (32 Bytes): Fußpunkt relativ zum Anker, Größe, Drehung um die
// Hochachse, Art.
struct GpuImpostorPlant {
    math::Vec4 position;
    f32 yaw_cos = 1.0f;
    f32 yaw_sin = 0.0f;
    u32 kind = 0;
    u32 reserved = 0;
};
static_assert(sizeof(GpuImpostorPlant) == 32);

// Wie ImpostorPush in impostor.slang (32 Bytes).
struct ImpostorPush {
    u64 frame = 0;
    u64 plants = 0;
    u64 kinds = 0;
    u32 count = 0;
    u32 reserved = 0;
};
static_assert(sizeof(ImpostorPush) == 32);

// Pflanzen eines Chunks als Impostor auf der GPU, neu nur bei neuer Fassung (wie die Blöcke der
// Instanztabelle).
struct ImpostorChunk {
    u64 version = 0;
    std::unique_ptr<rhi::Buffer> plants;
    u32 count = 0;
    u64 last_used = 0;
};

// Netze der Arten einer Tabelle der Vegetation und die Werte ihres Grases.
struct PlantSet {
    world::VegetationTable table;
    std::vector<PlantKindGpu> kinds;
    std::vector<u32> materials;
    u64 last_used = 0;
};

// Lader für ColorTexture und DataTexture (textures.cpp), aus register_loaders().
void register_texture_loaders(asset::ResourceManager& resources, Renderer& renderer,
                              const asset::AssetCache* cache, asset::ImageCooker cook);

} // namespace ngine::render::detail

namespace ngine::render {

struct RendererCore {
    rhi::Device* device = nullptr;
    rhi::Format target_format = rhi::Format::Unknown;
    GeometryBuffer geometry;
    MeshStore meshes;
    TerrainMeshes terrain_meshes;
    MaterialStore materials;
    DebugDraw debug;
    std::unique_ptr<rhi::Shader> pbr_vertex;
    std::unique_ptr<rhi::Shader> pbr_fragment;
    std::unique_ptr<rhi::Shader> shadow_vertex;
    std::unique_ptr<rhi::Shader> shadow_fragment;
    std::unique_ptr<rhi::Shader> debug_vertex;
    std::unique_ptr<rhi::Shader> debug_fragment;
    std::unique_ptr<rhi::Shader> fullscreen_vertex;
    std::unique_ptr<rhi::Shader> tonemap_fragment;
    std::unique_ptr<rhi::Shader> id_vertex;
    std::unique_ptr<rhi::Shader> id_fragment;
    std::unique_ptr<rhi::Shader> terrain_vertex;
    std::unique_ptr<rhi::Shader> terrain_fragment;
    std::unique_ptr<rhi::Shader> terrain_shadow_vertex;
    std::unique_ptr<rhi::Shader> terrain_id_vertex;
    std::unique_ptr<rhi::Shader> terrain_id_fragment;
    std::unique_ptr<rhi::Shader> cull_compute;
    std::unique_ptr<rhi::Shader> hiz_compute;
    std::unique_ptr<rhi::Shader> skinning_compute;
    // Bildaufbau (R6.2).
    std::unique_ptr<rhi::Shader> taa_compute;
    std::unique_ptr<rhi::Shader> bloom_downsample;
    std::unique_ptr<rhi::Shader> bloom_upsample;
    std::unique_ptr<rhi::Shader> exposure_histogram;
    std::unique_ptr<rhi::Shader> exposure_average;
    // Lichter in Zellen (R6.3).
    std::unique_ptr<rhi::Shader> cluster_compute;
    // Himmel, Tag-Nacht und Nebel (R6.4).
    std::unique_ptr<rhi::Shader> transmittance_compute;
    std::unique_ptr<rhi::Shader> multiscatter_compute;
    std::unique_ptr<rhi::Shader> sky_view_compute;
    std::unique_ptr<rhi::Shader> aerial_compute;
    std::unique_ptr<rhi::Shader> sky_sh_compute;
    std::unique_ptr<rhi::Shader> sky_vertex;
    std::unique_ptr<rhi::Shader> sky_fragment;
    std::unique_ptr<rhi::Shader> fog_inject_compute;
    std::unique_ptr<rhi::Shader> fog_resolve_compute;
    std::unique_ptr<rhi::Shader> fog_integrate_compute;
    // Gras (R6.5).
    std::unique_ptr<rhi::Shader> grass_vertex;
    std::unique_ptr<rhi::Shader> grass_fragment;
    std::unique_ptr<rhi::Shader> impostor_vertex;
    std::unique_ptr<rhi::Shader> impostor_fragment;
    std::unique_ptr<rhi::Shader> impostor_rt_fragment;
    // Raytracing (R6.6): Varianten der Vorwärts-Pässe mit Ray Queries (nur mit der Stufe), TLAS,
    // Probes, Verdeckung.
    std::unique_ptr<rhi::Shader> pbr_rt_fragment;
    std::unique_ptr<rhi::Shader> terrain_rt_fragment;
    std::unique_ptr<rhi::Shader> grass_rt_fragment;
    std::unique_ptr<rhi::Shader> tlas_instances_compute;
    std::unique_ptr<rhi::Shader> probe_trace_compute;
    std::unique_ptr<rhi::Shader> probe_update_compute;
    std::unique_ptr<rhi::Shader> occlusion_rt_compute;
    std::unique_ptr<rhi::Shader> occlusion_compute;
    std::unique_ptr<rhi::Shader> occlusion_apply_compute;
    std::unique_ptr<rhi::Shader> denoise_motion_compute;
    std::unique_ptr<rhi::Shader> denoise_temporal_compute;
    std::unique_ptr<rhi::Shader> denoise_filter_compute;
    // Feuer, Spuren und Kamera (R6.8): Partikel, Tiefenschärfe, Bewegungsunschärfe.
    std::unique_ptr<rhi::Shader> particle_clear_compute;
    std::unique_ptr<rhi::Shader> particle_simulate_compute;
    std::unique_ptr<rhi::Shader> particle_prefix_compute;
    std::unique_ptr<rhi::Shader> particle_scatter_compute;
    std::unique_ptr<rhi::Shader> particle_vertex;
    std::unique_ptr<rhi::Shader> particle_fragment;
    std::unique_ptr<rhi::Shader> dof_compute;
    std::unique_ptr<rhi::Shader> motion_blur_compute;
    std::unique_ptr<rhi::Shader> lens_flare_compute;
    // Nur mit der Stufe Mesh Shader (R3.5).
    std::unique_ptr<rhi::Shader> cull_task;
    std::unique_ptr<rhi::Shader> pbr_mesh;
    std::unique_ptr<rhi::Shader> shadow_mesh;
    std::unique_ptr<rhi::Shader> id_mesh;
    std::unique_ptr<rhi::Shader> terrain_mesh;
    std::unique_ptr<rhi::Shader> terrain_shadow_mesh;
    std::unique_ptr<rhi::Shader> terrain_id_mesh;
    // Terrain: Vorwärts, Schatten (neu erzeugt mit dem Tiefenversatz), ID-Puffer.
    std::unique_ptr<rhi::Pipeline> terrain;
    std::unique_ptr<rhi::Pipeline> terrain_shadow;
    std::unique_ptr<rhi::Pipeline> terrain_id;
    // ID-Puffer mit und ohne Aussortieren von Rückseiten (wie die PBR-Varianten).
    std::array<std::unique_ptr<rhi::Pipeline>, 2> id_pipelines;
    // Pro Frame im Flug: Puffer für das zurückgelesene Pixel und die Anfrage, die er beantwortet.
    std::vector<std::unique_ptr<rhi::Buffer>> pick_buffers;
    std::vector<std::optional<detail::PickRequest>> pick_pending;
    std::optional<detail::PickRequest> pick_requested;
    std::optional<detail::PickRequest> pick_answered;
    u32 pick_answer = 0;
    // Undurchsichtig, undurchsichtig doppelseitig, durchsichtig, durchsichtig doppelseitig.
    std::array<std::unique_ptr<rhi::Pipeline>, 4> pbr;
    // Schatten ohne und mit Alpha-Maske; neu erzeugt, wenn sich der Tiefenversatz ändert.
    std::unique_ptr<rhi::Pipeline> shadow_opaque;
    std::unique_ptr<rhi::Pipeline> shadow_masked;
    f32 shadow_bias_constant = 0.0f;
    f32 shadow_bias_slope = 0.0f;
    std::unique_ptr<rhi::Pipeline> debug_lines;
    // Debug-Linien ohne Tiefentest (DebugDraw::top_lines).
    std::unique_ptr<rhi::Pipeline> debug_lines_on_top;
    std::unique_ptr<rhi::Pipeline> tonemap;
    std::unique_ptr<rhi::Pipeline> cull;
    std::unique_ptr<rhi::Pipeline> hiz;
    std::unique_ptr<rhi::Pipeline> skinning;
    std::unique_ptr<rhi::Pipeline> taa;
    std::unique_ptr<rhi::Pipeline> bloom_down;
    std::unique_ptr<rhi::Pipeline> bloom_up;
    std::unique_ptr<rhi::Pipeline> histogram;
    std::unique_ptr<rhi::Pipeline> exposure;
    std::unique_ptr<rhi::Pipeline> cluster;
    // R6.4: Tabellen, Himmelsansicht, Luftperspektive, Umgebungslicht, Himmel, Nebel.
    std::unique_ptr<rhi::Pipeline> transmittance;
    std::unique_ptr<rhi::Pipeline> multiscatter;
    std::unique_ptr<rhi::Pipeline> sky_view;
    std::unique_ptr<rhi::Pipeline> aerial;
    std::unique_ptr<rhi::Pipeline> sky_sh;
    std::unique_ptr<rhi::Pipeline> sky_draw;
    std::unique_ptr<rhi::Pipeline> fog_inject;
    std::unique_ptr<rhi::Pipeline> fog_resolve;
    std::unique_ptr<rhi::Pipeline> fog_integrate;
    std::unique_ptr<rhi::Pipeline> grass;
    // Raytracing (R6.6): Instanzen der TLAS, Strahlen und Aktualisieren der Probes (nur mit der
    // Stufe), Verdeckung im Bildraum oder per Strahl und ihr Auftragen.
    std::unique_ptr<rhi::Pipeline> tlas_fill;
    std::unique_ptr<rhi::Pipeline> probe_trace;
    std::unique_ptr<rhi::Pipeline> probe_update;
    std::unique_ptr<rhi::Pipeline> occlusion_screen;
    std::unique_ptr<rhi::Pipeline> occlusion_rays;
    std::unique_ptr<rhi::Pipeline> occlusion_apply;
    // Verlauf der Verdeckung über Bilder (R6.6, TD-85): Verdeckung und Abstand zur Kamera je
    // Pixel, abwechselnd geschrieben und gelesen.
    std::array<std::unique_ptr<rhi::Texture>, 2> occlusion_history;
    rhi::Extent2D occlusion_history_extent;
    u32 occlusion_history_next = 0;
    bool occlusion_history_valid = false;
    // Denoiser (R6.7): Bewegung je Kachel, Verlauf und Filter im Bild. Verlauf im Wechsel wie bei
    // der TAA, je zwei Texturen: A Signale, Länge, zweites Moment der Verdeckung; B Abstand,
    // Normale, zweites Moment des indirekten Lichts.
    std::unique_ptr<rhi::Pipeline> denoise_motion;
    std::unique_ptr<rhi::Pipeline> denoise_temporal;
    std::unique_ptr<rhi::Pipeline> denoise_filter;
    // Feuer, Spuren und Kamera (R6.8, particle_pass.cpp, effects_pass.cpp).
    std::unique_ptr<rhi::Pipeline> particle_clear;
    std::unique_ptr<rhi::Pipeline> particle_simulate;
    std::unique_ptr<rhi::Pipeline> particle_prefix;
    std::unique_ptr<rhi::Pipeline> particle_scatter;
    std::unique_ptr<rhi::Pipeline> particle_draw;
    std::unique_ptr<rhi::Pipeline> depth_of_field;
    std::unique_ptr<rhi::Pipeline> motion_blur;
    std::unique_ptr<rhi::Pipeline> lens_flare;
    std::array<std::unique_ptr<rhi::Texture>, 2> denoise_history_a;
    std::array<std::unique_ptr<rhi::Texture>, 2> denoise_history_b;
    rhi::Extent2D denoise_history_extent;
    u32 denoise_history_next = 0;
    bool denoise_history_valid = false;
    // Mesh-Shader-Pfad: dieselben Pipelines mit Task- und Mesh-Shader statt Vertex-Shader.
    std::array<std::unique_ptr<rhi::Pipeline>, 4> pbr_meshlets;
    std::unique_ptr<rhi::Pipeline> shadow_opaque_meshlets;
    std::unique_ptr<rhi::Pipeline> shadow_masked_meshlets;
    std::array<std::unique_ptr<rhi::Pipeline>, 2> id_meshlets;
    std::unique_ptr<rhi::Pipeline> terrain_meshlets;
    std::unique_ptr<rhi::Pipeline> terrain_shadow_meshlets;
    std::unique_ptr<rhi::Pipeline> terrain_id_meshlets;
    std::unique_ptr<rhi::Sampler> shadow_sampler;
    // Linear, am Rand geklemmt: Verlauf der TAA, Bloom, Farbtabelle (Index im MaterialStore).
    u32 linear_clamp = 0;
    // Linear, in u wiederholt (Himmelsansicht, R6.4).
    u32 linear_wrap_u = 0;

    // Himmel und Nebel (R6.4). Tabellen und Gitter leben über Frames; ihre Indizes stehen in
    // GpuSky. Die Tabellen der Atmosphäre entstehen nur neu, wenn sich die Luft ändert
    // (table_source). Die Streuung des Nebels im Wechsel: eine schreibt dieser Frame, die andere
    // schrieb der letzte (Glätten über Bilder).
    std::unique_ptr<rhi::Texture> transmittance_lut;
    std::unique_ptr<rhi::Texture> multiscatter_lut;
    std::unique_ptr<rhi::Texture> sky_view_lut;
    std::unique_ptr<rhi::Texture> aerial_volume;
    // Streuung dieses Bilds, wie sie die Zellen ausrechnen, und geglättet über Bilder im Wechsel.
    std::unique_ptr<rhi::Texture> fog_fresh;
    std::array<std::unique_ptr<rhi::Texture>, 2> fog_scatter;
    std::unique_ptr<rhi::Texture> fog_volume;
    std::array<u32, 3> fog_volume_cells{};
    u32 fog_next = 0;
    bool fog_valid = false;
    // Ob die Texturen gültigen Inhalt haben (im Zustand ShaderRead sind).
    bool tables_valid = false;
    bool sky_textures_valid = false;
    std::optional<std::array<f32, 16>> table_source;
    std::unique_ptr<rhi::Buffer> sky_sh_buffer;
    std::vector<std::unique_ptr<rhi::Buffer>> sky_buffers;

    // Bildaufbau (R6.2). Verlauf der TAA im Wechsel: einen schreibt dieser Frame, den anderen
    // schrieb der letzte. Zustand der automatischen Belichtung und das Histogramm leben auf der
    // GPU.
    std::array<std::unique_ptr<rhi::Texture>, 2> history;
    rhi::Extent2D history_extent;
    u32 history_next = 0;
    bool history_valid = false;
    std::unique_ptr<rhi::Buffer> exposure_state;
    std::unique_ptr<rhi::Buffer> exposure_histogram_buffer;
    bool exposure_valid = false;
    // Farbtabelle und die Werte, aus denen sie entstand.
    std::unique_ptr<rhi::Texture> lut;
    std::optional<PostProcess> lut_source;
    // Dynamische Auflösung (R6.7): Regler und ob er im letzten Frame lief.
    DynamicResolution dynamic_resolution;
    bool dynamic_resolution_on = false;
    // Bewegung (R6.2): Matrix ohne Jitter, Kamera und Jitter des letzten Frames.
    bool motion_valid = false;
    math::Mat4 motion_view_projection{};
    math::DVec3 motion_origin{};
    math::Vec2 motion_jitter{};
    // Zeitpunkt des letzten Frames in Sekunden (steady_clock) für die Anpassung der Belichtung.
    std::optional<f64> last_frame_seconds;
    // Je ein Puffer pro Frame im Flug, reihum benutzt: Frame-Daten, Lichter, Debug-Linien,
    // Materialien des Terrains, Puffer des GPU-getriebenen Zeichnens.
    std::vector<std::unique_ptr<rhi::Buffer>> frames;
    std::vector<std::unique_ptr<rhi::Buffer>> lights;
    std::vector<std::unique_ptr<rhi::Buffer>> lines;
    std::vector<std::unique_ptr<rhi::Buffer>> terrain_material_buffers;
    std::vector<detail::DrivenBuffers> driven;
    // R6.3: Blicke der Schattenkarten (CPU) und Bitmasken der Zellen (GPU) je Platz.
    std::vector<std::unique_ptr<rhi::Buffer>> shadow_view_buffers;
    std::vector<std::unique_ptr<rhi::Buffer>> cluster_buffers;
    usize next_frame = 0;
    // Aufgaben dieses Frames (feste und Kacheln, R6.3) und die Kacheln im Atlas.
    u32 job_total = detail::job_count;
    std::vector<detail::LocalShadowTile> local_tiles;
    // Zeit der Welt, wenn Renderer::world_time sie nicht vorgibt (Flackern, R6.3), und die Uhr
    // beim letzten Frame.
    f64 own_world_time = 0.0;
    std::optional<f64> last_world_clock;

    // Instanzen auf der GPU (R3.5, seit R6.1 dauerhaft, TD-46): fester Platz je Instanz, Lage
    // relativ zum Anker. Die Gruppen entstehen nur neu, wenn sich die Struktur der Tabelle ändert.
    InstanceTable instance_table;
    std::optional<math::DVec3> anchor;
    // Anker des letzten Frames minus Anker dieses Frames (R6.2): verschiebt die Matrizen des
    // letzten Frames in den Anker dieses.
    math::Vec3 anchor_shift{};
    std::optional<u64> groups_structure;
    std::vector<std::array<u32, 4>> groups;
    std::vector<detail::Region> regions;
    std::array<detail::GroupRange, detail::category_count> category_groups{};
    // Befehle je Aufgabe im Rückfallpfad (Summe der max_commands aller Bereiche).
    u32 commands_per_job = 0;
    std::vector<detail::BlendDraw> blend_draws;
    // Bereich jeder durchsichtigen Instanz (Index der Tabelle), sonst no_region.
    static constexpr u32 no_region = ~0u;
    std::vector<u32> blend_regions;
    // Skinning (R4.6): Posen aus dem AnimationSystem, Aufträge und Paletten dieses Frames,
    // Bereiche für verformte Eckpunkte je Entity und Netz (einer pro Frame im Flug).
    const animation::AnimationSystem* animation = nullptr;
    std::vector<detail::SkinJob> skin_jobs;
    std::vector<animation::JointMatrix> palette_data;
    std::vector<std::unique_ptr<rhi::Buffer>> palette_buffers;
    struct SkinnedOutput {
        std::vector<GeometryRange> ranges;
        u64 last_used = 0;
    };
    std::map<std::pair<u64, u64>, SkinnedOutput> skinned_outputs;
    // Hi-Z im Wechsel: eines baut dieser Frame, das andere stammt vom letzten.
    std::array<detail::HizSet, 2> hiz_sets;
    rhi::Extent2D hiz_size;
    u32 hiz_next = 0;
    // Matrix und Ursprung des letzten Frames, dessen Hi-Z gültig ist.
    math::Mat4 previous_view_projection;
    math::DVec3 previous_origin;
    bool previous_valid = false;
    // Zuletzt von der GPU gelesene Statistik der Kamera (einige Frames alt).
    std::array<u32, detail::stat_words> gpu_stats{};
    // Linien im Puffer: zuerst line_count mit Tiefentest, dahinter top_line_count ohne.
    u32 line_count = 0;
    u32 top_line_count = 0;
    RenderStats stats;
    // Zuletzt übernommene Qualitätsstufe (Renderer::apply_settings()).
    RenderSettings settings;
    // Modelle, die MeshRenderer brauchen (R2.4). Ein Eintrag hält das Handle, solange ihn ein
    // Frame benutzt; danach gibt der Ressourcen-Manager das Modell nach einer Weile frei.
    struct ModelUse {
        asset::Handle<GpuModel> handle;
        u64 last_used = 0;
    };
    asset::ResourceManager* resources = nullptr;
    std::unordered_map<asset::AssetId, ModelUse> models;
    u64 frame_number = 0;

    // Vegetation (R6.5, vegetation_pass.cpp): Netze je Tabelle, Chunks dieses Frames, Gras dieses
    // Frames und seine Werte je Platz.
    std::vector<detail::PlantSet> plant_sets;
    std::vector<detail::DrawnChunk> drawn_chunks;
    std::vector<detail::GrassDraw> grass_draws;
    std::vector<std::unique_ptr<rhi::Buffer>> grass_buffers;
    u64 grass_address = 0;
    // Impostors (R6.7, impostor_pass.cpp): Pflanzen je Chunk (Schlüssel wie der Block der
    // Instanztabelle), Draws dieses Frames, Arten je Tabelle und Platz, Pipeline.
    std::unordered_map<u64, detail::ImpostorChunk> impostor_chunks;
    std::vector<detail::ImpostorPush> impostor_draws;
    std::vector<std::unique_ptr<rhi::Buffer>> impostor_kind_buffers;
    std::unique_ptr<rhi::Pipeline> impostor;
    // Wind dieses Frames (nur mit Renderer::wind) und die Zeit des letzten Frames.
    std::optional<Wind> wind;
    WindFrame wind_values{};
    std::optional<f64> wind_time;

    // Raytracing (R6.6, raytracing_pass.cpp): BLAS je Geometrie und Einträge je Platz der
    // Instanztabelle; Weite der Strahlen in diesem Frame (0: aus, dann bekommen Instanzen keine
    // Geometrie für Strahlen). Einträge je Frame-Platz mit den Plätzen, die er noch schreiben muss.
    // Eine TLAS, ihre Instanzen (von der GPU geschrieben) und ein Arbeitsspeicher für alle Bauten;
    // die Barrieren im Pass ordnen sie gegen das letzte Bild.
    RayTable ray_table;
    f32 ray_reach = 0.0f;
    std::vector<std::unique_ptr<rhi::Buffer>> ray_record_buffers;
    std::vector<std::vector<u32>> ray_record_pending;
    std::vector<u8> ray_record_all;
    std::unique_ptr<rhi::AccelerationStructure> tlas;
    std::unique_ptr<rhi::Buffer> tlas_instances;
    u32 tlas_capacity = 0;
    u64 tlas_scratch = 0;
    std::unique_ptr<rhi::Buffer> ray_scratch;
    std::vector<detail::BlasJob> blas_jobs;
    // Ein Dreieck als BLAS für leere Plätze der TLAS und seine Eckpunkte und Indizes.
    std::unique_ptr<rhi::AccelerationStructure> empty_blas;
    std::unique_ptr<rhi::Buffer> empty_geometry;
    // Probes (DDGI): Gitter, Texturen (Bestrahlung, Abstand), Zellen je Probe, Strahlen dieses
    // Bilds und je Frame-Platz die Werte (GpuProbes). probes_valid: Texturen sind im Zustand
    // ShaderRead mit Inhalt.
    std::optional<ProbeGridDesc> probe_desc;
    std::unique_ptr<rhi::Texture> probe_irradiance;
    std::unique_ptr<rhi::Texture> probe_distance;
    std::unique_ptr<rhi::Buffer> probe_cells;
    std::unique_ptr<rhi::Buffer> probe_rays;
    std::vector<std::unique_ptr<rhi::Buffer>> probe_buffers;
    bool probes_valid = false;

    // Materialien des Terrains (R3.2): Tabelle, Texturen aus dem Ressourcen-Manager und ihr
    // Sampler.
    std::vector<TerrainMaterial> terrain_materials = default_terrain_materials();
    std::unordered_map<asset::AssetId, asset::Handle<ColorTexture>> color_textures;
    std::unordered_map<asset::AssetId, asset::Handle<DataTexture>> data_textures;
    u32 terrain_sampler = rhi::invalid_index;

    // Feuer, Spuren und Kamera (R6.8). Eingebaute Texturen im MaterialStore (bindlose Indizes,
    // invalid_index, solange sie fehlen): Flipbooks der Partikel, Atlas der Decals, Linsenschmutz,
    // Lichtmasken je LightCookie (None bleibt leer).
    u32 particle_atlas = rhi::invalid_index;
    u32 decal_atlas = rhi::invalid_index;
    u32 lens_dirt_texture = rhi::invalid_index;
    std::array<u32, light_cookie_count> cookie_textures{rhi::invalid_index, rhi::invalid_index,
                                                        rhi::invalid_index, rhi::invalid_index};
    // Partikel: ein Puffer für alle Emitter, Fächer und Liste der Sortierung, Befehl zum Zeichnen,
    // feste Indizes für Vierecke; Emitter dieses Bilds je Platz. Bereiche je Entity über Bilder.
    std::unique_ptr<rhi::Buffer> particle_buffer;
    std::unique_ptr<rhi::Buffer> particle_sort;
    std::unique_ptr<rhi::Buffer> particle_command;
    std::unique_ptr<rhi::Buffer> particle_indices;
    std::vector<std::unique_ptr<rhi::Buffer>> emitter_buffers;
    u32 particle_capacity_now = 0;
    bool particles_valid = false;
    ParticleAllocator particle_allocator;
    std::unordered_map<u64, detail::EmitterState> emitter_states;
    // Plätze je Emitter dieses Bilds (Größe der Aufrufe der Simulation).
    std::vector<u32> emitter_counts;
    // Anker und Zeit der Welt beim letzten Bild der Partikel.
    std::optional<math::DVec3> particle_anchor;
    std::optional<f64> particle_time;
    // Decals dieses Bilds je Platz.
    std::vector<std::unique_ptr<rhi::Buffer>> decal_buffers;
    // Lichtprofile aus IES-Dateien (R6.8).
    std::unordered_map<asset::AssetId, asset::Handle<LightProfileTexture>> ies_textures;

    explicit RendererCore(rhi::Device& device_)
        : device{&device_}, geometry{device_}, meshes{geometry}, terrain_meshes{geometry},
          materials{device_} {}

    // Modell zu einer Kennung, wenn geladen und hochgeladen; beginnt sonst das Laden.
    const GpuModel* model(asset::AssetId id);
    const GpuMesh* mesh(const asset::AssetRef& ref);
    // Material eines Verweises; nichts, wenn der Verweis leer ist oder das Modell fehlt.
    std::optional<u32> material(const asset::AssetRef& ref);

    // --- pipelines.cpp ---------------------------------------------------------------------

    // Shader des Renderers: Quelldatei, Einstieg und eingebettetes SPIR-V; tier: nur mit der Stufe
    // Mesh Shader bzw. Raytracing.
    enum class ShaderTier : u8 { Always, Mesh, RayTracing };
    struct ShaderSpec {
        std::string_view file;
        rhi::ShaderDesc (*embedded)();
        std::unique_ptr<rhi::Shader> RendererCore::*slot;
        ShaderTier tier = ShaderTier::Always;
    };
    static std::span<const ShaderSpec> shader_specs();
    // Die GPU kann Mesh Shader bzw. Ray Queries (Capabilities::features).
    [[nodiscard]] bool mesh_capable() const;
    [[nodiscard]] bool ray_capable() const;
    // Der Shader der Stufe kann auf dieser GPU laufen.
    [[nodiscard]] bool tier_available(ShaderTier tier) const;
    // Shader aus dem eingebetteten SPIR-V.
    rhi::Result<void> create_shaders();
    rhi::Result<void> reload_shaders(const ShaderSource& source);
    // Alle Pipelines aus den aktuellen Shadern.
    rhi::Result<void> create_pipelines();
    rhi::Result<void> create_shadow_pipelines(f32 constant, f32 slope);
    // Pipelines je Kategorie für Vorwärts, Schatten und ID-Puffer.
    [[nodiscard]] detail::CategoryPipelines forward_pipelines(bool mesh_shaders) const;
    [[nodiscard]] detail::CategoryPipelines shadow_pipelines(bool mesh_shaders) const;
    [[nodiscard]] detail::CategoryPipelines pick_pipelines(bool mesh_shaders) const;

    // --- renderer.cpp ----------------------------------------------------------------------

    // Puffer für Debug-Linien dieses Frames, mindestens count Linien groß.
    rhi::Result<rhi::Buffer*> line_buffer(usize slot, usize count);
    // Setzt die Teilnetze aller MeshRenderer als Instanzen (Lage relativ zum Anker origin);
    // durchsichtige kommen mit dem Abstand ihrer Mitte zu camera in blend_draws.
    void collect_meshes(world::World& world, math::DVec3 origin, math::DVec3 camera, usize slot);
    // Adressen der verformten Eckpunkte eines Netzes an entity in diesem und im letzten Frame
    // (R4.6, seit R6.2 mit dem letzten für Bewegungsvektoren): reiht einen Auftrag für den
    // Skinning-Pass ein. Ohne Pose die Ruhe-Eckpunkte, ohne Ausgabe im letzten Frame dieselben.
    struct SkinnedVertices {
        u64 current = 0;
        u64 previous = 0;
    };
    [[nodiscard]] SkinnedVertices skinned_vertices(world::World& world, u64 entity,
                                                   const GpuMesh& mesh, asset::AssetId model,
                                                   usize slot);
    // Setzt eine Instanz und trägt ihre Lage des letzten Frames ein (R6.2): die Matrix, die sie
    // damals hatte, verschoben um den Sprung des Ankers; neue Instanzen haben keine Bewegung.
    // ray: Geometrie für Ray Queries (R6.6), key 0 ohne.
    u32 set_instance(const InstanceKey& key, GpuInstance data, const InstanceLayout& layout,
                     const RayGeometry& ray = {});
    // Geometrie eines Teilnetzes für Ray Queries (R6.6); vertices: verformte Eckpunkte (dann jedes
    // Bild eine neue BLAS unter skinned_key), sonst die des Netzes.
    [[nodiscard]] RayGeometry mesh_ray(const GpuMesh& mesh, u32 part, u32 mask, f32 priority,
                                       u64 vertices = 0, u64 skinned_key = 0) const;
    // Paletten in den Puffer dieses Frames, Aufträge vervollständigen; Ausgaben ohne Nutzer frei.
    void finish_skinning(usize slot);
    void add_skinning_pass(RenderGraph& graph);

    // --- terrain_pass.cpp ------------------------------------------------------------------

    // Lädt geänderte Netze aller Terrains hoch und setzt ihre Chunks als Instanzen (Lage relativ
    // zum Anker origin).
    // camera: Lage der Kamera (Weite der Strahlen, R6.6).
    void collect_terrain(world::World& world, math::DVec3 origin, math::DVec3 camera);
    // Schreibt die Materialtabelle des Terrains in den Puffer dieses Frames; Texturen, die noch
    // laden, fehlen bis dahin (Farbe allein). Liefert die Adresse.
    u64 write_terrain_materials(usize slot, bool any_terrain);

    // --- vegetation_pass.cpp (R6.5) ---------------------------------------------------------

    // Netze und Materialien der Arten einer Tabelle (neu, wenn es die Tabelle noch nicht gibt);
    // Index in plant_sets oder nichts, wenn schon max_plant_sets andere in Gebrauch sind.
    std::optional<u32> plant_set(const world::VegetationTable& table);
    // Setzt Bäume und Büsche der Chunks aus drawn_chunks als Instanzen (Lage relativ zum Anker
    // origin) und sammelt die Chunks mit Gras; schreibt die Werte des Grases in den Puffer des
    // Platzes. Gibt Netze von Tabellen frei, die niemand mehr braucht.
    // planes: Stumpf der Kamera (frustum_planes(), kamerarelativ) für das Gras.
    void collect_vegetation(const Renderer& renderer, math::DVec3 origin, math::DVec3 camera,
                            const std::array<math::Vec4, 6>& planes, usize slot);
    // Zeichnet das Gras dieses Frames (im Pass grass_pass_name, nach allem Undurchsichtigen).
    void draw_grass(rhi::CommandList& commands, const detail::FrameInfo& frame);

    // --- impostor_pass.cpp (R6.7) -----------------------------------------------------------

    // Atlanten der Arten mit eingebauter Form, die ab impostor_end als Impostor erscheinen
    // (wanted): startet das Backen als Job im JobSystem der Ressourcen (ohne JobSystem sofort),
    // lädt fertige Atlanten hoch und gibt sie frei, wenn der Upload erledigt ist. Nur wenn
    // Impostors gebraucht werden; das Backen kostet je Art bis 100 ms.
    void update_impostors(bool wanted, f32 impostor_end, f32 distance);
    // Lädt einen fertig gebackenen Atlas hoch bzw. gibt ihn frei, wenn der Upload erledigt ist.
    void finish_impostor(detail::PlantKindGpu& kind, const world::VegetationKind& desc);
    // Gibt die Atlanten der Arten einer Tabelle frei.
    void release_impostors(detail::PlantSet& set);
    // Pflanzen eines Chunks als Impostor: Puffer neu bei neuer Fassung, Draw, wenn der Chunk in
    // die Weite der Impostors reicht. kinds: Index der Arten dieser Tabelle im Puffer des Platzes.
    void collect_impostor_chunk(u64 block, u64 version, const detail::DrawnChunk& drawn,
                                const detail::PlantSet& set, math::DVec3 origin, f32 density,
                                u64 kinds);
    // Schreibt die Arten aller Tabellen in den Puffer des Platzes (Weiten dieses Frames) und
    // liefert seine Adresse; gibt Chunks frei, die länger niemand zeichnete.
    u64 write_impostor_kinds(const Renderer& renderer, usize slot);
    void draw_impostors(rhi::CommandList& commands, const detail::FrameInfo& frame);

    // --- raytracing_pass.cpp (R6.6) ---------------------------------------------------------

    // Übernimmt geänderte Geometrie der Strahlen aus der Instanztabelle, plant die BLAS-Bauten
    // dieses Frames (Budget), legt Strukturen, TLAS und Puffer an und schreibt die Einträge in den
    // Puffer des Platzes. active: Raytracing läuft in diesem Frame. Liefert, was der Frame tut, und
    // trägt TLAS, Probes und Schalter in den Frame-Puffer ein.
    // camera: Der Frame hat eine Kamera (sonst keine Verdeckung); sun_shadows: Die Sonne wirft
    // Schatten (sonst keine weichen Schatten).
    detail::RayFrame prepare_rays(const Renderer& renderer, bool active, bool camera,
                                  bool sun_shadows, usize slot, math::DVec3 origin,
                                  math::DVec3 anchor_point, rhi::Buffer& frame_buffer);
    // Probes passend zum Gitter (neu, wenn es sich ändert).
    bool ensure_probes(const ProbeGridDesc& desc);
    // Pass „Strukturen (Raytracing)“: BLAS bauen, Instanzen der TLAS auf der GPU schreiben, TLAS
    // bauen. Läuft immer (wirkt nach außen).
    void add_ray_pass(RenderGraph& graph, const detail::FrameInfo& frame, usize slot);
    // Probes: Strahlen, dann Texturen aktualisieren. Liefert die Handles für die Vorwärts-Pässe.
    struct ProbeHandles {
        TextureHandle irradiance;
        TextureHandle distance;
        BufferHandle cells;
    };
    // ambient: Umgebungslicht des Himmels (Strahlen, die nichts treffen).
    ProbeHandles add_probe_passes(RenderGraph& graph, const detail::FrameInfo& frame,
                                  BufferHandle ambient);

    // --- occlusion_pass.cpp (R6.6) ---------------------------------------------------------

    // Verdeckung aus der Tiefe (im Bildraum oder per Strahl), geglättet im Bild und über Bilder
    // (mit den Bewegungsvektoren motion), und Auftragen auf das HDR-Bild; liefert das neue
    // HDR-Bild.
    TextureHandle add_occlusion_passes(RenderGraph& graph, const detail::FrameInfo& frame,
                                       TextureHandle hdr, TextureHandle depth,
                                       TextureHandle motion);
    bool ensure_occlusion_history(rhi::Extent2D extent);
    // Denoiser (R6.7): Verlauf in der Größe der Szene (neu und ungültig, wenn sie sich ändert).
    bool ensure_denoise_history(rhi::Extent2D extent);
    // Bewegung je Kachel, Verlauf, Filter im Bild und Auftragen auf hdr; raw ist die rohe
    // Verdeckung (leer ohne). Liefert das neue HDR-Bild.
    TextureHandle add_denoise_passes(RenderGraph& graph, const detail::FrameInfo& frame,
                                     TextureHandle hdr, TextureHandle depth, TextureHandle motion,
                                     TextureHandle raw);

    // --- driven.cpp ------------------------------------------------------------------------

    // Bildet aus den Instanzen Gruppen zu je 32 Meshlets, sortiert nach Kategorie und Block,
    // dazu die Bereiche der Befehle; nur, wenn sich die Struktur der Instanzen geändert hat.
    // Sortiert durchsichtige Teilnetze in jedem Frame von hinten nach vorn (je Teilnetz).
    void build_groups();
    // Schreibt geänderte Instanzen, bei neuer Struktur die Gruppen, und die Sichten in die Puffer
    // des Platzes und legt die Puffer für Befehle und Zähler an. Liefert false, wenn das nicht ging
    // (dann wird nichts gezeichnet).
    bool write_driven(usize slot, std::span<const GpuView> views, bool mesh_shaders);
    // Liest die Statistik des Platzes, wenn die GPU sie geschrieben hat.
    void read_driven_stats(usize slot);
    // Hi-Z-Sätze für die Größe dieses Frames (neu, wenn sie sich ändert).
    bool ensure_hiz(rhi::Extent2D extent);
    // Push Constants einer Aufgabe.
    [[nodiscard]] detail::DrivenPush driven_push(const detail::FrameInfo& frame, detail::Job job,
                                                 u32 cascade) const;
    // Graph: Zähler leeren, Prüfen im Rückfallpfad (Compute), Hi-Z, Statistik lesen.
    void add_clear_pass(RenderGraph& graph, const detail::FrameInfo& frame, BufferHandle counters);
    void add_cull_pass(RenderGraph& graph, std::string_view name, const detail::FrameInfo& frame,
                       std::span<const detail::Job> jobs, BufferHandle commands,
                       BufferHandle counters, std::span<const TextureHandle> hiz_reads);
    void add_hiz_passes(RenderGraph& graph, const detail::FrameInfo& frame, TextureHandle depth,
                        std::span<const TextureHandle> levels);
    void add_stats_pass(RenderGraph& graph, const detail::FrameInfo& frame, BufferHandle counters);
    // Zeichnet die Gruppen aller Kategorien für eine Aufgabe: im Mesh-Shader-Pfad mit
    // draw_mesh_tasks(), sonst mit draw_indexed_indirect_count() je Bereich.
    void draw_job(rhi::CommandList& commands, const detail::FrameInfo& frame, detail::Job job,
                  const detail::CategoryPipelines& pipelines, u32 cascade,
                  const rhi::Buffer* command_buffer, const rhi::Buffer* counter_buffer);
    // Zeichnet die durchsichtigen Teilnetze in der Reihenfolge von blend_draws, jedes mit allem,
    // was die Prüfung beider Phasen der Kamera übrig ließ.
    void draw_blend(rhi::CommandList& commands, const detail::FrameInfo& frame,
                    const rhi::Buffer* command_buffer, const rhi::Buffer* counter_buffer);
    // Wie viele Draw-Aufrufe draw_job() für das Undurchsichtige macht.
    [[nodiscard]] u32 job_draw_calls(bool mesh_shaders) const;

    // --- passes.cpp ------------------------------------------------------------------------

    // Handles der Puffer des GPU-getriebenen Zeichnens im Graph dieses Frames.
    struct DrivenHandles {
        BufferHandle commands;
        BufferHandle counters;
        std::vector<TextureHandle> hiz_previous;
        std::vector<TextureHandle> hiz_current;
    };
    // Ziele des Vorwärts-Passes (R6.2: dazu Tiefe und Bewegung für die TAA).
    struct ForwardTargets {
        TextureHandle hdr;
        TextureHandle depth;
        TextureHandle motion;
    };

    // Eine Schattenkarte pro Kaskade; liefert ihre Texturen.
    std::array<TextureHandle, cascade_count> add_shadow_passes(RenderGraph& graph,
                                                               const detail::FrameInfo& frame,
                                                               const DrivenHandles& handles);
    // --- sky_pass.cpp (R6.4) ---------------------------------------------------------------

    // Tabellen und Gitter von Himmel und Nebel anlegen (Gitter neu, wenn sich die Zellen ändern).
    rhi::Result<void> create_sky_resources();
    // Was Himmel und Nebel in diesem Frame tun; schreibt GpuSky in den Puffer des Platzes (auch
    // ohne Atmosphäre, dann mit allen Schaltern aus). time ist die Zeit der Welt (Wind).
    detail::SkyFrame prepare_sky(world::World& world, const std::optional<CameraView>& camera,
                                 const Renderer& renderer, rhi::Extent2D extent, usize slot,
                                 f64 time);
    bool ensure_fog_volumes(const std::array<u32, 3>& cells);
    // Was Himmel und Nebel lesen: Handles im Graph dieses Frames.
    struct SkyHandles {
        TextureHandle transmittance;
        TextureHandle sky_view;
        TextureHandle aerial;
        TextureHandle fog;
        BufferHandle sh;
    };
    // Tabellen (wenn nötig), Himmelsansicht, Luftperspektive, Umgebungslicht und Nebel. Der Nebel
    // liest Kaskaden, Atlas und Zellen der Lichter.
    SkyHandles add_sky_passes(RenderGraph& graph, const detail::FrameInfo& frame,
                              const std::array<TextureHandle, cascade_count>& shadow_maps,
                              TextureHandle atlas, BufferHandle clusters);
    // Himmel als Vollbild in das HDR-Ziel, vor dem Vorwärts-Pass.
    void add_sky_draw(RenderGraph& graph, const detail::FrameInfo& frame, const SkyHandles& sky,
                      TextureHandle hdr);

    // Lokale Lichter (R6.3, lights_pass.cpp): Bitmasken der Zellen (Compute) und Atlas der
    // Schatten mit einer Kachel je Blick aus local_tiles; ohne Kacheln ein leeres Handle.
    BufferHandle add_cluster_pass(RenderGraph& graph, const detail::FrameInfo& frame, usize slot);
    TextureHandle add_local_shadow_pass(RenderGraph& graph, const detail::FrameInfo& frame,
                                        const DrivenHandles& handles);
    // Vorwärts in ein HDR-Ziel in zwei Phasen mit Hi-Z dazwischen: Terrain, Meshes, durchsichtige
    // Meshes, Debug-Linien. Liefert HDR-Ziel, Tiefe und Bewegung. Liest Kaskaden, Atlas und Zellen.
    struct LightInputs {
        std::array<TextureHandle, cascade_count> shadow_maps;
        TextureHandle atlas;
        BufferHandle clusters;
        // Himmel und Nebel (R6.4), wenn sky.active.
        SkyHandles sky;
        // Probes des indirekten Lichts (R6.6), wenn frame.rays.probes.
        ProbeHandles probes;
    };
    ForwardTargets add_forward_passes(RenderGraph& graph, const detail::FrameInfo& frame,
                                      const LightInputs& inputs, const DrivenHandles& handles);
    // --- particle_pass.cpp (R6.8) ------------------------------------------------------------

    // Puffer der Partikel für ein Budget (neu und leer, wenn es sich ändert).
    bool ensure_particles(u32 budget);
    // Emitter der Welt: die nächsten max_emitters zur Kamera bekommen einen Bereich, ihre Werte
    // kommen in den Puffer des Platzes. frame_anchor: Anker der Instanzen; time: Zeit der Welt.
    detail::ParticleFrame prepare_particles(world::World& world, const Renderer& renderer,
                                            bool active, math::DVec3 origin,
                                            math::DVec3 frame_anchor, f64 time, f32 near_plane,
                                            usize slot);
    // Simulation, Sortieren und Zeichnen in das HDR-Bild (nach allem Undurchsichtigen und
    // Durchsichtigen). Liest dieselben Lichter, Schatten und Nebel wie der Vorwärts-Pass.
    void add_particle_passes(RenderGraph& graph, const detail::FrameInfo& frame,
                             const LightInputs& inputs, const ForwardTargets& targets, usize slot);

    // --- effects_pass.cpp (R6.8) -------------------------------------------------------------

    // Eingebaute Texturen von Partikeln, Decals, Lichtmasken und Linsenschmutz.
    void create_effect_textures();
    // Decals der Welt (die nächsten max_decals im Blick) in den Puffer des Platzes; liefert ihre
    // Zahl. planes: Stumpf der Kamera (kamerarelativ).
    u32 collect_decals(world::World& world, math::DVec3 origin,
                       const std::array<math::Vec4, 6>& planes, usize slot);
    // Lichtmasken und Lichtprofile der Lichter (LightList::masks) als bindlose Indizes in die
    // Lichter; Texturen aus Dateien laden im Hintergrund, bis dahin bleibt das Licht ohne.
    // Liefert die Zahl der Lichter mit Maske oder Profil.
    u32 resolve_light_masks(LightList& list);
    // Tiefenschärfe und Bewegungsunschärfe auf das Bild nach der TAA; liefert das neue Bild.
    TextureHandle add_camera_passes(RenderGraph& graph, const detail::FrameInfo& frame,
                                    const detail::PostFrame& post, TextureHandle color,
                                    const ForwardTargets& forward);

    // --- post_pass.cpp (R6.2) --------------------------------------------------------------

    // Was die Nachbearbeitung in diesem Frame tut; misst die Zeit seit dem letzten Frame.
    [[nodiscard]] detail::PostFrame post_frame(const std::optional<CameraView>& camera,
                                               const Renderer& renderer);
    // Verlauf der TAA in der Größe dieses Frames (neu und ungültig, wenn sie sich ändert).
    bool ensure_history(rhi::Extent2D extent);
    // Puffer der automatischen Belichtung und die Farbtabelle zu post.
    bool ensure_exposure();
    void ensure_lut(const PostProcess& post);
    // TAA, Bloom und Belichtung; liefert das geglättete HDR-Bild und die oberste Stufe des Bloom
    // (oder ein leeres Handle).
    struct PostTargets {
        TextureHandle hdr;
        TextureHandle bloom;
        bool bloom_on = false;
        // Zustand der automatischen Belichtung, wenn sie in diesem Frame läuft.
        std::optional<BufferHandle> exposure;
        // Bewegung des Vorwärts-Passes (für Renderer::show_motion).
        TextureHandle motion;
        // Linsenreflexe (R6.8), wenn sie in diesem Frame laufen.
        std::optional<TextureHandle> flare;
    };
    PostTargets add_post_passes(RenderGraph& graph, const detail::FrameInfo& frame,
                                const detail::PostFrame& post, const ForwardTargets& forward);
    void add_tonemap_pass(RenderGraph& graph, const detail::FrameInfo& frame,
                          const detail::PostFrame& post, const PostTargets& image,
                          TextureHandle target);
    // ID-Puffer mit allen Instanzen dieses Frames und Kopie eines Pixels in pick_buffers[slot].
    // pixel: das angefragte Pixel im ID-Puffer (in der Größe der Szene, R6.7).
    void add_pick_passes(RenderGraph& graph, usize slot, detail::PickRequest request,
                         detail::PickRequest pixel, const detail::FrameInfo& frame,
                         const DrivenHandles& handles);
};

} // namespace ngine::render
