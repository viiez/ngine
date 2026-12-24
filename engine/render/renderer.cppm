module;

#include <array>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

export module ngine.render:renderer;

import ngine.core;
import ngine.math;
import ngine.rhi;
import ngine.asset;
import ngine.world;
import ngine.animation;
import :components;
import :debug_draw;
import :geometry;
import :graph;
import :clusters;
import :lights;
import :local_shadows;
import :materials;
import :meshes;
import :settings;
import :shadows;
import :sky;
import :terrain;
import :vegetation;

export namespace ngine::render {

// Umgebungslicht aus Himmel- und Bodenfarbe, Ersatz für bildbasiertes Licht (R3). Sonne und
// andere Lichter sind seit R1.4 Komponenten der Welt (DirectionalLight, PointLight, SpotLight).
// Seit R6.4 gilt es nur noch für Welten ohne TimeOfDay und Atmosphere; mit beiden kommt das
// Umgebungslicht aus dem Himmel.
struct Lighting {
    math::Vec3 sky_color{0.32f, 0.42f, 0.58f};
    math::Vec3 ground_color{0.12f, 0.1f, 0.08f};
};

// Daten des Frames im GPU-Puffer, wie scene.slang sie liest.
struct GpuFrame {
    math::Vec4 view_projection[4];
    math::Vec4 sun_direction;
    math::Vec4 sun_color;
    math::Vec4 sky_color;
    math::Vec4 ground_color;
    math::Vec4 camera_forward;
    math::Vec4 cascade_far;
    math::Vec4 cascade_blend;
    math::Vec4 cascade_texel;
    math::Vec4 cascade_rows[cascade_count * 3];
    u32 shadow_maps[4] = {};
    // Zahl der Lichter, Schatten an, Kaskaden einfärben, Sampler der Schattenkarten.
    u32 options[4] = {};
    math::Vec4 shadow_params;
    u64 lights = 0;
    // Blicke aller Schattenkarten (R6.3, GpuShadowView): vier Kaskaden, dahinter die Kacheln des
    // Atlas der lokalen Lichter.
    u64 shadow_views = 0;
    // Anker der Instanzen relativ zur Kamera (xyz, R6.1): Instanzen stehen relativ zum Anker.
    math::Vec4 anchor_offset;
    // Bewegungsvektoren und TAA (R6.2): Matrix des letzten Frames ohne Jitter, Umkehrung der
    // Matrix dieses Frames ohne Jitter, Kamera dieses Frames minus die des letzten (xyz), Jitter
    // dieses und des letzten Frames in NDC (xy, zw).
    math::Vec4 previous_view_projection[4];
    math::Vec4 inverse_view_projection[4];
    math::Vec4 previous_offset;
    math::Vec4 jitter;
    // Lichter im Dunkeln (R6.3): Zellen in x, y und z, Schalter (1: Zellen lesen statt aller
    // Lichter, 2: Zahl der Lichter je Pixel zeigen); nahe Grenze, Z / ln(far / near), Zellen je
    // Pixel in x und y; Atlas der lokalen Schatten (bindloser Index, Kantenlänge, Versatz entlang
    // der Normale in Texeln als Bits eines f32, Zahl der Blicke in shadow_views); Bitmasken der
    // Zellen.
    u32 cluster_grid[4] = {};
    math::Vec4 cluster_params;
    u32 local_shadows[4] = {};
    u64 cluster_masks = 0;
    // Himmel und Nebel (R6.4): Puffer mit Atmosphäre, Nebel und den Indizes ihrer Texturen.
    u64 sky = 0;
    // Wind (R6.5, WindFrame): Richtung und Stärke, Feld der Böen dieses und des letzten Frames.
    math::Vec4 wind;
    math::Vec4 wind_noise;
    math::Vec4 wind_previous;
    // Raytracing (R6.6): TLAS (Adresse, 0 ohne) und Gitter der Probes (GpuProbes, 0 ohne).
    u64 tlas = 0;
    u64 probes = 0;
    // tan des halben Winkels der Sonne, Länge der Schattenstrahlen (m), Weite der TLAS (m),
    // Schatten der Pflanzen bis (m, R6.6, TD-70: geprüft auf der GPU).
    math::Vec4 ray_params;
    // Schalter (frame_ray_*), Nummer des Frames (Rauschen, 0 ohne TAA), Strahlen je Pixel der
    // weichen Schatten, frei.
    u32 ray_options[4] = {};
    // Einträge der Strahlen je Instanz (GpuRayRecord) und Instanzen dieses Frames, für Treffer.
    u64 ray_records = 0;
    u64 ray_instances = 0;
    // Materialien der Netze (GpuMaterial) für die Alpha-Maske in Strahlen, frei.
    u64 ray_materials = 0;
    u64 ray_reserved = 0;
    // Feuer, Spuren und Kamera (R6.8): Decals dieses Bilds (GpuDecal), Schalter
    // (frame_decal_cells), frei; Zahl der Decals, Atlas der Decals, Sampler linear geklemmt
    // (Decals, Lichtmasken), Sampler linear in u wiederholt (Lichtprofile).
    u64 decals = 0;
    u32 decal_flags = 0;
    u32 effects_reserved = 0;
    u32 effects[4] = {};
};
static_assert(sizeof(GpuFrame) == 848);

// Schalter in GpuFrame::decal_flags (wie scene.slang): Die Bitmasken der Decals stehen in den
// Zellen hinter denen der Lichter.
inline constexpr u32 frame_decal_cells = 1;

// Schalter in GpuFrame::ray_options[0] (wie scene.slang): weiche Schatten der Sonne per Strahl,
// indirektes Licht aus den Probes, Anteil des Umgebungslichts in Alpha des HDR-Ziels (für die
// Verdeckung danach).
inline constexpr u32 frame_ray_shadows = 1;
inline constexpr u32 frame_ray_probes = 2;
inline constexpr u32 frame_ambient_alpha = 4;
// Prüfung: nur das diffuse Umgebungslicht zeigen bzw. die Verdeckung.
inline constexpr u32 frame_show_indirect = 8;
inline constexpr u32 frame_show_occlusion = 16;

// Kamera, wie sie der Renderer in einem Frame benutzt.
struct CameraView {
    math::DVec3 position;
    // Spalten: rechts, oben, nach hinten (die Kamera blickt entlang -z).
    math::Mat3 rotation;
    Camera camera;
    // Nachbearbeitung der Kamera (R6.2), wenn ihre Entity sie hat.
    std::optional<PostProcess> post;
};

// Erste aktive Kamera der Welt (in der Reihenfolge der Abfrage).
[[nodiscard]] std::optional<CameraView> find_camera(world::World& world);

// Matrix von kamerarelativen Weltkoordinaten in Clip-Koordinaten: umgekehrte Tiefe, unendlich
// ferner Horizont.
[[nodiscard]] math::Mat4 view_projection(const CameraView& view, f32 aspect);

// Ergebnis einer Auswahl per Klick (Renderer::request_pick()).
struct PickResult {
    u32 x = 0;
    u32 y = 0;
    // Entity der Welt unter dem Pixel, 0 wenn dort nichts gezeichnet wurde.
    u64 entity = 0;
};

struct RenderStats {
    // Netze (Instanzen), die der Vorwärts-Pass bekommt, und ihre Dreiecke, bevor die GPU prüft;
    // die Zahl der Draw-Aufrufe steht in forward_draws.
    u32 draws = 0;
    u32 triangles = 0;
    // Draw-Aufrufe in die Schattenkarten, über alle Kaskaden.
    u32 shadow_draws = 0;
    // Draw-Aufrufe der Vorwärts-Passes (beide Phasen und Durchsichtiges, ohne Debug-Linien).
    u32 forward_draws = 0;
    u32 lights = 0;
    u32 debug_lines = 0;
    // MeshRenderer, deren Modell noch lädt (oder nicht geladen werden konnte).
    u32 waiting = 0;
    // Gezeichnete Chunks aller Terrains (in draws und triangles mitgezählt) und Chunks, deren Netz
    // in diesem Frame hochgeladen wurde.
    u32 terrain_chunks = 0;
    u32 terrain_uploads = 0;
    // GPU-getriebenes Zeichnen (R3.5): Pfad mit Mesh Shadern, Instanzen im Instanzpuffer (auch
    // Schatten und durchsichtige) und Meshlets aller Gruppen der Kamera.
    bool mesh_shaders = false;
    u32 instances = 0;
    u32 meshlets = 0;
    // Instanzen dauerhaft auf der GPU (R6.1, TD-46): geändert (neu, bewegt, entfernt), in den
    // Puffer dieses Frames geschrieben, und ob die Gruppen der Meshlets neu entstanden sind.
    u32 instances_changed = 0;
    u32 instance_writes = 0;
    bool groups_rebuilt = false;
    // Was die GPU für die Kamera gezählt hat, einige Frames alt: gezeichnete Meshlets und ihre
    // Dreiecke, aussortiert am Stumpf, am Normalenkegel und durch Verdeckung (Hi-Z).
    u32 meshlets_drawn = 0;
    u32 triangles_drawn = 0;
    u32 culled_frustum = 0;
    u32 culled_backface = 0;
    u32 culled_occluded = 0;
    // Skinning (R4.6): verformte Netze und ihre Eckpunkte in diesem Frame.
    u32 skinned = 0;
    u32 skinned_vertices = 0;
    // Lichter im Dunkeln (R6.3): Zellen des Gitters, Lichter mit Schatten im Atlas (Spot und Punkt)
    // und ihre Draw-Aufrufe.
    u32 clusters = 0;
    u32 shadow_spots = 0;
    u32 shadow_points = 0;
    u32 local_shadow_draws = 0;
    // Himmel und Nebel (R6.4): Himmel aus der Atmosphäre gezeichnet, Tabellen in diesem Frame neu
    // gerechnet, Zellen des Nebels (0 ohne Nebel).
    bool sky = false;
    bool sky_tables = false;
    u32 fog_cells = 0;
    // Vegetation (R6.5): gezeichnete Pflanzen (Bäume und Büsche, je eine Instanz pro Teilnetz in
    // instances), davon mit Schatten, Chunks mit Gras und die Halmplätze aller ihrer Dreiecke.
    u32 plants = 0;
    u32 plant_shadows = 0;
    u32 grass_chunks = 0;
    u32 grass_blades = 0;
    // Blöcke der Vegetation (R6.6, TD-70): Chunks mit Pflanzen, davon in diesem Frame neu gesetzt
    // (die übrigen ohne Vergleich behalten).
    u32 plant_blocks = 0;
    u32 plant_blocks_rebuilt = 0;
    // Raytracing (R6.6): TLAS gebaut und mit wie vielen Plätzen (leere mitgezählt, mindestens
    // einer, R7.2), Instanzen mit BLAS (davon mit älterer Fassung), BLAS
    // insgesamt und ihr Speicher, in diesem Frame gebaute BLAS und ihre Dreiecke, wartende Bauten.
    bool ray_tracing = false;
    u32 tlas_slots = 0;
    u32 ray_instances = 0;
    u32 ray_stale = 0;
    u32 blas_count = 0;
    u64 blas_bytes = 0;
    u32 blas_builds = 0;
    u32 blas_triangles = 0;
    u32 blas_pending = 0;
    // Weiche Schatten per Strahl, Verdeckung (0 aus, 1 im Bildraum, 2 per Strahl), Probes des
    // indirekten Lichts und davon in diesem Frame aktualisiert.
    bool soft_shadows = false;
    u32 ambient_occlusion = 0;
    u32 probes = 0;
    u32 probes_updated = 0;
    // Ruhiges Bild und Auflösung (R6.7): Denoiser lief, Auflösung der Szene und ihr Faktor zur
    // Auflösung des Ziels, Pflanzen als Impostor (in Chunks mit Draw-Aufruf), fertige Atlanten und
    // solche, die noch im Hintergrund entstehen oder hochgeladen werden.
    bool denoised = false;
    u32 scene_width = 0;
    u32 scene_height = 0;
    f32 resolution_scale = 1.0f;
    u32 impostor_chunks = 0;
    u32 impostor_plants = 0;
    u32 impostor_atlases = 0;
    u32 impostor_baking = 0;
    // Feuer, Spuren und Kamera (R6.8): Emitter mit Plätzen, ihre Plätze zusammen, Emitter ohne
    // Platz (über max_emitters oder Budget), Decals im Bild und über max_decals, Lichter mit Maske
    // oder Profil, Tiefenschärfe, Bewegungsunschärfe und Linsenreflexe liefen.
    u32 emitters = 0;
    u32 particle_slots = 0;
    u32 emitters_skipped = 0;
    u32 decals = 0;
    u32 decals_skipped = 0;
    u32 masked_lights = 0;
    bool depth_of_field = false;
    bool motion_blur = false;
    bool lens_flare = false;
};

// Liefert SPIR-V für einen Einstiegspunkt einer Shader-Datei (z. B. „pbr.slang“), für Hot Reload
// der Shader (PLAT-06). Der Renderer kennt keinen Shader-Compiler; die Anwendung reicht ihn
// hinein.
using ShaderSource = std::function<rhi::Result<std::vector<u32>>(
    std::string_view file, std::string_view entry, rhi::ShaderStage stage)>;

class GpuModel;

// Zeichnet die Welt (REND-07, REND-08, REND-09, REND-11, REND-15): von der ersten aktiven Kamera
// aus alle MeshRenderer und Terrains (seit R3.1, world::TerrainState), vorwärts mit PBR in ein
// HDR-Ziel, danach Tone Mapping in das Ziel.
// Vorher zeichnen vier Pässe die Schattenkarten der Sonne. Undurchsichtige Materialien kommen vor
// durchsichtigen; durchsichtige werden von hinten nach vorn sortiert und werfen keine Schatten.
// Seit R3.5 GPU-getrieben (REND-10, REND-13, ADR 0043): Jedes Netz ist eine Instanz aus Meshlets,
// die die GPU gegen Stumpf, Normalenkegel und Hi-Z prüft, mit Mesh Shadern oder indirekten Draws.
class Renderer {
public:
    // target_format: Format des Ziels, in das add_passes() zeichnet (meist der Backbuffer).
    [[nodiscard]] static rhi::Result<std::unique_ptr<Renderer>> create(rhi::Device& device,
                                                                       rhi::Format target_format);
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    [[nodiscard]] MeshStore& meshes() noexcept;
    // Gemeinsame Puffer für die Geometrie aller Meshes und Terrains (TD-23).
    [[nodiscard]] GeometryBuffer& geometry() noexcept;
    [[nodiscard]] MaterialStore& materials() noexcept;
    [[nodiscard]] rhi::Device& device() noexcept;

