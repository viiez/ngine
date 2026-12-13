module;

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

module ngine.render;

import ngine.core;
import ngine.math;
import ngine.rhi;

namespace ngine::render {

namespace {

bool same(const GpuInstance& a, const GpuInstance& b) {
    return std::memcmp(&a, &b, sizeof(GpuInstance)) == 0;
}

bool same(const RayGeometry& a, const RayGeometry& b) {
    const rhi::BlasTriangles& x = a.triangles;
    const rhi::BlasTriangles& y = b.triangles;
    return a.key == b.key && a.mask == b.mask && a.kind == b.kind &&
           a.every_frame == b.every_frame && a.alpha_test == b.alpha_test &&
           x.vertex_address == y.vertex_address && x.vertex_stride == y.vertex_stride &&
           x.max_vertex == y.max_vertex && x.index_address == y.index_address &&
           x.triangle_count == y.triangle_count && x.opaque == y.opaque;
}

} // namespace

InstanceTable::InstanceTable(u32 slots) {
    set_slots(slots);
}

void InstanceTable::set_slots(u32 slots) {
    pending_.assign(std::max(slots, 1u), Pending{});
}

void InstanceTable::begin_frame() {
    ++frame_;
    changing_ = 0;
}

void InstanceTable::mark(u32 index) {
    ++changing_;
    for (Pending& pending : pending_) {
        if (pending.all) {
            continue;
        }
        if (pending.marked.size() <= index) {
            pending.marked.resize(data_.size(), 0);
        }
        if (pending.marked[index] == 0) {
            pending.marked[index] = 1;
            pending.indices.push_back(index);
        }
    }
}

void InstanceTable::mark_ray(u32 index) {
    if (ray_marked_.size() <= index) {
        ray_marked_.resize(data_.size(), 0);
    }
    if (ray_marked_[index] == 0) {
        ray_marked_[index] = 1;
        ray_changes_.push_back(index);
    }
}

std::vector<u32> InstanceTable::take_ray_changes() {
    std::vector<u32> changes = std::move(ray_changes_);
    ray_changes_.clear();
    for (const u32 index : changes) {
        ray_marked_[index] = 0;
    }
    std::ranges::sort(changes);
    return changes;
}

bool InstanceTable::keep_block(u64 block, u64 version) {
    const auto found = blocks_.find(block);
    if (found == blocks_.end() || found->second.version != version) {
        return false;
    }
    found->second.seen = frame_;
    for (const u32 index : found->second.slots) {
        seen_[index] = frame_;
    }
    return true;
}

void InstanceTable::begin_block(u64 block, u64 version) {
    Block& entry = blocks_[block];
    entry.version = version;
    entry.slots.clear();
    entry.seen = frame_;
    current_block_ = &entry;
}

void InstanceTable::end_block() {
    current_block_ = nullptr;
}

u32 InstanceTable::block_size(u64 block) const {
    const auto found = blocks_.find(block);
    return found == blocks_.end() ? 0u : static_cast<u32>(found->second.slots.size());
}

u32 InstanceTable::set(const InstanceKey& key, const GpuInstance& data,
                       const InstanceLayout& layout, const RayGeometry& ray) {
    if (const auto found = index_.find(key); found != index_.end()) {
        const u32 index = found->second;
        seen_[index] = frame_;
        if (current_block_ != nullptr) {
            current_block_->slots.push_back(index);
        }
        if (!same(rays_[index], ray)) {
            rays_[index] = ray;
            mark_ray(index);
        } else {
            // Der Vorrang darf sich ändern, ohne dass die Geometrie neu zählt.
            rays_[index].priority = ray.priority;
        }
        if (layouts_[index] != layout || data_[index].meshlet_count != data.meshlet_count) {
            ++structure_;
        }
        layouts_[index] = layout;
        if (!same(data_[index], data)) {
            data_[index] = data;
            mark(index);
        }
        return index;
    }
    u32 index = 0;
    if (!free_.empty()) {
        // Kleinsten freien Platz zuerst, damit die Reihenfolge nicht vom Verlauf abhängt.
        const auto smallest = std::ranges::min_element(free_);
        index = *smallest;
        free_.erase(smallest);
    } else {
        index = static_cast<u32>(data_.size());
        data_.emplace_back();
        layouts_.emplace_back();
        rays_.emplace_back();
        keys_.emplace_back();
        live_.push_back(0);
        seen_.push_back(0);
    }
    index_.emplace(key, index);
    keys_[index] = key;
    data_[index] = data;
    layouts_[index] = layout;
    live_[index] = 1;
    seen_[index] = frame_;
    ++structure_;
    mark(index);
    if (current_block_ != nullptr) {
        current_block_->slots.push_back(index);
    }
    rays_[index] = ray;
    if (ray.key != 0) {
        mark_ray(index);
    }
    return index;
}

void InstanceTable::end_frame() {
    for (u32 index = 0; index < data_.size(); ++index) {
        if (live_[index] == 0 || seen_[index] == frame_) {
            continue;
        }
        index_.erase(keys_[index]);
        live_[index] = 0;
        data_[index] = {};
        layouts_[index] = {};
        if (rays_[index].key != 0) {
            mark_ray(index);
        }
        rays_[index] = {};
        free_.push_back(index);
        ++structure_;
        mark(index);
    }
    // Blöcke, die in diesem Frame niemand gesetzt oder behalten hat, fallen weg (ihre Plätze schon
    // oben, weil sie niemand gesehen hat).
    std::erase_if(blocks_, [&](const auto& entry) { return entry.second.seen != frame_; });
    current_block_ = nullptr;
    changed_ = changing_;
}

std::optional<u32> InstanceTable::find(const InstanceKey& key) const {
    const auto found = index_.find(key);
    if (found == index_.end()) {
        return std::nullopt;
    }
    return found->second;
}

InstanceTable::Dirty InstanceTable::take_dirty(u32 slot) {
    if (slot >= pending_.size()) {
        // Ein unbekannter Platz hat noch nichts: Er schreibt alles.
        pending_.resize(slot + 1, Pending{});
    }
    Pending& pending = pending_[slot];
    Dirty dirty;
    dirty.all = pending.all;
    if (!pending.all) {
        dirty.indices = std::move(pending.indices);
        std::ranges::sort(dirty.indices);
    }
    pending.indices.clear();
    pending.marked.assign(data_.size(), 0);
    pending.all = false;
    return dirty;
}

void InstanceTable::invalidate(u32 slot) {
    if (slot >= pending_.size()) {
        pending_.resize(slot + 1, Pending{});
    }
    Pending& pending = pending_[slot];
    pending.all = true;
    pending.indices.clear();
    pending.marked.clear();
}

math::DVec3 next_anchor(std::optional<math::DVec3> current, math::DVec3 camera) {
    if (current) {
        const math::DVec3 d = camera - *current;
        if (std::abs(d.x) <= anchor_range && std::abs(d.y) <= anchor_range &&
            std::abs(d.z) <= anchor_range) {
            return *current;
        }
    }
    const auto snap = [](f64 v) { return std::round(v / anchor_step) * anchor_step; };
    return {snap(camera.x), snap(camera.y), snap(camera.z)};
}

} // namespace ngine::render
