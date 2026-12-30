module;

#include <algorithm>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Messung eines Laufs (R7.2): je Frame Bildzeit, Pose der Kamera, CPU-Zeit je Abschnitt
// (ngine.profile) und GPU-Zeit je Pass. Der Speicher wird vorab reserviert, damit im Lauf nichts
// allokiert, was die Messung stört; ausgewertet wird erst in finish().
//
// Bildzeit und GPU-Zeiten kommen einige Frames später an (Frames im Flug); set_frame_time() und
// add_gpu() nehmen sie für einen früheren Frame entgegen. Pässe gleichen Namens im selben Frame
// zählen zusammen.
export module benchmark.record;

import ngine.core;
import ngine.profile;
import benchmark.path;
import benchmark.report;

namespace benchmark {

using namespace ngine;

// Zeit eines Passes auf der GPU; die App übersetzt dahin aus render::PassTime, damit diese
// Bibliothek ohne Renderer auskommt.
export struct GpuPass {
    std::string_view name;
    f64 ms = 0.0;
};

// Von wann bis wann die GPU an einem Frame gearbeitet hat, auf ihrer eigenen Uhr in Millisekunden
// (aus render::FrameSpan).
export struct GpuSpan {
    f64 begin_ms = 0.0;
    f64 end_ms = 0.0;
};

// Bildzeit: Abstand vom Ende des vorigen Frames auf der GPU bis zum Ende dieses, ohne die Zeit, in
// der die GPU nur stand, weil der Zeichner excluded_ms lang auf etwas gewartet hat, das nicht zur
// Messung gehört (Terrain bei fester Zeitbasis, Fenster minimiert). Ohne dieses Warten wäre der
// Frame excluded_ms früher bei der GPU gewesen, aber nie vor dem Ende seines Vorgängers; es fällt
// also höchstens der Leerlauf weg, und nie Arbeit der GPU.
//
// Auf der Uhr der CPU geht das nicht: Zieht man das Warten dort ab, zeichnet die GPU während der
// abgezogenen Zeit weiter; wartet man vorher auf die GPU, zählt der Frame doppelt und der nächste
// fast nicht (docs/iterations/R7.2-benchmark.md).
export [[nodiscard]] constexpr f64 frame_time(const GpuSpan& previous, const GpuSpan& current,
                                              f64 excluded_ms) noexcept {
    const f64 idle = std::max(current.begin_ms - previous.end_ms, 0.0);
    return current.end_ms - previous.end_ms - std::min(idle, excluded_ms);
}

export class RunRecorder {
public:
    // expected_frames: so viele Frames werden vorab reserviert (bei fester Zeitbasis genau, in
    // Echtzeit geschätzt). detail: auch CPU je Abschnitt und GPU je Pass aufzeichnen.
    RunRecorder(usize expected_frames, bool detail) : detail_{detail} {
        frame_ms_.reserve(expected_frames);
        main_thread_ms_.reserve(expected_frames);
        allocations_.reserve(expected_frames);
        if (detail_) {
            cpu_rows_.reserve(expected_frames + 1);
            cpu_ms_.reserve(expected_frames * 32);
            section_allocations_.reserve(expected_frames * 32);
            gpu_rows_.reserve(expected_frames);
            gpu_cells_.reserve(expected_frames * 32);
        }
    }

    // Ein Frame: Pose und die CPU-Zeiten aller Abschnitte (Index = SectionId, wie
    // profile::take_section_times() sie liefert), dazu die Anforderungen auf dem Heap in diesem
    // Frame über alle Threads. Seine Bildzeit folgt mit set_frame_time().
    void add_frame(const CameraPose& pose, std::span<const profile::SectionTime> sections,
                   u64 allocations = 0) {
        frame_ms_.push_back(0.0);
        allocations_.push_back(static_cast<f64>(allocations));
        camera_hash_ = hash_pose(camera_hash_, pose);
        if (!detail_) {
            return;
        }
        cpu_rows_.push_back(static_cast<u32>(cpu_ms_.size()));
        for (const profile::SectionTime& section : sections) {
            cpu_ms_.push_back(static_cast<f64>(section.ns) * 1e-6);
            section_allocations_.push_back(static_cast<f64>(section.allocations));
        }
    }

