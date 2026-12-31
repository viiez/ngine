module;

#include <algorithm>
#include <chrono>
#include <expected>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <intrin.h>
#else
#include <ctime>
#endif

// Läufe mit GPU (R7.2): aufwärmen und messen, was ein Subject rechnet und zeichnet. Das ist eine
// Szene mit Kameraflug (run_scene()) oder ein Spiel als Host (benchmark.host_run). Jeder Frame:
//
//   1. Subject::update() zur Zeit des Frames (Ablauf und Zeitgeber, benchmark.schedule). Bei einer
//      Szene die Pose aus dem Flug, dann Terrain nachladen; mit fester Zeitbasis warten, bis es zur
//      Kamera passt (Run::terrain_wait_ms), bei einem Stresstest danach seine Last
//      (benchmark.workload)
//   2. Was davon nicht zum Frame gehört, wie dieses Warten, zählt nicht. Die GPU zeichnet
//      derweil an den Frames im Flug weiter
//   3. Frame im Flug: Render-Graph in ein Ziel in der Auflösung der Vorgabe, mit Fenster danach
//      verkleinert in den Backbuffer
//   4. CPU je Abschnitt, Speicher der GPU
//   5. Bildzeit aus den Zeitstempeln der GPU: vom Ende des vorigen Frames bis zum Ende dieses,
//      ohne den Leerlauf aus 2 (frame_time() in benchmark.record)
//
// Die Zeiten der GPU kommen frames_in_flight() Frames später (GpuProfiler); nach dem letzten Lauf
// zeichnet der Runner so viele Frames nach, bis alle da sind.
//
// Ein Stresstest (SubjectDesc::stress) misst je Stufe Rules::runs Läufe hintereinander, jeder
// StressDesc::seconds lang; split_stages() teilt das Ergebnis auf. Aufgewärmt wird mit der
// höchsten Stufe: Eine leere Szene brächte den Takt der GPU nicht in die Nähe der Messung.
export module benchmark.runner;

import ngine.asset;
import ngine.core;
import ngine.jobs;
import ngine.platform;
import ngine.profile;
import ngine.render;
import ngine.rhi;
import benchmark.display;
import benchmark.heap;
import benchmark.path;
import benchmark.record;
import benchmark.report;
import benchmark.rules;
import benchmark.scene;
import benchmark.scene_world;
import benchmark.schedule;
import benchmark.stress;
import benchmark.workload;

namespace benchmark {

using namespace ngine;

// Was für alle Szenen eines Aufrufs gleich ist.
export struct RunConfig {
    rhi::Extent2D extent{1920, 1080};
    render::RenderSettings settings;
    Rules rules;
    const TimeBase* time_base = nullptr;
    // Zeiten je Abschnitt und Pass aufzeichnen (--detail; Stresstests immer).
    bool detail = false;
    // Frames vor jedem Lauf (ScheduleDesc::settle_frames).
    u32 settle_frames = ScheduleDesc{}.settle_frames;
    const asset::AssetDatabase* database = nullptr;
    // Gekochte Assets, wie im fertigen Spiel; ohne kommt alles aus den Quellen.
    const asset::AssetCache* cache = nullptr;
};

export using Clock = std::chrono::steady_clock;

// Messung R7.4: Wie lange lief der Hauptthread in einem Abschnitt wirklich auf einem Kern?
struct CoreTime {
    f64 wall_ms = 0.0;
    f64 core_ms = 0.0;
};

class CoreClock {
public:
    CoreClock() : wall_{Clock::now()}, cycles_{cycles()}, tsc_{tsc()} {}

    [[nodiscard]] CoreTime elapsed() const {
        const f64 wall = std::chrono::duration<f64, std::milli>(Clock::now() - wall_).count();
        const u64 ran = cycles() - cycles_;
        const u64 passed = tsc() - tsc_;
        return {wall, passed > 0 ? wall * static_cast<f64>(ran) / static_cast<f64>(passed) : wall};
    }

private:
#if defined(_WIN32)
    static u64 cycles() {
        ULONG64 value = 0;
        QueryThreadCycleTime(GetCurrentThread(), &value);
        return value;
    }
    static u64 tsc() {
        return __rdtsc();
    }
#else
    static u64 cycles() {
        timespec value{};
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &value);
        return static_cast<u64>(value.tv_sec) * 1'000'000'000u + static_cast<u64>(value.tv_nsec);
    }
    static u64 tsc() {
        timespec value{};
        clock_gettime(CLOCK_MONOTONIC, &value);
        return static_cast<u64>(value.tv_sec) * 1'000'000'000u + static_cast<u64>(value.tv_nsec);
    }
#endif