    // Ressourcen-Manager, aus dem der Renderer die Modelle der MeshRenderer lädt (R2.4). Ohne ihn
    // zeichnet er keine Meshes. Muss den Renderer überleben oder vorher zurückgesetzt werden.
    void set_resources(asset::ResourceManager* resources) noexcept;
    [[nodiscard]] asset::ResourceManager* resources() noexcept;
    // Posen für Netze mit Skin (R4.6). Ohne AnimationSystem bleiben sie in der Bindepose. Muss
    // den Renderer überleben oder vorher zurückgesetzt werden.
    void set_animation(const animation::AnimationSystem* animation) noexcept;
    // Mesh, auf das ref zeigt, wenn sein Modell geladen ist; beginnt sonst das Laden.
    [[nodiscard]] const GpuMesh* find_mesh(const asset::AssetRef& ref);
    // Modell zu einer Kennung, wenn geladen; beginnt sonst das Laden.
    [[nodiscard]] const GpuModel* find_model(asset::AssetId id);

    // Materialtabelle des Terrains (R3.2), Index = Materialnummer der Voxel. Anfangs
    // default_terrain_materials() ohne Texturen; Texturen lädt der Renderer über den
    // Ressourcen-Manager, sobald ein Terrain gezeichnet wird.
    void set_terrain_materials(std::vector<TerrainMaterial> materials);
    [[nodiscard]] const std::vector<TerrainMaterial>& terrain_materials() const noexcept;

