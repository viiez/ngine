module;

#include <cstddef>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

// Instanzen dauerhaft auf der GPU (R6.1, TD-46): Jede Instanz hat einen festen Platz, solange sie
// besteht. Der Renderer setzt in jedem Frame alle Instanzen; die Tabelle merkt sich, welche sich
// geändert haben, und jeder Frame-Platz schreibt nur, was sich seit seiner letzten Nutzung geändert
// hat. Die Lage steht relativ zu einem Anker, der der Kamera nur in Sprüngen folgt, damit ruhende
// Instanzen auch bei bewegter Kamera gleich bleiben (ADR 0056).
export module ngine.render:instances;

import ngine.core;
import ngine.math;
import ngine.rhi;
import :culling;

export namespace ngine::render {

// Wer eine Instanz besitzt: eine Entity und ein Teil von ihr (Teilnetz; Chunk mit Koordinate
// und Stufe).
struct InstanceKey {
    u64 owner = 0;
    u64 part = 0;
    u64 detail = 0;
    bool operator==(const InstanceKey&) const = default;
};

struct InstanceKeyHash {
    usize operator()(const InstanceKey& key) const noexcept {
        // 64-Bit-Werte mischen (wie boost::hash_combine, mit 64-Bit-Konstante).
        u64 h = key.owner * 0x9E3779B97F4A7C15ull;
        h ^= key.part + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
        h ^= key.detail + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
        return static_cast<usize>(h);
    }
};

// Was die Gruppen der Meshlets über eine Instanz wissen müssen (ändert es sich, entstehen die
// Gruppen neu).
struct InstanceLayout {
    // Kategorie der Gruppen (render::detail::Category als Zahl).
    u8 category = 0;
    // Block der Geometrie und sein Indexpuffer.
    u32 block = 0;
    const rhi::Buffer* index_buffer = nullptr;
    bool operator==(const InstanceLayout&) const = default;
};

// Geometrie einer Instanz für Ray Queries (R6.6): aus ihr entsteht die BLAS, die die Instanz in
// der TLAS hat. key 0 heißt: keine Strahlen (die Instanz fehlt in der TLAS).
struct RayGeometry {
    // Kennung der Dreiecke: gleiche Kennung, gleiche BLAS (Teilnetz eines Netzes, Fassung eines
    // Chunks).
    u64 key = 0;
    rhi::BlasTriangles triangles;
    // Wer die Strahlen sieht (ray_mask_*) und welche Art von Eckpunkten (ray_kind_*).
    u32 mask = 0;
    u32 kind = 0;
    // Verformte Netze: BLAS in jedem Frame neu (zählt nicht ins Budget).
    bool every_frame = false;
    // Alpha der Grundfarbe entscheidet, ob ein Strahl trifft (Maske und Durchsichtiges): in der
    // TLAS nicht undurchsichtig, rt.slang prüft das Material.
    bool alpha_test = false;
    // Vorrang beim Bau: kleiner zuerst (Abstand zur Kamera in Metern).
    f32 priority = 0.0f;
};

class InstanceTable {
public:
    explicit InstanceTable(u32 slots = 1);

    // Zahl der Frame-Plätze (Frames im Flug); setzt alle Plätze auf „alles schreiben“.
    void set_slots(u32 slots);
    [[nodiscard]] u32 slots() const noexcept {
        return static_cast<u32>(pending_.size());
    }

    // Beginnt einen Frame. Instanzen, die bis end_frame() nicht gesetzt werden, fallen weg.
    void begin_frame();
    // Setzt die Instanz zu key und liefert ihren Platz, der gleich bleibt, solange sie besteht.
    // ray: Geometrie für Ray Queries (R6.6); ändert sie sich, steht der Platz in ray_changes().
    u32 set(const InstanceKey& key, const GpuInstance& data, const InstanceLayout& layout,
            const RayGeometry& ray = {});
    // Blöcke (R6.6, TD-70): Instanzen, die zusammen kommen und gehen, etwa die Pflanzen eines
    // Chunks. keep_block() liefert true, wenn der Block in dieser Fassung schon besteht; dann
    // gelten alle seine Instanzen in diesem Frame als gesetzt, ohne sie einzeln zu vergleichen.
    // Sonst beginnt begin_block() ihn neu: Alle set() bis end_block() gehören zum Block, und was
    // der Block vorher hatte und nicht wieder gesetzt wird, fällt mit end_frame() weg.
    [[nodiscard]] bool keep_block(u64 block, u64 version);
    void begin_block(u64 block, u64 version);
    void end_block();
    // Instanzen im Block (Statistik, Tests); 0 für unbekannte Blöcke.
    [[nodiscard]] u32 block_size(u64 block) const;
    // Entfernt, was in diesem Frame nicht gesetzt wurde.
    void end_frame();