    Clock::time_point wall_;
    u64 cycles_ = 0;
    u64 tsc_ = 0;
};

export [[nodiscard]] f64 ms_since(Clock::time_point start, Clock::time_point end = Clock::now()) {
    return std::chrono::duration<f64, std::milli>(end - start).count();
}

// Was ein Lauf misst.
export class Subject {
public:
    Subject() = default;
    Subject(const Subject&) = delete;
    Subject& operator=(const Subject&) = delete;
    Subject(Subject&&) = delete;
    Subject& operator=(Subject&&) = delete;
    virtual ~Subject() = default;

    struct Update {
        CameraPose pose;
        // Zeit in update(), die nicht zum Frame gehört (outside_frame()): Warten aufs Terrain mit
        // fester Zeitbasis, die Bots neben einem Host.
        f64 excluded_ms = 0.0;
        // Rückstand des Terrains hinter der Kamera in Metern.
        f64 terrain_lag_m = 0.0;
    };

    // Nach dem ersten Bild: wartet auf alles, was es angefragt hat.
    virtual void finish_loading() = 0;
    // Stellt die Last einer Stufe her und geht an den Anfang eines Laufs; nicht gemessen. Nur bei
    // einem Stresstest.
    [[nodiscard]] virtual std::expected<void, std::string> begin_run(f64 load) = 0;
    // Rechnet den Frame zur Zeit time des Laufs in Sekunden.
    [[nodiscard]] virtual std::expected<Update, std::string> update(f64 time) = 0;
    virtual void add_passes(render::RenderGraph& graph, render::TextureHandle target, f64 time) = 0;
    [[nodiscard]] virtual render::Renderer& renderer() = 0;
    // Was von der Last im letzten Frame ankam (reached_unit()).
    [[nodiscard]] virtual f64 reached() = 0;
};

// Führt work aus, ohne dass es in den Zeiten der Abschnitte steht; liefert die Dauer in
// Millisekunden für Subject::Update::excluded_ms.
export template <typename F>
[[nodiscard]] f64 outside_frame(F&& work) {
    const bool sections = profile::sections_enabled();
    profile::set_sections_enabled(false);
    const auto start = Clock::now();
    std::forward<F>(work)();
    const f64 ms = ms_since(start);
    profile::set_sections_enabled(sections);
    return ms;
}

// Format des Bilds, in das ein Subject zeichnet.
export inline constexpr rhi::Format subject_format = rhi::Format::RGBA8Srgb;

// Was run_subject() außer dem Subject braucht.
export struct SubjectDesc {
    std::string_view name;
    std::string_view title;
    // Gemessene Zeit je Lauf in Sekunden.
    f64 duration = 0.0;
    // Stufen eines Stresstests, sonst nullptr.
    const StressDesc* stress = nullptr;
    // Beginn des Ladens, für SceneResult::load_ms.
    Clock::time_point load_start;
};

namespace {

std::string phase_text(const FrameTicket& ticket, u32 runs) {
    switch (ticket.phase) {
    case Phase::Warmup: return "Warmup";
    case Phase::Settle: return std::format("Settling before run {} of {}", ticket.run + 1, runs);
    case Phase::Measure: return std::format("Run {} of {}", ticket.run + 1, runs);
    case Phase::Done: return "done";
    }
    return {};
}

// Ordnet die Zeiten der GPU, die erst mit dem nächsten Frame auf demselben Platz ankommen, dem
// Frame zu, der sie verursacht hat.
class GpuResults {
public:
    GpuResults(u32 frames_in_flight, std::vector<RunRecorder>& recorders)
        : in_flight_(frames_in_flight), recorders_{&recorders} {}

