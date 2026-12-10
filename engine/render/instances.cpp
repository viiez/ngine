module;

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <span>
#include <vector>

module ngine.render;

import ngine.core;
import ngine.math;

namespace ngine::render {

namespace {

bool same(const GpuInstance& a, const GpuInstance& b) {
    return std::memcmp(&a, &b, sizeof(GpuInstance)) == 0;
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

u32 InstanceTable::set(const InstanceKey& key, const GpuInstance& data,
                       const InstanceLayout& layout) {
    if (const auto found = index_.find(key); found != index_.end()) {
        const u32 index = found->second;
        seen_[index] = frame_;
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
        free_.push_back(index);
        ++structure_;
        mark(index);
    }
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
