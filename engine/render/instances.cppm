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
    u32 set(const InstanceKey& key, const GpuInstance& data, const InstanceLayout& layout);
    // Entfernt, was in diesem Frame nicht gesetzt wurde.
    void end_frame();

    // Alle Plätze bis capacity(); freie haben meshlet_count 0.
    [[nodiscard]] std::span<const GpuInstance> data() const noexcept {
        return data_;
    }
    [[nodiscard]] std::span<const InstanceLayout> layouts() const noexcept {
        return layouts_;
    }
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

    std::unordered_map<InstanceKey, u32, InstanceKeyHash> index_;
    std::vector<InstanceKey> keys_;
    std::vector<GpuInstance> data_;
    std::vector<InstanceLayout> layouts_;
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