    // Nach GpuProfiler::begin_frame(): Der Frame, der zuletzt auf slot lief, ist fertig.
    void collect(u32 slot, const render::GpuProfiler& profiler) {
        const std::optional<InFlight> finished = std::exchange(in_flight_[slot], std::nullopt);
        if (!finished) {
            return;
        }
        const std::optional<render::FrameSpan>& span = profiler.frame_span();
        if (span) {
            const GpuSpan current{.begin_ms = span->begin_ms, .end_ms = span->end_ms};
            frame_ms_ = last_ ? frame_time(*last_, current, finished->excluded_ms) : 0.0;
            last_ = current;
        }
        const FrameTicket& ticket = finished->ticket;
        if (ticket.phase != Phase::Measure) {
            return;
        }
        --pending_;
        complete_ = complete_ && span.has_value();
        passes_.clear();
        for (const render::PassTime& pass : profiler.pass_times()) {
            if (pass.depth == 0) {
                passes_.push_back({.name = pass.name, .ms = pass.milliseconds});
            }
        }
        RunRecorder& recorder = (*recorders_)[ticket.run];
        recorder.set_frame_time(ticket.frame, frame_ms_);
        recorder.add_gpu(ticket.frame, passes_);
    }
    // Ein Frame geht auf slot an die GPU, vor dem der Zeichner excluded_ms lang gewartet hat.
    void submit(u32 slot, const FrameTicket& ticket, f64 excluded_ms) {
        in_flight_[slot] = InFlight{.ticket = ticket, .excluded_ms = excluded_ms};
        pending_ += ticket.phase == Phase::Measure ? 1u : 0u;
    }

    // Gemessene Frames, deren Zeiten noch fehlen.
    [[nodiscard]] usize pending() const noexcept {
        return pending_;
    }
    // Ob jeder gemessene Frame bisher Zeitstempel hatte.
    [[nodiscard]] bool complete() const noexcept {
        return complete_;
    }
    // Letzte bekannte Bildzeit, einige Frames alt (für die Anzeige).
    [[nodiscard]] f64 frame_ms() const noexcept {
        return frame_ms_;
    }

private:
    struct InFlight {
        FrameTicket ticket;
        f64 excluded_ms = 0.0;
    };

    std::vector<std::optional<InFlight>> in_flight_;
    std::vector<RunRecorder>* recorders_;
    std::vector<GpuPass> passes_;
    std::optional<GpuSpan> last_;
    usize pending_ = 0;
    f64 frame_ms_ = 0.0;
    bool complete_ = true;
};

} // namespace