    // Bildzeit des Frames frame (Index in diesem Lauf).
    void set_frame_time(u32 frame, f64 ms) {
        verify(frame < frame_ms_.size(), "RunRecorder: frame time for an unknown frame");
        frame_ms_[frame] = ms;
    }

    // GPU-Zeiten des Frames frame (Index in diesem Lauf). Frames ohne Aufruf bekommen 0.
    void add_gpu(u32 frame, std::span<const GpuPass> passes) {
        if (!detail_ || passes.empty()) {
            return;
        }
        gpu_rows_.push_back({.frame = frame,
                             .begin = static_cast<u32>(gpu_cells_.size()),
                             .count = static_cast<u32>(passes.size())});
        for (usize i = 0; i < passes.size(); ++i) {
            gpu_cells_.push_back({.column = column_of(passes[i].name, i), .ms = passes[i].ms});
        }
    }

    // Zeit, die der Hauptthread an einem Frame gerechnet hat, ohne Warten auf GPU und Terrain.
    void add_main_thread(f64 ms) {
        main_thread_ms_.push_back(ms);
    }
    // Was von der Last eines Stresstests ankam (reached_unit()): höchster Wert des Laufs.
    void note_reached(f64 value) noexcept {
        reached_ = std::max(reached_, value);
    }
    // Rückstand des Terrains hinter der Kamera in Metern (voxel::StreamStats::lag): höchster Wert.
    void note_terrain_lag(f64 meters) noexcept {
        terrain_lag_m_ = std::max(terrain_lag_m_, meters);
    }

    // Wartezeit des Zeichners auf das Terrain vor einem Frame; 0, wenn es bereit war. Wie viel
    // davon aus der Bildzeit fällt, entscheidet frame_time().
    void add_wait(f64 ms) noexcept {
        terrain_wait_ms_ += ms;
        terrain_wait_frames_ += ms > 0.0 ? 1u : 0u;
    }
    // Belegter Grafikspeicher (höchster Wert).
    void note_gpu_memory(u64 bytes) noexcept {
        gpu_memory_bytes_ = std::max(gpu_memory_bytes_, bytes);
    }
    // Arbeitsspeicher des Prozesses (selten messen, platform::process_memory()).
    void note_ram(u64 bytes) noexcept {
        ram_bytes_ = std::max(ram_bytes_, bytes);
    }

    [[nodiscard]] usize frames() const noexcept {
        return frame_ms_.size();
    }
    [[nodiscard]] u64 camera_hash() const noexcept {
        return camera_hash_;
    }

    // Der Lauf für den Bericht. Abschnitte, die im ganzen Lauf keine Zeit hatten, fallen weg.
    [[nodiscard]] Run finish() const {
        Run run;
        run.frame_ms = frame_ms_;
        run.main_thread_ms = main_thread_ms_;
        // Ohne Zähler (Tests) stehen überall Nullen.
        if (std::ranges::any_of(allocations_, [](f64 count) { return count > 0.0; })) {
            run.allocations = allocations_;
        }
        run.reached = reached_;
        run.terrain_lag_m = terrain_lag_m_;
        run.camera_hash = camera_hash_;
        run.terrain_wait_ms = terrain_wait_ms_;
        run.terrain_wait_frames = terrain_wait_frames_;
        run.gpu_memory_bytes = gpu_memory_bytes_;
        run.ram_bytes = ram_bytes_;
        if (detail_) {
            run.cpu = cpu_breakdown(cpu_ms_);
            run.section_allocations = cpu_breakdown(section_allocations_);
            run.gpu = gpu_breakdown();
        }
        return run;
    }

private:
    struct GpuRow {
        u32 frame = 0;
        u32 begin = 0;
        u32 count = 0;
    };
    struct GpuCell {
        u32 column = 0;
        f64 ms = 0.0;
    };

