module;

#include <array>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <vector>

// Raytracing und globale Beleuchtung (R6.6, ADR 0061): was der Renderer ohne GPU über
// Beschleunigungsstrukturen und das Gitter der Probes rechnet. RayTable hält je Platz der
// Instanztabelle, welche BLAS die Instanz in der TLAS hat, plant die Bauten mit Budget und gibt
// BLAS frei, die niemand mehr braucht. Die Probes liegen in Kaskaden um die Kamera, eingerastet
// auf ihr Raster und ringförmig gespeichert, damit sie beim Bewegen ihre Werte behalten.
export module ngine.render:raytracing;

import ngine.core;
import ngine.math;
import ngine.rhi;
import :instances;

export namespace ngine::render {

// Wer einen Strahl sieht (Maske der Instanz in der TLAS, wie rt.slang): Schatten und Verdeckung,
// indirektes Licht der Probes.
inline constexpr u32 ray_mask_shadow = 1;
inline constexpr u32 ray_mask_light = 2;
// Leere Plätze der TLAS (raytracing.slang): ein Bit, das kein Strahl abfragt.
inline constexpr u32 ray_mask_none = 0x80;
// Art der Eckpunkte einer Instanz (für Treffer in rt.slang): Netze (asset::Vertex, 48 Bytes),
// Terrain (32 Bytes mit Gewichten der Materialien).
inline constexpr u32 ray_kind_mesh = 0;
inline constexpr u32 ray_kind_terrain = 1;
// Schalter in GpuRayRecord::flags: Die BLAS gehört zu einer älteren Fassung der Geometrie (bis die
// neue gebaut ist); Treffer kennen ihre Dreiecke nicht.
inline constexpr u32 ray_record_stale = 0x100;
// Schalter in GpuRayRecord::flags: Die Alpha-Maske des Materials entscheidet über Treffer.
inline constexpr u32 ray_record_alpha = 0x200;

// Was Strahlen über eine Instanz wissen, wie rt.slang es liest (32 Bytes, je Platz der
// Instanztabelle): BLAS (0: nicht in der TLAS), erster Index ihrer Dreiecke, Maske, Art und
// Schalter.
struct GpuRayRecord {
    u64 blas = 0;
    u64 indices = 0;
    u32 mask = 0;
    u32 flags = 0;
    u32 reserved[2] = {};
};
static_assert(sizeof(GpuRayRecord) == 32);

// Eine BLAS, die gebaut werden soll.
struct BlasBuild {
    u64 key = 0;
    rhi::BlasTriangles triangles;
    bool every_frame = false;
};

// Zahlen der BLAS für Statistik und Tests.
struct BlasStats {
    // Gebaute Strukturen und ihr Speicher, Bauten in diesem Frame und ihre Dreiecke, wartende
    // Aufträge.
    u32 structures = 0;
    u64 bytes = 0;
    u32 builds = 0;
    u32 triangles_built = 0;
    u32 pending = 0;
    // Plätze mit BLAS (in der TLAS möglich) und davon mit einer älteren Fassung.
    u32 records = 0;
    u32 stale = 0;
};

// BLAS je Geometrie und ein Eintrag je Platz der Instanztabelle (GpuRayRecord). Kennt keine GPU:
// Gebaute Strukturen kommen über built() herein, Tests geben nullptr.
class RayTable {
public:
    // Ein Platz bekommt neue Geometrie (oder keine mehr, geometry.key 0). Ist ihre BLAS noch nicht
    // gebaut, behält der Platz seine alte BLAS, bis die neue fertig ist (Graben, Stufen des
    // Streamings), und der Auftrag kommt in die Warteschlange.
    void bind(u32 slot, const RayGeometry& geometry);
    // Aufträge dieses Frames: alle verformten (every_frame) und dazu nach Vorrang (kleiner zuerst)
    // so viele, bis budget Dreiecke erreicht sind, mindestens einer.
    [[nodiscard]] std::vector<BlasBuild> take_builds(u64 budget);
    // Ergebnis eines Baus (structure darf in Tests nullptr sein, address 0 heißt gescheitert).
    void built(u64 key, std::unique_ptr<rhi::AccelerationStructure> structure, u64 address,
               u64 bytes = 0);
    // Gibt Strukturen frei, die seit keep_frames Frames kein Platz mehr nutzt; zählt den Frame.
    void end_frame(u64 frame, u32 keep_frames = 4);
    // Struktur einer gebauten BLAS (für den Bau auf der GPU), sonst nullptr.
    [[nodiscard]] rhi::AccelerationStructure* structure(u64 key) const;
    [[nodiscard]] std::span<const GpuRayRecord> records() const noexcept {
        return records_;
    }
    // Plätze, deren Eintrag sich seit dem letzten Aufruf geändert hat, aufsteigend; leert die
    // Liste.
    [[nodiscard]] std::vector<u32> take_dirty();
    [[nodiscard]] const BlasStats& stats() const noexcept {
        return stats_;
    }
    // Alles vergessen (z. B. wenn Raytracing ausgeschaltet wird).
    void clear();

private:
    struct Entry {
        std::unique_ptr<rhi::AccelerationStructure> structure;
        u64 address = 0;
        u64 bytes = 0;
        rhi::BlasTriangles triangles;
        bool every_frame = false;
        // Plätze, die die Struktur gerade nutzen (auch als alte Fassung), und wann zuletzt.
        u32 users = 0;
        u64 last_used = 0;
        // Wartet auf den Bau; Vorrang des dringendsten Platzes.
        bool pending = false;
        f32 priority = 0.0f;
    };
    struct Binding {
        u64 key = 0;
        // Alte Fassung, die der Platz zeigt, bis key gebaut ist (0: keine).
        u64 shown = 0;
        u32 mask = 0;
        u32 kind = 0;
        bool alpha_test = false;
        u64 indices = 0;
    };
    void use(u64 key);
    void unuse(u64 key);
    void update_record(u32 slot);