// Misst subject nach config. display darf fehlen (ohne Fenster). Abbruch durch den Nutzer und
// Fehler kommen als Meldung zurück.
export [[nodiscard]] std::expected<SceneResult, std::string>
run_subject(rhi::Device& device, Display* display, Subject& subject, const SubjectDesc& desc,
            const RunConfig& config) {
    verify(config.time_base != nullptr, "run_subject: timer is missing");
    const TimeBase& time_base = *config.time_base;
    const bool reproducible = time_base.reproducible();
    const StressDesc* const stress = desc.stress;
    const bool detail = config.detail || stress != nullptr;
    const std::string_view title = desc.title.empty() ? desc.name : desc.title;
    if (device.capabilities().timestamp_period <= 0.0f) {
        return std::unexpected("The GPU has no timestamps; without them there are no frame times");
    }

    // --- Laden bis zum ersten Bild mit allen Texturen ---

    // Feste Zeit je Bild: Belichtung und Verläufe passen sich in jedem Lauf gleich an. Der Schritt
    // ist, was der Zeitgeber unabhängig von der Dauer des Frames liefert.
    const f64 fixed_step = reproducible ? time_base.advance(0.0) : 0.0;
    subject.renderer().frame_time =
        reproducible ? std::optional<f32>{static_cast<f32>(fixed_step)} : std::nullopt;
    auto target = device.create_texture({.extent = config.extent,
                                         .format = subject_format,
                                         .usage = rhi::TextureUsage::RenderTarget |
                                                  rhi::TextureUsage::Sampled |
                                                  rhi::TextureUsage::TransferSrc});
    if (!target) {
        return std::unexpected(target.error());
    }
    if (stress != nullptr) {
        // Aufgewärmt wird mit der höchsten Stufe.
        const std::vector<f64>& stages = stress->stages;
        if (auto begun = subject.begin_run(config.rules.warmup_seconds > 0.0 ? stages.back()
                                                                             : stages.front());
            !begun) {
            return std::unexpected(begun.error());
        }
    }
    render::TexturePool pool{device};
    render::GpuProfiler profiler{device};

    // Zeichnet das Bild zur Zeit time in das Ziel und, mit Fenster, verkleinert mit status in
    // den Backbuffer; gibt den Frame ab.
    std::string status;
    const auto render_frame = [&](const rhi::Frame& frame, f64 time, f32 dt) {
        render::RenderGraph graph;
        const auto image = graph.import_texture("Image", **target, rhi::ResourceState::Undefined,
                                                rhi::ResourceState::TransferSrc);
        subject.add_passes(graph, image, time);
        if (display != nullptr && frame.backbuffer != nullptr) {
            const auto backbuffer =
                graph.import_texture("Backbuffer", *frame.backbuffer, rhi::ResourceState::Undefined,
                                     rhi::ResourceState::Present);
            display->add_passes(graph, image, **target, backbuffer, status, dt);
        }
        graph.execute(frame.commands, pool, &profiler);
        pool.end_frame();
        device.end_frame();
    };
    // Erstes Bild fragt die Texturen an; danach mit ihnen weiter. Minimiert oder Swapchain im
    // Umbau: nicht im Leerlauf kreiseln.
    const auto begin_frame = [&]() -> std::optional<rhi::Frame> {
        auto frame = device.begin_frame();
        if (!frame) {
            std::this_thread::sleep_for(std::chrono::milliseconds{16});
            return std::nullopt;
        }
        profiler.begin_frame(*frame);
        return frame;
    };
    status = std::format("{}\nLoading", title);
    for (bool drawn = false; !drawn;) {
        if (display != nullptr && !display->poll(device)) {
            return std::unexpected("aborted");
        }
        if (auto frame = begin_frame()) {
            render_frame(*frame, 0.0, 0.0f);
            drawn = true;
        }
    }
    subject.finish_loading();
    device.wait_idle();
    SceneResult result{
        .scene = std::string{desc.name}, .runs = {}, .load_ms = ms_since(desc.load_start)};
    log::info("Benchmark: {} loaded in {:.0f} ms", desc.name, result.load_ms);

    // --- Aufwärmen und Läufe -------------------------------------------------------------------
    const u32 stage_count = stress != nullptr ? static_cast<u32>(stress->stages.size()) : 1u;
    const u32 run_count = stage_count * config.rules.runs;
    RunSchedule schedule{time_base,
                         {.duration = desc.duration,
                          .warmup_seconds = config.rules.warmup_seconds,
                          .runs = run_count,
                          .settle_frames = config.settle_frames}};
    // Mit fester Zeitbasis ist die Zahl der Frames bekannt, in Echtzeit bis 1 000 je Sekunde.
    const usize expected_frames = reproducible ? fixed_frame_count(desc.duration, fixed_step)
                                               : static_cast<usize>(desc.duration * 1000.0);
    std::vector<RunRecorder> recorders;
    recorders.reserve(run_count);
    for (u32 run = 0; run < run_count; ++run) {
        recorders.emplace_back(expected_frames, detail);
    }
    profile::set_sections_enabled(detail);
    u64 allocations = process_allocations();
    std::vector<profile::SectionTime> sections(profile::max_sections);
    GpuResults gpu_results{device.frames_in_flight(), recorders};
    f64 last_total_ms = 0.0;
    // Zeit, in der kein Frame begann, weil das Fenster fehlte.
    f64 pause_ms = 0.0;
    u32 last_run = 0;
    // Lauf, für den die Last des Stresstests steht.
    std::optional<u32> begun_run;
    const auto abort = [&](std::string message) {
        profile::set_sections_enabled(false);
        device.wait_idle();
        return std::unexpected(std::move(message));
    };

    auto start = Clock::now();
    while (!schedule.done() || gpu_results.pending() > 0) {
        if (display != nullptr && !display->poll(device)) {
            return abort("aborted");
        }
        // Nach dem letzten Lauf steht die Zeit am Ende, bis alle GPU-Zeiten da sind.
        const FrameTicket ticket = schedule.current();
        const f64 time = schedule.done() ? desc.duration : ticket.time;
        if (stress != nullptr && ticket.phase == Phase::Settle && begun_run != ticket.run) {
            const f64 load = stress->stages[ticket.run / config.rules.runs];
            log::info("Benchmark: {} with {} {}", desc.name, load_text(load),
                      load_unit(stress->kind));
            if (auto begun = subject.begin_run(load); !begun) {
                return abort(begun.error());
            }
            begun_run = ticket.run;
            start = Clock::now();
        }
        static_cast<void>(jobs::take_wait_stats());
        const CoreClock update_clock;
        const auto updated = subject.update(time);
        const CoreTime update_time = update_clock.elapsed();
        if (!updated) {
            return abort(updated.error());
        }

        const f64 shown_ms = gpu_results.frame_ms();
        status = std::format("{}\n"
                             "{}\n"
                             "Time {:.1f} of {:.1f} s\n"
                             "Frame {:.2f} ms ({:.0f} fps)\n"
                             "{} × {}, time base {}",
                             title, phase_text(ticket, run_count), time, desc.duration, shown_ms,
                             shown_ms > 0.0 ? 1000.0 / shown_ms : 0.0, config.extent.width,
                             config.extent.height, time_base.name());
        // Hier wartet der Hauptthread, bis die GPU einen Platz frei hat.
        const auto gpu_wait_start = Clock::now();
        auto frame = begin_frame();
        const f64 gpu_wait_ms = ms_since(gpu_wait_start);
        if (!frame) {
            // Der Lauf steht, bis das Fenster wieder da ist.
            const auto now = Clock::now();
            pause_ms += ms_since(start, now);
            start = now;
            continue;
        }
        gpu_results.collect(frame->index, profiler);
        gpu_results.submit(frame->index, ticket,
                           updated->excluded_ms + std::exchange(pause_ms, 0.0));
        const CoreClock render_clock;
        render_frame(*frame, time, static_cast<f32>(last_total_ms / 1000.0));
        const CoreTime render_time = render_clock.elapsed();
        const jobs::WaitStats waits = jobs::take_wait_stats();
        const u32 section_count = profile::take_section_times(sections);
        const u64 allocations_before = std::exchange(allocations, process_allocations());
        const auto end = Clock::now();
        last_total_ms = ms_since(start, end);
        start = end;
        if (schedule.done()) {
            continue;
        }
        if (ticket.phase == Phase::Measure) {
            RunRecorder& recorder = recorders[ticket.run];
            recorder.add_frame(updated->pose, std::span{sections}.first(section_count),
                               allocations - allocations_before);
            recorder.add_wait(updated->excluded_ms);
            const f64 main_ms = update_time.wall_ms - updated->excluded_ms + render_time.wall_ms;
            if (main_ms > 8.0) {
                std::string text = std::format(
                    "STALL run {} frame {} main {:.1f} | update {:.1f} on core {:.1f} | render "
                    "{:.1f} on core {:.1f} | excluded {:.1f} | wait idle {:.1f} pause {:.1f} |",
                    ticket.run, recorder.frames(), main_ms, update_time.wall_ms,
                    update_time.core_ms, render_time.wall_ms, render_time.core_ms,
                    updated->excluded_ms, waits.longest_idle_ms, waits.longest_pause_ms);
                for (u32 i = 0; i < section_count; ++i) {
                    if (const f64 ms = static_cast<f64>(sections[i].ns) * 1e-6; ms > 3.0) {
                        text += std::format(
                            " {} {:.1f}", profile::section_name(static_cast<profile::SectionId>(i)),
                            ms);
                    }
                }
                log::info("{}", text);
            }
            recorder.add_main_thread(last_total_ms - updated->excluded_ms - gpu_wait_ms);
            recorder.note_terrain_lag(updated->terrain_lag_m);
            recorder.note_reached(subject.reached());
            recorder.note_gpu_memory(device.memory_budget().used_bytes);
            last_run = ticket.run;
        }
        const render::RenderStats& stats = subject.renderer().stats();
        const bool settled =
            stats.terrain_uploads == 0 && stats.blas_pending == 0 && stats.impostor_baking == 0;
        schedule.advance(last_total_ms / 1000.0, settled);
        // Ende eines Laufs: Arbeitsspeicher einmal je Lauf (kostet einen Aufruf des Systems).
        if (ticket.phase == Phase::Measure &&
            (schedule.done() || schedule.current().run != last_run)) {
            recorders[last_run].note_ram(platform::process_memory().resident_bytes);
            log::info("Benchmark: {} run {} done, {} frames", desc.name, last_run + 1,
                      recorders[last_run].frames());
            start = Clock::now();
        }
    }
    profile::set_sections_enabled(false);
    device.wait_idle();
    if (!gpu_results.complete()) {
        return std::unexpected("GPU timestamps are missing; the frame times are incomplete");
    }
    result.runs.reserve(recorders.size());
    for (const RunRecorder& recorder : recorders) {
        Run run = recorder.finish();
        // In Echtzeit zeichnen Läufe verschiedene Frames; eine Prüfsumme sagte nichts.
        if (!reproducible) {
            run.camera_hash = 0;
        }
        result.runs.push_back(std::move(run));
    }
    return result;
}

