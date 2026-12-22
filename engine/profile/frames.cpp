module;

#include <algorithm>
#include <cmath>
#include <numeric>
#include <span>
#include <vector>

module ngine.profile;

import ngine.core;

namespace ngine::profile {

f64 percentile_of_sorted(std::span<const f64> sorted, f64 p) noexcept {
    if (sorted.empty()) {
        return 0.0;
    }
    const f64 clamped = std::clamp(p, 0.0, 1.0);
    const f64 rank = clamped * static_cast<f64>(sorted.size() - 1);
    const auto lower = static_cast<usize>(std::floor(rank));
    const usize upper = std::min(lower + 1, sorted.size() - 1);
    const f64 weight = rank - static_cast<f64>(lower);
    return sorted[lower] + (sorted[upper] - sorted[lower]) * weight;
}

f64 percentile(std::span<const f64> values, f64 p) {
    std::vector<f64> sorted(values.begin(), values.end());
    std::ranges::sort(sorted);
    return percentile_of_sorted(sorted, p);
}

f64 slowest_mean_of_sorted(std::span<const f64> sorted, f64 fraction) noexcept {
    if (sorted.empty()) {
        return 0.0;
    }
    const f64 wanted = std::ceil(static_cast<f64>(sorted.size()) * std::clamp(fraction, 0.0, 1.0));
    const usize count = std::clamp<usize>(static_cast<usize>(wanted), 1, sorted.size());
    const auto slowest = sorted.last(count);
    return std::accumulate(slowest.begin(), slowest.end(), 0.0) / static_cast<f64>(count);
}

FrameTimeSummary summarize_frame_times(std::span<const f64> frame_ms) {
    FrameTimeSummary summary;
    if (frame_ms.empty()) {
        return summary;
    }
    std::vector<f64> sorted(frame_ms.begin(), frame_ms.end());
    std::ranges::sort(sorted);
    const auto fps = [](f64 ms) { return ms > 0.0 ? 1000.0 / ms : 0.0; };
    summary.frames = sorted.size();
    summary.total_ms = std::accumulate(sorted.begin(), sorted.end(), 0.0);
    summary.average_fps = fps(summary.total_ms / static_cast<f64>(sorted.size()));
    summary.low_1_fps = fps(slowest_mean_of_sorted(sorted, 0.01));
    summary.low_01_fps = fps(slowest_mean_of_sorted(sorted, 0.001));
    summary.p50_ms = percentile_of_sorted(sorted, 0.5);
    summary.p95_ms = percentile_of_sorted(sorted, 0.95);
    summary.p99_ms = percentile_of_sorted(sorted, 0.99);
    summary.p999_ms = percentile_of_sorted(sorted, 0.999);
    summary.max_ms = sorted.back();
    return summary;
}

std::vector<u32> slowest_frames(std::span<const f64> frame_ms, u32 count) {
    std::vector<u32> indices(frame_ms.size());
    std::iota(indices.begin(), indices.end(), u32{0});
    const usize keep = std::min<usize>(count, indices.size());
    // Stabil, damit bei gleicher Zeit der frühere Frame vorne steht.
    std::ranges::stable_sort(indices, [&](u32 a, u32 b) { return frame_ms[a] > frame_ms[b]; });
    indices.resize(keep);
    return indices;
}

} // namespace ngine::profile