    std::unordered_map<u64, Entry> entries_;
    std::vector<Binding> bindings_;
    std::vector<GpuRayRecord> records_;
    std::vector<u32> dirty_;
    std::vector<u8> dirty_marked_;
    // Plätze, die auf eine BLAS warten, je Kennung.
    std::unordered_map<u64, std::vector<u32>> waiting_;
    BlasStats stats_;
    u64 frame_ = 0;
};

// Pässe des Raytracings und der Verdeckung (für die Kosten je Pass im Editor und in Berichten).
inline constexpr std::array<std::string_view, 6> ray_pass_names{
    "Strukturen (Raytracing)", "Probes (Strahlen)",     "Probes (aktualisieren)",
    "Verdeckung (Strahlen)",   "Verdeckung (Bildraum)", "Verdeckung auftragen"};
[[nodiscard]] bool is_ray_pass(std::string_view name);

// --- Probes für indirektes Licht (DDGI) -----------------------------------------------------

// Größte Zahl von Kaskaden des Gitters.
inline constexpr u32 max_probe_cascades = 2;
// Texel je Probe in den Texturen: Bestrahlung 6 × 6 und Abstand 10 × 10, je mit einem Rand von
// einem Texel (Oktaeder-Abbildung).
inline constexpr u32 probe_irradiance_texels = 8;
inline constexpr u32 probe_distance_texels = 12;

// Gitter der Probes, wie die Qualitätsstufe es vorgibt.
struct ProbeGridDesc {
    // Probes je Achse in jeder Kaskade.
    std::array<u32, 3> counts{24, 12, 24};
    // Abstand der Probes in der feinsten Kaskade in Metern; jede weitere ist cascade_scale-mal so
    // grob.
    f32 spacing = 2.0f;
    u32 cascades = 2;
    f32 cascade_scale = 4.0f;
    // Strahlen je Probe und Aktualisierung; jede Probe kommt jedes update_period-te Bild dran.
    u32 rays = 96;
    u32 update_period = 4;
};

// Eine Kaskade in einem Frame: Lage der Probe mit der kleinsten Zelle (in der Mitte der Zelle) und
// diese Zelle im Raster der Welt.
struct ProbeCascade {
    math::DVec3 origin;
    std::array<i64, 3> cell{};
    f64 spacing = 1.0;
};

// Kaskaden um die Kamera: Die Kamera liegt in der Mitte des Gitters, eingerastet auf das Raster
// der Kaskade (Probes springen nicht, sie rücken nur am Rand nach).
[[nodiscard]] std::vector<ProbeCascade> probe_cascades(const ProbeGridDesc& desc,
                                                       math::DVec3 camera);
// Platz einer Probe der Welt (Zelle) im ringförmigen Speicher ihrer Kaskade.
[[nodiscard]] u32 probe_storage(const std::array<i64, 3>& cell, const std::array<u32, 3>& counts);
// Probes je Kaskade und insgesamt.
[[nodiscard]] u32 probes_per_cascade(const ProbeGridDesc& desc) noexcept;
// Größe der Texturen (Bestrahlung, Abstand): je Zeile alle Probes einer Ebene in x und y, je
// Spalte z und Kaskade.
[[nodiscard]] rhi::Extent2D probe_texture_extent(const ProbeGridDesc& desc, u32 texels) noexcept;
// Probes, die ein Frame aktualisiert: jede update_period-te, versetzt um die Nummer des Frames.
struct ProbeUpdate {
    u32 phase = 0;
    u32 count = 0;
};
[[nodiscard]] ProbeUpdate probe_update(const ProbeGridDesc& desc, u64 frame) noexcept;
// Richtung des Strahls i von n auf einer Fibonacci-Kugel (gleichmäßig verteilt, Länge 1).
[[nodiscard]] math::Vec3 fibonacci_direction(u32 i, u32 n) noexcept;
// Geschichtete Richtung (R6.7, TD-89): Strahl i von n bleibt im Band gleicher Fläche
// 1 − 2(i + 1)/n ≤ y < 1 − 2i/n und liegt darin nach u (0 bis 1); v dreht um die Hochachse.
// Wie probe_ray_direction() in probes.slang ohne die Drehung des Bilds.
[[nodiscard]] math::Vec3 stratified_direction(u32 i, u32 n, f32 u, f32 v) noexcept;
// Versatz je Bild für die Schichtung: nach dem goldenen Schnitt (u) und nach der Plastikzahl (v),
// damit aufeinanderfolgende Bilder das Band gleichmäßig füllen.
[[nodiscard]] math::Vec2 stratified_offset(u64 frame) noexcept;

} // namespace ngine::render