namespace {

// Eine Szene mit Kameraflug, bei einem Stresstest mit seiner Last.
class SceneSubject final : public Subject {
public:
    // Lädt Welt, Renderer und Terrain mit den Eingriffen. device und die Assets aus config müssen
    // es überleben.
    [[nodiscard]] static std::expected<std::unique_ptr<SceneSubject>, std::string>
    create(rhi::Device& device, const SceneDesc& desc, const RunConfig& config) {
        auto scene = SceneWorld::create(desc);
        if (!scene) {
            return std::unexpected(scene.error());
        }
        std::unique_ptr<SceneSubject> subject{new SceneSubject{*std::move(scene)}};
        SceneWorld& world = *subject->scene_;
        const GroundHeight ground = [&world](f64 x, f64 z) { return world.ground(x, z); };
        subject->path_ = resolve_path(desc, ground);
        subject->wait_for_terrain_ = config.time_base->reproducible();
        if (auto gpu = world.create_gpu(device, subject_format, config.database, config.cache,
                                        config.settings);
            !gpu) {
            return std::unexpected(gpu.error());
        }
        world.set_camera(subject->path_.at(0.0));
        static_cast<void>(world.update_terrain(true));
        world.apply_edits(resolve_edits(desc, ground));
        if (desc.stress) {
            auto workload =
                make_workload(world, *desc.stress, subject->path_, config.database, config.cache);
            if (!workload) {
                return std::unexpected(workload.error());
            }
            subject->workload_ = *std::move(workload);
        } else {
            static_cast<void>(world.update_terrain(true));
        }
        return subject;
    }