    // Übersetzt die Shader des Renderers neu aus ihren Quellen und baut die Pipelines neu (Hot
    // Reload). Scheitert ein Shader, bleibt alles beim Alten.
    rhi::Result<void> reload_shaders(const ShaderSource& source);

    // Qualitätsstufe (R6.1): übernimmt die Werte in shadows, occlusion_culling, (R6.2)
    // temporal_aa, sharpen, bloom, bloom_levels und auto_exposure, (R6.3) clusters und
    // local_shadows, (R6.4) Himmel und Nebel, (R6.5) Vegetation und Gras, (R6.6) Raytracing,
    // (R6.7) Denoiser, Auflösung und Impostors sowie (R6.8) Partikel, Decals, Lichtmasken und
    // Kameraeffekte; danach lassen sich einzelne Werte überschreiben.
    // settings() liefert die zuletzt übernommenen.
    void apply_settings(const RenderSettings& settings);
    [[nodiscard]] const RenderSettings& settings() const noexcept;

    Lighting lighting;
    ShadowSettings shadows;
    // Färbt die Kaskaden der Schatten zur Prüfung ein.
    bool show_cascades = false;
    // Mesh Shader nutzen, wenn die GPU sie kann; sonst indirekte Draws (Rückfallpfad).
    bool use_mesh_shaders = true;
    // Verdeckte Meshlets über das Hi-Z aussortieren (zwei Phasen im Vorwärts-Pass).
    bool occlusion_culling = true;
    // Bildaufbau (R6.2): temporale Kantenglättung mit Nachschärfen danach, Bloom mit seiner Zahl
    // verkleinerter Stufen, automatische Belichtung. Bloom und Belichtung wirken nur, wenn die
    // Kamera PostProcess hat.
    bool temporal_aa = true;
    f32 sharpen = 0.25f;
    bool bloom = true;
    u32 bloom_levels = 6;
    bool auto_exposure = true;
    // Bewegungsvektoren statt des Bilds zeigen (Prüfung, R6.2): Rot und Grün sind die Bewegung in
    // x und y, 0,5 heißt still, 0 und 1 heißen 16 Pixel je Frame.
    bool show_motion = false;
    // Zeit seit dem letzten add_passes() in Sekunden für die Anpassung der Belichtung; ohne misst
    // der Renderer sie selbst (Tests setzen sie fest).
    std::optional<f32> frame_time;
    // Lichter im Dunkeln (R6.3): Froxel-Gitter der Lichter; clustered_lights false geht wie vor
    // R6.3 für jedes Pixel alle Lichter durch (Vergleich). show_light_count färbt das Bild nach der
    // Zahl der Lichter je Zelle (blau wenige, rot viele). Schatten der Spot- und Punktlichter im
    // Atlas.
    ClusterGrid clusters;
    bool clustered_lights = true;
    bool show_light_count = false;
    LocalShadowSettings local_shadows;
    // Himmel und Nebel (R6.4, ADR 0059): Hat die Welt TimeOfDay und Atmosphere, zeichnet der
    // Renderer den Himmel aus der Atmosphäre (Tabellen nach Hillaire), nimmt das Umgebungslicht
    // aus ihm und legt Luftperspektive und Nebel über alle Flächen. sky schaltet alles davon ab
    // (Himmel als Farbe wie vor R6.4), fog nur den Nebel. fog_cells ist das Froxel-Gitter des
    // Nebels (über das Bild und in der Tiefe), fog_temporal glättet über Bilder, fog_local_lights
    // lässt Spot- und Punktlichter im Nebel streuen.
    bool sky = true;
    bool fog = true;
    std::array<u32, 3> fog_cells{160, 90, 64};
    bool fog_temporal = true;
    bool fog_local_lights = true;
    // Vegetation und Wind (R6.5, ADR 0060): Bäume und Büsche aus den Pflanzen der Terrains
    // (world::TerrainData::plants) bis vegetation_distance Metern, die letzten 20 % ausgeblendet,
    // mit Schatten bis vegetation_shadows, davon der Anteil vegetation_density; Gras im Shader bis
    // grass_distance mit dem Faktor grass_density auf die Dichte. Der Wind der Welt (Wind) biegt
    // beides; wind schaltet ihn ab (alles steht still).
    bool vegetation = true;
    f32 vegetation_distance = 250.0f;
    f32 vegetation_shadows = 80.0f;
    f32 vegetation_density = 1.0f;
    bool grass = true;
    f32 grass_distance = 50.0f;
    f32 grass_density = 1.0f;
    bool wind = true;
    // Raytracing und globale Beleuchtung (R6.6, ADR 0061), nur mit Features::ray_tracing: BLAS je
    // Netz und Chunk in der Nähe (Terrain bis Stufe 1) und eine TLAS je Bild aus den Instanzen bis
    // ray_distance Metern, neue BLAS mit höchstens blas_budget Dreiecken je Bild. Damit weiche
    // Schatten der Sonne (Scheibe mit sun_angle Grad, soft_shadow_rays Strahlen je Pixel bis
    // soft_shadow_distance, dahinter die Kaskaden), Verdeckung per Strahl (über Bilder geglättet)
    // und indirektes Licht aus Probes um die Kamera (DDGI). Ohne Raytracing: Kaskaden, Verdeckung
    // im Bildraum (ao_samples Proben), Umgebungslicht aus dem Himmel.
    bool ray_tracing = true;
    f32 ray_distance = 150.0f;
    u32 blas_budget = 250000;
    bool soft_shadows = true;
    f32 soft_shadow_distance = 60.0f;
    u32 soft_shadow_rays = 4;
    f32 sun_angle = 1.5f;
    bool ambient_occlusion = true;
    f32 ao_radius = 1.0f;
    f32 ao_strength = 1.0f;
    u32 ao_samples = 8;
    u32 ao_rays = 1;
    bool global_illumination = true;
    std::array<u32, 3> gi_probes{24, 12, 24};
    f32 gi_spacing = 2.0f;
    u32 gi_cascades = 2;
    u32 gi_rays = 96;
    u32 gi_update_period = 4;
    // Verdeckung bzw. Bestrahlung der Probes statt des Bilds zeigen (Prüfung).
    bool show_occlusion = false;
    bool show_indirect = false;
    // Ruhiges Bild (R6.7, ADR 0062): Denoiser für Verdeckung und indirektes Licht. Verlauf je
    // Pixel über die Bewegungsvektoren mit höchstens denoise_history Bildern, verworfen nach
    // Abstand, Normale und Bewegung der Nachbarn (bewegte Pixel kürzer und auf die Nachbarschaft
    // begrenzt), danach denoise_passes Stufen eines Filters im Bild (À-trous) mit Kanten aus Tiefe,
    // Normale und Varianz. Aus: Verdeckung wie in R6.6 (5 × 5 Pixel und kurzer Verlauf), das
    // indirekte Licht ungefiltert.
    bool denoise = true;
    u32 denoise_passes = 3;
    f32 denoise_history = 32.0f;
    // Hochskalieren (R6.7): Alles bis zum TAA rechnet in resolution_scale mal der Größe des Ziels
    // (0,25 bis 1), das TAA rechnet auf die Größe des Ziels hoch (TAAU); Bloom, Belichtung und
    // Tone Mapping laufen danach. Ohne TAA rechnet die Szene immer in voller Größe. Mit
    // dynamic_resolution folgt der Faktor gpu_target_ms (Millisekunden der GPU je Bild, aus
    // gpu_time) zwischen min_resolution_scale und resolution_scale.
    f32 resolution_scale = 1.0f;
    bool dynamic_resolution = false;
    f32 gpu_target_ms = 16.6f;
    f32 min_resolution_scale = 0.5f;
    // GPU-Zeit eines fertigen Frames in Millisekunden (GpuProfiler::total_ms()), von der Anwendung
    // jedes Bild gesetzt; ohne bleibt die dynamische Auflösung stehen.
    std::optional<f32> gpu_time;
    // Impostors (R6.7, TD-77): Bäume und Büsche mit eingebauter Form ab impostor_distance Metern
    // als Ansicht aus einer Atlas-Textur (oktaedrisch, beim Anlegen der Pflanzentabelle auf der CPU
    // gebacken); auf den letzten 15 % davor blenden Netz und Impostor über das TAA ineinander.
    bool impostors = true;
    f32 impostor_distance = 90.0f;
    // Feuer, Spuren und Kamera (R6.8, ADR 0063). Partikel: Jeder ParticleEmitter bekommt Plätze
    // im Puffer der Partikel (zusammen höchstens particle_budget), die GPU lässt sie entstehen,
    // bewegt sie, sortiert sie nach der Tiefe und zeichnet sie nach allem anderen, beleuchtet aus
    // den Zellen und im Nebel; soft_particles blendet sie vor Flächen aus. Decals: Boxen in eigenen
    // Bits der Zellen, gemischt in Grundfarbe und Roughness von Netzen und Terrain. Lichtmasken:
    // Muster und Lichtprofile (IES) der Spot- und Punktlichter. Kameraeffekte: Tiefenschärfe und
    // Bewegungsunschärfe nach dem TAA, Vignette, Filmkorn, Aberration und Linsenschmutz im Tone
    // Mapping, alles nach PostProcess der Kamera.
    bool particles = true;
    u32 particle_budget = 16384;
    bool soft_particles = true;
    bool decals = true;
    bool light_masks = true;
    bool camera_effects = true;
    u32 dof_samples = 16;
    u32 motion_blur_samples = 8;
    // Zeit der Welt in Sekunden für flackernde Lichter (R6.3). Clients setzen die Zeit des Servers,
    // damit alle dasselbe Flackern sehen; ohne zählt der Renderer die Zeit seiner Frames.
    std::optional<f64> world_time;
    // Kamera statt der ersten aktiven Kamera der Welt, z. B. die Kamera des Editors, die nicht
    // zur Szene gehört (R2.2).
    std::optional<CameraView> camera_override;

