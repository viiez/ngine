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

// Läufe einer Szene (R7.2): laden, aufwärmen, messen. Jeder Frame:
//
//   1. Pose aus dem Flug zur Zeit des Frames (Ablauf und Zeitgeber, benchmark.schedule)
//   2. Terrain nachladen; mit fester Zeitbasis warten, bis es zur Kamera passt
//      (Run::terrain_wait_ms). Die GPU zeichnet derweil an den Frames im Flug weiter. Bei einem
//      Stresstest danach seine Last (benchmark.workload)
//   3. Frame im Flug: Render-Graph in ein Ziel in der Auflösung der Vorgabe, mit Fenster danach
//      verkleinert in den Backbuffer
//   4. CPU je Abschnitt, Speicher der GPU
//   5. Bildzeit aus den Zeitstempeln der GPU: vom Ende des vorigen Frames bis zum Ende dieses,
//      ohne den Leerlauf durch das Warten aus 2 (frame_time() in benchmark.record)
//
// Die Zeiten der GPU kommen frames_in_flight() Frames später (GpuProfiler); nach dem letzten Lauf
// zeichnet der Runner so viele Frames nach, bis alle da sind.
//
// Ein Stresstest (SceneDesc::stress) misst je Stufe Rules::runs Läufe hintereinander, jeder
// StressDesc::seconds lang; split_stages() teilt das Ergebnis auf. Aufgewärmt wird mit der
// höchsten Stufe: Eine leere Szene brächte den Takt der GPU nicht in die Nähe der Messung.
export module benchmark.runner;

import ngine.asset;
import ngine.core;
import ngine.platform;
import ngine.profile;
import ngine.render;
import ngine.rhi;
import benchmark.display;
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