    [[nodiscard]] f64 path_duration() const noexcept {
        return path_.duration();
    }

    void finish_loading() override {
        scene_->wait_for_assets();
    }

    [[nodiscard]] std::expected<void, std::string> begin_run(f64 load) override {
        scene_->set_camera(pose(0.0));
        workload_->begin_run(load);
        static_cast<void>(scene_->update_terrain(true));
        last_time_ = 0.0;
        return {};
    }

    [[nodiscard]] std::expected<Update, std::string> update(f64 time) override {
        Update result{.pose = pose(time)};
        scene_->set_camera(result.pose);
        static_cast<void>(scene_->update_terrain(false));
        if (wait_for_terrain_ && !scene_->terrain_ready()) {
            result.excluded_ms =
                outside_frame([&] { static_cast<void>(scene_->update_terrain(true)); });
        }
        result.terrain_lag_m = scene_->terrain_lag();
        if (workload_) {
            // Im Kreis (Aufwärmen) springt die Zeit zurück; die Last bleibt dann einen Frame
            // stehen.
            workload_->update(std::max(time - std::exchange(last_time_, time), 0.0));
        }
        return result;
    }

    void add_passes(render::RenderGraph& graph, render::TextureHandle target, f64 time) override {
        scene_->add_passes(graph, target, time);
    }
    [[nodiscard]] render::Renderer& renderer() override {
        return scene_->renderer();
    }
    [[nodiscard]] f64 reached() override {
        return workload_ ? workload_->reached(scene_->renderer().stats()) : 0.0;
    }

private:
    explicit SceneSubject(std::unique_ptr<SceneWorld> scene) : scene_{std::move(scene)} {}

    [[nodiscard]] CameraPose pose(f64 time) const {
        return path_.at(workload_ ? workload_->path_time(time) : time);
    }

    std::unique_ptr<SceneWorld> scene_;
    CameraPath path_;
    // Verweist in die Szene und endet deshalb vor ihr.
    std::unique_ptr<Workload> workload_;
    bool wait_for_terrain_ = false;
    // Zeit der Szene im letzten Frame.
    f64 last_time_ = 0.0;
};

} // namespace

// Misst eine Szene oder einen Stresstest nach config. display darf fehlen (ohne Fenster).
export [[nodiscard]] std::expected<SceneResult, std::string>
run_scene(rhi::Device& device, Display* display, std::string_view name, const SceneDesc& desc,
          const RunConfig& config) {
    verify(config.time_base != nullptr, "run_scene: timer is missing");
    const auto load_start = Clock::now();
    const auto subject = SceneSubject::create(device, desc, config);
    if (!subject) {
        return std::unexpected(subject.error());
    }
    return run_subject(
        device, display, **subject,
        {.name = name,
         .title = desc.title,
         .duration = desc.stress ? desc.stress->seconds : (*subject)->path_duration(),
         .stress = desc.stress ? &*desc.stress : nullptr,
         .load_start = load_start},
        config);
}

} // namespace benchmark
