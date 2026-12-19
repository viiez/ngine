module;

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <span>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

module ngine.render;

import ngine.core;
import ngine.math;
import ngine.rhi;

namespace ngine::render {

// --- RayTable ---------------------------------------------------------------------------------

void RayTable::use(u64 key) {
    if (key == 0) {
        return;
    }
    Entry& entry = entries_[key];
    ++entry.users;
    entry.last_used = frame_;
}

void RayTable::unuse(u64 key) {
    if (key == 0) {
        return;
    }
    const auto found = entries_.find(key);
    if (found == entries_.end() || found->second.users == 0) {
        return;
    }
    --found->second.users;
    found->second.last_used = frame_;
}

void RayTable::update_record(u32 slot) {
    const Binding& binding = bindings_[slot];
    GpuRayRecord record{};
    if (binding.key != 0) {
        const auto own = entries_.find(binding.key);
        const bool ready = own != entries_.end() && own->second.address != 0;
        u64 address = ready ? own->second.address : 0;
        bool stale = false;
        if (!ready && binding.shown != 0) {
            const auto old = entries_.find(binding.shown);
            if (old != entries_.end() && old->second.address != 0) {
                address = old->second.address;
                stale = true;
            }
        }
        if (address != 0) {
            record = {.blas = address,
                      .indices = binding.indices,
                      .mask = binding.mask,
                      .flags = binding.kind | (stale ? ray_record_stale : 0u) |
                               (binding.alpha_test ? ray_record_alpha : 0u)};
        }
    }
    GpuRayRecord& current = records_[slot];
    if (current.blas != record.blas || current.indices != record.indices ||
        current.mask != record.mask || current.flags != record.flags) {
        current = record;
        if (dirty_marked_[slot] == 0) {
            dirty_marked_[slot] = 1;
            dirty_.push_back(slot);
        }
    }
}

void RayTable::bind(u32 slot, const RayGeometry& geometry) {
    if (bindings_.size() <= slot) {
        bindings_.resize(slot + 1);
        records_.resize(slot + 1);
        dirty_marked_.resize(slot + 1, 0);
    }
    Binding& binding = bindings_[slot];
    if (geometry.key == 0) {
        unuse(binding.key);
        unuse(binding.shown);
        binding = {};
        update_record(slot);
        return;
    }
    if (geometry.key != binding.key) {
        use(geometry.key);
        const auto old = entries_.find(binding.key);
        const bool old_ready = old != entries_.end() && old->second.address != 0;
        const Entry& fresh = entries_[geometry.key];
        if (fresh.address != 0 && !fresh.every_frame) {
            // Neue Fassung steht schon: alte loslassen.
            unuse(binding.key);
            unuse(binding.shown);
            binding.shown = 0;
        } else if (old_ready) {
            // Die alte Fassung zeigen, bis die neue gebaut ist.
            unuse(binding.shown);
            binding.shown = binding.key;
        } else {
            unuse(binding.key);
        }
        binding.key = geometry.key;
    }
    binding.mask = geometry.mask;
    binding.kind = geometry.kind;
    binding.alpha_test = geometry.alpha_test;
    binding.indices = geometry.triangles.index_address;

    Entry& entry = entries_[geometry.key];
    entry.triangles = geometry.triangles;
    entry.every_frame = geometry.every_frame;
    entry.last_used = frame_;
    if (entry.address == 0 || entry.every_frame) {
        entry.priority =
            entry.pending ? std::min(entry.priority, geometry.priority) : geometry.priority;
        entry.pending = true;
        waiting_[geometry.key].push_back(slot);
    }
    update_record(slot);
}

std::vector<BlasBuild> RayTable::take_builds(u64 budget) {
    std::vector<std::pair<f32, u64>> queue;
    std::vector<BlasBuild> builds;
    for (auto& [key, entry] : entries_) {
        // Verformte Netze in jedem Frame, solange ein Platz sie nutzt (die Eckpunkte ändern sich
        // auch an gleicher Adresse).
        if (entry.every_frame && entry.users > 0) {
            builds.push_back({.key = key, .triangles = entry.triangles, .every_frame = true});
            entry.pending = false;
            continue;
        }
        if (!entry.pending) {
            continue;
        }
        if (entry.users == 0) {
            // Niemand wartet mehr darauf.
            entry.pending = false;
            continue;
        }
        queue.emplace_back(entry.priority, key);
    }
    // Nach Vorrang, bei Gleichstand nach Kennung (unabhängig von der Reihenfolge der Tabelle).
    std::ranges::sort(queue);
    u64 triangles = 0;
    usize taken = 0;
    for (const auto& [priority, key] : queue) {
        Entry& entry = entries_[key];
        if (taken > 0 && triangles + entry.triangles.triangle_count > budget) {
            break;
        }
        builds.push_back({.key = key, .triangles = entry.triangles, .every_frame = false});
        entry.pending = false;
        triangles += entry.triangles.triangle_count;
        ++taken;
    }
    stats_.builds = static_cast<u32>(builds.size());
    stats_.triangles_built = 0;
    for (const BlasBuild& build : builds) {
        stats_.triangles_built += build.triangles.triangle_count;
    }
    stats_.pending = static_cast<u32>(queue.size() - taken);
    return builds;
}

void RayTable::built(u64 key, std::unique_ptr<rhi::AccelerationStructure> structure, u64 address,
                     u64 bytes) {
    const auto found = entries_.find(key);
    if (found == entries_.end()) {
        return;
    }
    Entry& entry = found->second;
    const u64 previous = entry.address;
    if (structure) {
        entry.structure = std::move(structure);
    }
    entry.address = address;
    entry.bytes = bytes;
    if (previous != 0 && previous != address) {
        // Neu angelegt (verformtes Netz, das gewachsen ist): Alle Plätze, die die Struktur zeigen,
        // auch als alte Fassung, bekommen die neue Adresse; die alte gibt das Device frei.
        for (u32 slot = 0; slot < bindings_.size(); ++slot) {
            if (bindings_[slot].key == key || bindings_[slot].shown == key) {
                update_record(slot);
            }
        }
    }
    const auto waiting = waiting_.find(key);
    if (waiting == waiting_.end()) {
        return;
    }
    const std::vector<u32> slots = std::move(waiting->second);
    waiting_.erase(waiting);
    for (const u32 slot : slots) {
        if (slot >= bindings_.size() || bindings_[slot].key != key) {
            continue;
        }
        Binding& binding = bindings_[slot];
        if (address != 0 && binding.shown != 0) {
            unuse(binding.shown);
            binding.shown = 0;
        }
        update_record(slot);
    }
}

void RayTable::end_frame(u64 frame, u32 keep_frames) {
    std::erase_if(entries_, [&](const auto& item) {
        const Entry& entry = item.second;
        return entry.users == 0 && entry.last_used + keep_frames < frame;
    });
    for (auto it = waiting_.begin(); it != waiting_.end();) {
        it = entries_.contains(it->first) ? std::next(it) : waiting_.erase(it);
    }
    stats_.structures = 0;
    stats_.bytes = 0;
    for (const auto& [key, entry] : entries_) {
        if (entry.address != 0) {
            ++stats_.structures;
            stats_.bytes += entry.bytes;
        }
    }
    stats_.records = 0;
    stats_.stale = 0;
    for (const GpuRayRecord& record : records_) {
        if (record.blas != 0) {
            ++stats_.records;
            if ((record.flags & ray_record_stale) != 0) {
                ++stats_.stale;
            }
        }
    }
    frame_ = frame + 1;
}

rhi::AccelerationStructure* RayTable::structure(u64 key) const {
    const auto found = entries_.find(key);
    return found == entries_.end() ? nullptr : found->second.structure.get();
}

std::vector<u32> RayTable::take_dirty() {
    std::vector<u32> dirty = std::move(dirty_);
    dirty_.clear();
    for (const u32 slot : dirty) {
        dirty_marked_[slot] = 0;
    }
    std::ranges::sort(dirty);
    return dirty;
}

void RayTable::clear() {
    entries_.clear();
    bindings_.clear();
    records_.clear();
    dirty_.clear();
    dirty_marked_.clear();
    waiting_.clear();
    stats_ = {};
}

bool is_ray_pass(std::string_view name) {
    return std::ranges::find(ray_pass_names, name) != ray_pass_names.end();
}

// --- Probes ----------------------------------------------------------------------------------

namespace {

i64 floor_div(f64 value, f64 step) {
    return static_cast<i64>(std::floor(value / step));
}

u32 positive_mod(i64 value, u32 count) {
    const i64 n = count;
    const i64 r = value % n;
    return static_cast<u32>(r < 0 ? r + n : r);
}

} // namespace

std::vector<ProbeCascade> probe_cascades(const ProbeGridDesc& desc, math::DVec3 camera) {
    std::vector<ProbeCascade> cascades;
    f64 spacing = std::max(static_cast<f64>(desc.spacing), 0.01);
    const u32 count = std::clamp(desc.cascades, 1u, max_probe_cascades);
    for (u32 c = 0; c < count; ++c) {
        ProbeCascade cascade{.spacing = spacing};
        const std::array<f64, 3> at{camera.x, camera.y, camera.z};
        std::array<f64, 3> origin{};
        for (u32 axis = 0; axis < 3; ++axis) {
            // Die Kamera liegt in der Zelle in der Mitte des Gitters.
            cascade.cell[axis] =
                floor_div(at[axis], spacing) - static_cast<i64>(desc.counts[axis] / 2);
            // Probes in der Mitte ihrer Zelle: Flächen auf ganzen Metern (Böden, Wände) liegen
            // so nicht auf einer Probe, die sonst halb in der Wand stäke.
            origin[axis] = (static_cast<f64>(cascade.cell[axis]) + 0.5) * spacing;
        }
        cascade.origin = {origin[0], origin[1], origin[2]};
        cascades.push_back(cascade);
        spacing *= std::max(static_cast<f64>(desc.cascade_scale), 1.0);
    }
    return cascades;
}

u32 probe_storage(const std::array<i64, 3>& cell, const std::array<u32, 3>& counts) {
    return positive_mod(cell[0], counts[0]) +
           counts[0] *
               (positive_mod(cell[1], counts[1]) + counts[1] * positive_mod(cell[2], counts[2]));
}

u32 probes_per_cascade(const ProbeGridDesc& desc) noexcept {
    return desc.counts[0] * desc.counts[1] * desc.counts[2];
}

rhi::Extent2D probe_texture_extent(const ProbeGridDesc& desc, u32 texels) noexcept {
    const u32 cascades = std::clamp(desc.cascades, 1u, max_probe_cascades);
    return {.width = desc.counts[0] * desc.counts[1] * texels,
            .height = desc.counts[2] * cascades * texels};
}

ProbeUpdate probe_update(const ProbeGridDesc& desc, u64 frame) noexcept {
    const u32 cascades = std::clamp(desc.cascades, 1u, max_probe_cascades);
    const u32 total = probes_per_cascade(desc) * cascades;
    const u32 period = std::max(desc.update_period, 1u);
    const auto phase = static_cast<u32>(frame % period);
    const u32 count = total > phase ? (total - phase + period - 1) / period : 0;
    return {.phase = phase, .count = count};
}

math::Vec3 fibonacci_direction(u32 i, u32 n) noexcept {
    constexpr f32 golden_angle = 2.39996323f;
    const f32 y = 1.0f - (static_cast<f32>(i) + 0.5f) * 2.0f / static_cast<f32>(std::max(n, 1u));
    const f32 r = std::sqrt(std::max(1.0f - y * y, 0.0f));
    const f32 phi = static_cast<f32>(i) * golden_angle;
    return {std::cos(phi) * r, y, std::sin(phi) * r};
}

math::Vec3 stratified_direction(u32 i, u32 n, f32 u, f32 v) noexcept {
    constexpr f32 golden_angle = 2.39996323f;
    constexpr f32 two_pi = 6.28318531f;
    const f32 y = 1.0f - (static_cast<f32>(i) + u) * 2.0f / static_cast<f32>(std::max(n, 1u));
    const f32 r = std::sqrt(std::max(1.0f - y * y, 0.0f));
    const f32 phi = static_cast<f32>(i) * golden_angle + v * two_pi;
    return {std::cos(phi) * r, y, std::sin(phi) * r};
}

math::Vec2 stratified_offset(u64 frame) noexcept {
    // Bruchteile in f64, damit große Nummern der Bilder nicht an Genauigkeit verlieren.
    const auto f = static_cast<f64>(frame % 1000003u);
    const f64 u = f * 0.6180339887498949;
    const f64 v = f * 0.7548776662466927;
    return {static_cast<f32>(u - std::floor(u)), static_cast<f32>(v - std::floor(v))};
}

} // namespace ngine::render