    // Alle Plätze bis capacity(); freie haben meshlet_count 0.
    [[nodiscard]] std::span<const GpuInstance> data() const noexcept {
        return data_;
    }
    [[nodiscard]] std::span<const InstanceLayout> layouts() const noexcept {
        return layouts_;
    }
    [[nodiscard]] std::span<const RayGeometry> rays() const noexcept {
        return rays_;
    }
    // Plätze, deren Geometrie für Ray Queries sich geändert hat (neu, anders, entfernt), seit dem
    // letzten Aufruf, aufsteigend; leert die Liste.
    [[nodiscard]] std::vector<u32> take_ray_changes();
    [[nodiscard]] bool live(u32 index) const noexcept {
        return index < live_.size() && live_[index] != 0;
    }
    [[nodiscard]] u32 size() const noexcept {
        return static_cast<u32>(index_.size());
    }
    [[nodiscard]] u32 capacity() const noexcept {
        return static_cast<u32>(data_.size());
    }
    [[nodiscard]] std::optional<u32> find(const InstanceKey& key) const;

    // Zählt hoch, wenn Instanzen dazukommen oder wegfallen oder sich Layout oder Zahl der
    // Meshlets einer Instanz ändern: Dann müssen die Gruppen neu entstehen.
    [[nodiscard]] u64 structure() const noexcept {
        return structure_;
    }

    // Plätze, die der Frame-Platz slot schreiben muss, aufsteigend; leert seine Liste. all ist
    // true, wenn er alles schreiben muss (dann ist die Liste leer).
    struct Dirty {
        bool all = false;
        std::vector<u32> indices;
    };
    [[nodiscard]] Dirty take_dirty(u32 slot);
    // Der Frame-Platz slot muss beim nächsten Mal alles schreiben (z. B. neuer, größerer Puffer).
    void invalidate(u32 slot);

    // Instanzen, die sich im letzten Frame geändert haben (neu, bewegt, entfernt).
    [[nodiscard]] u32 changed_last_frame() const noexcept {
        return changed_;
    }

private:
    void mark(u32 index);
    void mark_ray(u32 index);

    std::unordered_map<InstanceKey, u32, InstanceKeyHash> index_;
    std::vector<InstanceKey> keys_;
    std::vector<GpuInstance> data_;
    std::vector<InstanceLayout> layouts_;
    std::vector<RayGeometry> rays_;
    std::vector<u32> ray_changes_;
    std::vector<u8> ray_marked_;
    // Blöcke (TD-70): Fassung, Plätze und der Frame, in dem der Block zuletzt galt.
    struct Block {
        u64 version = 0;
        std::vector<u32> slots;
        u64 seen = 0;
    };
    std::unordered_map<u64, Block> blocks_;
    Block* current_block_ = nullptr;
    std::vector<u8> live_;
    std::vector<u64> seen_;
    std::vector<u32> free_;
    // Je Frame-Platz: geänderte Plätze, ob ein Platz schon in der Liste steht, alles schreiben.
    struct Pending {
        std::vector<u32> indices;
        std::vector<u8> marked;
        bool all = true;
    };
    std::vector<Pending> pending_;
    u64 frame_ = 0;
    u64 structure_ = 0;
    u32 changed_ = 0;
    u32 changing_ = 0;
};

// Anker der Instanzen: Ursprung, relativ zu dem ihre Lage in f32 steht. Er folgt der Kamera nur,
// wenn sie sich weiter als anchor_range entfernt, und rastet dann auf ein Raster von anchor_step
// ein. In anchor_range bleibt f32 auf rund 0,1 mm genau.
inline constexpr f64 anchor_range = 1024.0;
inline constexpr f64 anchor_step = 64.0;
[[nodiscard]] math::DVec3 next_anchor(std::optional<math::DVec3> current, math::DVec3 camera);

} // namespace ngine::render