    // Linien für diesen Frame; add_passes() zeichnet und leert sie.
    [[nodiscard]] DebugDraw& debug() noexcept;

    // Fügt Vorwärts-Pass und Tone Mapping hinzu. target muss das Format aus create() haben und
    // endet im Zustand ColorTarget, den Rest regelt der Graph. WorldTransform muss aktuell sein
    // (world::update_transforms()). Ohne aktive Kamera zeigt das Bild nur den Himmel.
    void add_passes(RenderGraph& graph, world::World& world, TextureHandle target);

    [[nodiscard]] const RenderStats& stats() const noexcept;

    // Auswahl per Klick (R2.2): Das nächste add_passes() zeichnet zusätzlich einen ID-Puffer
    // (Entity pro Pixel in R32Uint) und liest das Pixel (x, y) des Ziels zurück (oben links 0, 0).
    // Eine neue Anfrage ersetzt eine, die noch nicht gezeichnet ist.
    void request_pick(u32 x, u32 y);
    // Ergebnis, sobald die GPU fertig ist, also einige add_passes() später; sonst nichts. world
    // muss die Welt sein, die gezeichnet wurde.
    [[nodiscard]] std::optional<PickResult> take_pick(const world::World& world);

private:
    struct Impl;
    explicit Renderer(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

// Eine Textur im MaterialStore des Renderers, geladen aus einer Bilddatei über den
// Ressourcen-Manager (R3.2). Gibt sie beim Zerstören frei; der Renderer muss sie überleben.
class GpuTexture {
public:
    GpuTexture(Renderer& renderer, u32 texture, rhi::UploadTicket ticket = {});
    ~GpuTexture();
    GpuTexture(GpuTexture&& other) noexcept;
    GpuTexture& operator=(GpuTexture&& other) noexcept;
    GpuTexture(const GpuTexture&) = delete;
    GpuTexture& operator=(const GpuTexture&) = delete;

    // Bindloser Index der Textur.
    [[nodiscard]] u32 index() const noexcept {
        return texture_;
    }
    // Uploads im Hintergrund; benutzt werden darf die Textur erst, wenn das Ticket erledigt ist.
    [[nodiscard]] rhi::UploadTicket ticket() const noexcept {
        return ticket_;
    }

private:
    void release() noexcept;

    Renderer* renderer_ = nullptr;
    u32 texture_ = rhi::invalid_index;
    rhi::UploadTicket ticket_;
};

// Bild als Textur im sRGB-Format (Grundfarben).
class ColorTexture : public GpuTexture {
public:
    using GpuTexture::GpuTexture;
};

// Bild als lineare Textur (Normalen, Masken).
class DataTexture : public GpuTexture {
public:
    using GpuTexture::GpuTexture;
};

// Lichtprofil aus einer IES-Datei (R6.8, REND-23) als kleine lineare Textur (render::bake_ies()).
class LightProfileTexture : public GpuTexture {
public:
    using GpuTexture::GpuTexture;
};

// Meshes, Materialien und Texturen eines Modells im Renderer: Index im MeshStore pro asset::Mesh,
// Index im MaterialStore pro asset::Material, bindlose Indizes der hochgeladenen Bilder.
struct ModelInstance {
    std::vector<u32> meshes;
    std::vector<u32> materials;
    std::vector<u32> textures;
};

// Ein Modell auf der GPU, wie der Ressourcen-Manager es hält (ASSET-04): seine Meshes,
// Materialien und Texturen in den Speichern des Renderers und sein Aufbau (Knoten, Namen,
// Materialien) ohne Eckpunkte und Pixel. Gibt beim Zerstören alles wieder frei; der Renderer muss
// es überleben.
class GpuModel {
public:
    GpuModel(Renderer& renderer, ModelInstance instance, asset::Model layout,
             rhi::UploadTicket ticket = {});
    ~GpuModel();
    GpuModel(GpuModel&& other) noexcept;
    GpuModel& operator=(GpuModel&& other) noexcept;
    GpuModel(const GpuModel&) = delete;
    GpuModel& operator=(const GpuModel&) = delete;

    [[nodiscard]] const ModelInstance& instance() const noexcept {
        return instance_;
    }
    // Knoten, Meshes (ohne Eckpunkte), Materialien; Bilder ohne Pixel.
    [[nodiscard]] const asset::Model& layout() const noexcept {
        return layout_;
    }
    // Uploads im Hintergrund (TD-17); der Renderer zeichnet das Modell erst, wenn es erledigt ist.
    [[nodiscard]] rhi::UploadTicket ticket() const noexcept {
        return ticket_;
    }

private:
    void release() noexcept;

    Renderer* renderer_ = nullptr;
    ModelInstance instance_;
    asset::Model layout_;
    rhi::UploadTicket ticket_;
};

// Fertige Texturen eines Modells je Bild und Farbraum: Mip-Ketten in RGBA8 (prepare_textures())
// oder aus KTX2 umgewandelt (gekochte Modelle, R2.5), auch in BC7.
struct ModelTextures {
    std::map<std::pair<u32, bool>, asset::TextureData> textures;
};

// Rechnet die Mip-Ketten aller Texturen, die Materialien des Modells benutzen, in RGBA8. Braucht
// keine GPU und läuft deshalb im Hintergrund beim Laden (TD-17).
[[nodiscard]] ModelTextures prepare_textures(const asset::Model& model);

// Texturen eines gekochten Modells in target (im Hintergrund): BC7 aus der fertigen Fassung, sonst
// aus der KTX2-Datei umgewandelt. Nimmt die Daten aus cooked.
[[nodiscard]] asset::Result<ModelTextures> decode_textures(asset::CookedModel& cooked,
                                                           asset::TextureFormat target);

// Lädt Bilder, Materialien und Meshes eines Modells hoch. Bilder, die nur als Grundfarbe oder
// Emission dienen, werden sRGB, alle anderen linear. Mit textures laufen die Uploads im
// Hintergrund (GpuModel::ticket()); fehlt eine Textur darin, rechnet die GPU die Stufen aus den
// Pixeln des Modells wie ohne textures.
[[nodiscard]] rhi::Result<GpuModel> upload_model(Renderer& renderer, const asset::Model& model,
                                                 const ModelTextures* textures = nullptr);

// Woher der Lader für glTF-Modelle liest (R2.5, ADR 0036).
struct ModelLoading {
    // Gekochte Modelle aus diesem Cache, wenn sie aktuell sind. nullptr: immer aus den Quellen.
    const asset::AssetCache* cache = nullptr;
    // Kocht veraltete Modelle und legt sie in den Cache (Editor). Ohne kommt ein veraltetes Modell
    // aus der Quelle, mit einfachen Tangenten und Mip-Stufen auf der CPU (Spiel, Server).
    asset::ModelCooker cook;
    // Kocht Einzeltexturen (z. B. des Terrains) zu KTX2 und legt sie in den Cache (R4.3). Ohne
    // kommt eine veraltete Textur aus der Bilddatei mit Mip-Stufen auf der CPU.
    asset::ImageCooker cook_image;
};

// Meldet beim Ressourcen-Manager, wie GpuModel aus glTF-Dateien entstehen: lesen (aus dem Cache,
// gekocht oder aus der Quelle) im Hintergrund, hochladen in update(). Ein neu geladenes Modell
// ersetzt das alte erst, wenn seine Uploads fertig sind (TD-30). Seit R3.2 auch ColorTexture und
// DataTexture aus Bilddateien (Mip-Stufen im Hintergrund, Upload in update()). renderer und
// loading.cache müssen den Manager überleben.
void register_loaders(asset::ResourceManager& resources, Renderer& renderer,
                      ModelLoading loading = {});

// Wie oft der Lader aus welcher Quelle gelesen hat, seit dem Start (Messung, Tests).
struct LoadCounts {
    u32 cached = 0;
    u32 cooked = 0;
    u32 source = 0;
};
[[nodiscard]] LoadCounts model_load_counts() noexcept;
// Dasselbe für ColorTexture und DataTexture.
[[nodiscard]] LoadCounts texture_load_counts() noexcept;

// Legt für die Knoten der Szene Entities an (Name, Transform, MeshRenderer mit Verweisen auf das
// Modell model_id, Hierarchie) unter einer neuen Wurzel-Entity und liefert sie.
world::Entity spawn_model(world::World& world, const asset::Model& layout, asset::AssetId model_id,
                          std::string_view name);

} // namespace ngine::render