namespace {

using Clock = std::chrono::steady_clock;

f64 ms_since(Clock::time_point start, Clock::time_point end = Clock::now()) {
    return std::chrono::duration<f64, std::milli>(end - start).count();
}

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

// Misst eine Szene oder einen Stresstest nach config. display darf fehlen (ohne Fenster). Fehler
// beim Laden oder Abbruch durch den Nutzer kommen als Meldung zurück.
export [[nodiscard]] std::expected<SceneResult, std::string>
run_scene(rhi::Device& device, Display* display, std::string_view name, const SceneDesc& desc,
          const RunConfig& config) {
    verify(config.time_base != nullptr, "run_scene: timer is missing");
    const TimeBase& time_base = *config.time_base;
    const bool reproducible = time_base.reproducible();
    const StressDesc* const stress = desc.stress ? &*desc.stress : nullptr;
    const bool detail = config.detail || stress != nullptr;
    if (device.capabilities().timestamp_period <= 0.0f) {
        return std::unexpected("The GPU has no timestamps; without them there are no frame times");
    }

    // --- Laden: Welt, Renderer, Terrain mit Eingriffen, Texturen bis zum ersten Bild ----------
    const auto load_start = Clock::now();
    auto created = SceneWorld::create(desc);
    if (!created) {
        return std::unexpected(created.error());
    }
    SceneWorld& scene = **created;
    const GroundHeight ground = [&scene](f64 x, f64 z) { return scene.ground(x, z); };
    const CameraPath path = resolve_path(desc, ground);
    constexpr rhi::Format color_format = rhi::Format::RGBA8Srgb;
    if (auto gpu =
            scene.create_gpu(device, color_format, config.database, config.cache, config.settings);
        !gpu) {
        return std::unexpected(gpu.error());
    }
    // Feste Zeit je Bild: Belichtung und Verläufe passen sich in jedem Lauf gleich an. Der
    // Schritt ist, was der Zeitgeber unabhängig von der Dauer des Frames liefert.
    const f64 fixed_step = reproducible ? time_base.advance(0.0) : 0.0;
    scene.renderer().frame_time =
        reproducible ? std::optional<f32>{static_cast<f32>(fixed_step)} : std::nullopt;
    auto target = device.create_texture({.extent = config.extent,
                                         .format = color_format,
                                         .usage = rhi::TextureUsage::RenderTarget |
                                                  rhi::TextureUsage::Sampled |
                                                  rhi::TextureUsage::TransferSrc});
    if (!target) {
        return std::unexpected(target.error());
    }
    scene.set_camera(path.at(0.0));
    static_cast<void>(scene.update_terrain(true));
    scene.apply_edits(resolve_edits(desc, ground));
    std::unique_ptr<Workload> workload;
    if (stress != nullptr) {
        auto made = make_workload(scene, *stress, path, config.database, config.cache);
        if (!made) {
            return std::unexpected(made.error());
        }
        workload = *std::move(made);
        const std::vector<f64>& stages = stress->stages;
        workload->begin_run(config.rules.warmup_seconds > 0.0 ? stages.back() : stages.front());
    }
    static_cast<void>(scene.update_terrain(true));
    render::TexturePool pool{device};
    render::GpuProfiler profiler{device};

    // Zeichnet die Szene zur Zeit time in das Ziel und, mit Fenster, verkleinert mit status in
    // den Backbuffer; gibt den Frame ab.
    std::string status;
    const auto render_frame = [&](const rhi::Frame& frame, f64 time, f32 dt) {
        render::RenderGraph graph;
        const auto image = graph.import_texture("Image", **target, rhi::ResourceState::Undefined,
                                                rhi::ResourceState::TransferSrc);
        scene.add_passes(graph, image, time);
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
    status = std::format("{}\nLoading", desc.title.empty() ? name : desc.title);
    for (bool drawn = false; !drawn;) {
        if (display != nullptr && !display->poll(device)) {
            return std::unexpected("aborted");
        }
        if (auto frame = begin_frame()) {
            render_frame(*frame, 0.0, 0.0f);
            drawn = true;
        }
    }
    scene.wait_for_assets();
    device.wait_idle();
    SceneResult result{.scene = std::string{name}, .runs = {}, .load_ms = ms_since(load_start)};
    log::info("Benchmark: {} loaded in {:.0f} ms", name, result.load_ms);

    // --- Aufwärmen und Läufe -------------------------------------------------------------------
    const u32 stage_count = stress != nullptr ? static_cast<u32>(stress->stages.size()) : 1u;
    const u32 run_count = stage_count * config.rules.runs;
    const f64 duration = stress != nullptr ? stress->seconds : path.duration();
    RunSchedule schedule{time_base,
                         {.duration = duration,
                          .warmup_seconds = config.rules.warmup_seconds,
                          .runs = run_count,
                          .settle_frames = config.settle_frames}};
    // Mit fester Zeitbasis ist die Zahl der Frames bekannt, in Echtzeit bis 1 000 je Sekunde.
    const usize expected_frames = reproducible ? fixed_frame_count(duration, fixed_step)
                                               : static_cast<usize>(duration * 1000.0);
    std::vector<RunRecorder> recorders;
    recorders.reserve(run_count);
    for (u32 run = 0; run < run_count; ++run) {
        recorders.emplace_back(expected_frames, detail);
    }
    profile::set_sections_enabled(detail);
    std::vector<profile::SectionTime> sections(profile::max_sections);
    GpuResults gpu_results{device.frames_in_flight(), recorders};
    f64 last_total_ms = 0.0;
    // Zeit, in der kein Frame begann, weil das Fenster fehlte.
    f64 pause_ms = 0.0;
    u32 last_run = 0;
    // Lauf, für den die Last des Stresstests steht, und die Zeit der Szene im letzten Frame.
    std::optional<u32> begun_run;
    f64 last_time = 0.0;

    auto start = Clock::now();
    while (!schedule.done() || gpu_results.pending() > 0) {
        if (display != nullptr && !display->poll(device)) {
            profile::set_sections_enabled(false);
            device.wait_idle();
            return std::unexpected("aborted");
        }
        // Nach dem letzten Lauf steht die Kamera am Ende, bis alle GPU-Zeiten da sind.
        const FrameTicket ticket = schedule.current();
        const f64 time = schedule.done() ? duration : ticket.time;
        const CameraPose pose = path.at(workload ? workload->path_time(time) : time);
        scene.set_camera(pose);
        if (stress != nullptr && ticket.phase == Phase::Settle && begun_run != ticket.run) {
            const f64 load = stress->stages[ticket.run / config.rules.runs];
            log::info("Benchmark: {} with {} {}", name, load_text(load), load_unit(stress->kind));
            workload->begin_run(load);
            static_cast<void>(scene.update_terrain(true));
            begun_run = ticket.run;
            last_time = time;
            start = Clock::now();
        }
        static_cast<void>(scene.update_terrain(false));
        f64 wait_ms = 0.0;
        if (reproducible && !scene.terrain_ready()) {
            // Das Warten steht nicht in der CPU-Zeit der Abschnitte.
            profile::set_sections_enabled(false);
            const auto wait_start = Clock::now();
            static_cast<void>(scene.update_terrain(true));
            wait_ms = ms_since(wait_start);
            profile::set_sections_enabled(detail);
        }
        const f64 terrain_lag_m = scene.terrain_lag();
        if (workload) {
            // Im Kreis (Aufwärmen) springt die Zeit zurück; die Last bleibt dann einen Frame
            // stehen.
            workload->update(std::max(time - std::exchange(last_time, time), 0.0));
        }

        const f64 shown_ms = gpu_results.frame_ms();
        status = std::format("{}\n"
                             "{}\n"
                             "Time {:.1f} of {:.1f} s\n"
                             "Frame {:.2f} ms ({:.0f} fps)\n"
                             "{} × {}, time base {}",
                             desc.title.empty() ? name : desc.title, phase_text(ticket, run_count),
                             time, duration, shown_ms, shown_ms > 0.0 ? 1000.0 / shown_ms : 0.0,
                             config.extent.width, config.extent.height, time_base.name());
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
        gpu_results.submit(frame->index, ticket, wait_ms + std::exchange(pause_ms, 0.0));
        render_frame(*frame, time, static_cast<f32>(last_total_ms / 1000.0));
        const u32 section_count = profile::take_section_times(sections);
        const auto end = Clock::now();
        last_total_ms = ms_since(start, end);
        start = end;
        if (schedule.done()) {
            continue;
        }
        if (ticket.phase == Phase::Measure) {
            RunRecorder& recorder = recorders[ticket.run];
            recorder.add_frame(pose, std::span{sections}.first(section_count));
            recorder.add_wait(wait_ms);
            recorder.add_main_thread(last_total_ms - wait_ms - gpu_wait_ms);
            recorder.note_terrain_lag(terrain_lag_m);
            if (workload) {
                recorder.note_reached(workload->reached(scene.renderer().stats()));
            }
            recorder.note_gpu_memory(device.memory_budget().used_bytes);
            last_run = ticket.run;
        }
        const render::RenderStats& stats = scene.renderer().stats();
        const bool settled =
            stats.terrain_uploads == 0 && stats.blas_pending == 0 && stats.impostor_baking == 0;
        schedule.advance(last_total_ms / 1000.0, settled);
        // Ende eines Laufs: Arbeitsspeicher einmal je Lauf (kostet einen Aufruf des Systems).
        if (ticket.phase == Phase::Measure &&
            (schedule.done() || schedule.current().run != last_run)) {
            recorders[last_run].note_ram(platform::process_memory().resident_bytes);
            log::info("Benchmark: {} run {} done, {} frames", name, last_run + 1,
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

} // namespace benchmark