    // Spalte zum Namen; meist kommen die Pässe in derselben Reihenfolge, daher zuerst die Spalte
    // an der Stelle position des letzten Frames.
    u32 column_of(std::string_view name, usize position) {
        if (position < last_columns_.size() && gpu_names_[last_columns_[position]] == name) {
            return last_columns_[position];
        }
        const auto found = std::ranges::find(gpu_names_, name);
        const auto column = static_cast<u32>(found - gpu_names_.begin());
        if (found == gpu_names_.end()) {
            gpu_names_.emplace_back(name);
        }
        if (position >= last_columns_.size()) {
            last_columns_.resize(position + 1);
        }
        last_columns_[position] = column;
        return column;
    }

    // Aufschlüsselung nach Abschnitten; values steht wie cpu_ms_.
    [[nodiscard]] Breakdown cpu_breakdown(const std::vector<f64>& values) const {
        const usize frames = frame_ms_.size();
        // Breite der Zeile eines Frames; spätere Frames kennen mehr Abschnitte.
        const auto width = [&](usize frame) {
            const usize end = frame + 1 < frames ? cpu_rows_[frame + 1] : values.size();
            return end - cpu_rows_[frame];
        };
        usize sections = 0;
        for (usize frame = 0; frame < frames; ++frame) {
            sections = std::max(sections, width(frame));
        }
        std::vector<f64> totals(sections, 0.0);
        for (usize frame = 0; frame < frames; ++frame) {
            for (usize i = 0; i < width(frame); ++i) {
                totals[i] += values[cpu_rows_[frame] + i];
            }
        }
        std::vector<usize> kept;
        Breakdown breakdown;
        for (usize i = 0; i < sections; ++i) {
            if (totals[i] > 0.0) {
                kept.push_back(i);
                breakdown.names.emplace_back(
                    profile::section_name(static_cast<profile::SectionId>(i)));
            }
        }
        if (kept.empty()) {
            return {};
        }
        breakdown.values.assign(frames * kept.size(), 0.0);
        for (usize frame = 0; frame < frames; ++frame) {
            for (usize k = 0; k < kept.size(); ++k) {
                if (kept[k] < width(frame)) {
                    breakdown.values[frame * kept.size() + k] = values[cpu_rows_[frame] + kept[k]];
                }
            }
        }
        return breakdown;
    }

    [[nodiscard]] Breakdown gpu_breakdown() const {
        if (gpu_names_.empty()) {
            return {};
        }
        Breakdown breakdown{.names = gpu_names_, .values = {}};
        const usize columns = gpu_names_.size();
        breakdown.values.assign(frame_ms_.size() * columns, 0.0);
        for (const GpuRow& row : gpu_rows_) {
            if (row.frame >= frame_ms_.size()) {
                continue;
            }
            for (u32 i = 0; i < row.count; ++i) {
                const GpuCell& cell = gpu_cells_[row.begin + i];
                breakdown.values[row.frame * columns + cell.column] += cell.ms;
            }
        }
        return breakdown;
    }

    bool detail_;
    std::vector<f64> frame_ms_;
    std::vector<f64> main_thread_ms_;
    f64 reached_ = 0.0;
    f64 terrain_lag_m_ = 0.0;
    u64 camera_hash_ = pose_hash_seed;
    f64 terrain_wait_ms_ = 0.0;
    u32 terrain_wait_frames_ = 0;
    u64 gpu_memory_bytes_ = 0;
    u64 ram_bytes_ = 0;
    std::vector<f64> allocations_;
    // CPU: Zeilen verschieden breit, Anfang jeder Zeile in cpu_ms_ und section_allocations_.
    std::vector<u32> cpu_rows_;
    std::vector<f64> cpu_ms_;
    std::vector<f64> section_allocations_;
    // GPU: Spalten nach Namen, Zellen je Frame.
    std::vector<std::string> gpu_names_;
    std::vector<u32> last_columns_;
    std::vector<GpuRow> gpu_rows_;
    std::vector<GpuCell> gpu_cells_;
};

} // namespace benchmark
