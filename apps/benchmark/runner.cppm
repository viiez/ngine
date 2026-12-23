module;

#include <algorithm>
#include <chrono>
#include <expected>
#include <format>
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
//      (Run::terrain_wait_ms). Die GPU zeichnet derweil an den Frames im Flug weiter.
//   3. Frame im Flug: Render-Graph in ein Ziel in der Auflösung der Vorgabe, mit Fenster danach
//      verkleinert in den Backbuffer
//   4. CPU je Abschnitt, Speicher der GPU
//   5. Bildzeit aus den Zeitstempeln der GPU: vom Ende des vorigen Frames bis zum Ende dieses,
//      ohne den Leerlauf durch das Warten aus 2 (frame_time() in benchmark.record)
//
// Die Zeiten der GPU kommen frames_in_flight() Frames später (GpuProfiler); nach dem letzten Lauf
// zeichnet der Runner so viele Frames nach, bis alle da sind.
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

namespace benchmark {

using namespace ngine;

// Was für alle Szenen eines Aufrufs gleich ist.
export struct RunConfig {
    rhi::Extent2D extent{1920, 1080};
    render::RenderSettings settings;
    Rules rules;
    const TimeBase* time_base = nullptr;
    // Zeiten je Abschnitt und Pass aufzeichnen (--detail).
    bool detail = false;
    const asset::AssetDatabase* database = nullptr;
};

namespace {

using Clock = std::chrono::steady_clock;

f64 ms_since(Clock::time_point start, Clock::time_point end = Clock::now()) {
    return std::chrono::duration<f64, std::milli>(end - start).count();
}

std::string phase_text(const FrameTicket& ticket, u32 runs) {
    switch (ticket.phase) {
    case Phase::Warmup: return "Aufwärmen";
    case Phase::Settle: return std::format("Einschwingen vor Lauf {} von {}", ticket.run + 1, runs);
    case Phase::Measure: return std::format("Lauf {} von {}", ticket.run + 1, runs);
    case Phase::Done: return "fertig";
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

// Misst eine Szene nach config. display darf fehlen (ohne Fenster). Fehler beim Laden oder
// Abbruch durch den Nutzer kommen als Meldung zurück.
export [[nodiscard]] std::expected<SceneResult, std::string>
run_scene(rhi::Device& device, Display* display, std::string_view name, const SceneDesc& desc,
          const RunConfig& config) {
    verify(config.time_base != nullptr, "run_scene: Zeitgeber fehlt");
    const TimeBase& time_base = *config.time_base;
    const bool reproducible = time_base.reproducible();
    if (device.capabilities().timestamp_period <= 0.0f) {
        return std::unexpected("Die GPU hat keine Zeitstempel; ohne sie gibt es keine Bildzeiten");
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
    if (auto gpu = scene.create_gpu(device, color_format, config.database, config.settings); !gpu) {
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
    static_cast<void>(scene.update_terrain(true));
    render::TexturePool pool{device};
    render::GpuProfiler profiler{device};

    // Zeichnet die Szene zur Zeit time in das Ziel und, mit Fenster, verkleinert mit status in
    // den Backbuffer; gibt den Frame ab.
    std::string status;
    const auto render_frame = [&](const rhi::Frame& frame, f64 time, f32 dt) {
        render::RenderGraph graph;
        const auto image = graph.import_texture("Bild", **target, rhi::ResourceState::Undefined,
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
    status = std::format("{}\nLaden", desc.title.empty() ? name : desc.title);
    for (bool drawn = false; !drawn;) {
        if (display != nullptr && !display->poll(device)) {
            return std::unexpected("abgebrochen");
        }
        if (auto frame = begin_frame()) {
            render_frame(*frame, 0.0, 0.0f);
            drawn = true;
        }
    }
    scene.wait_for_assets();
    device.wait_idle();
    SceneResult result{.scene = std::string{name}, .runs = {}, .load_ms = ms_since(load_start)};
    log::info("Benchmark: {} geladen in {:.0f} ms", name, result.load_ms);

    // --- Aufwärmen und Läufe -------------------------------------------------------------------
    RunSchedule schedule{time_base,
                         {.duration = path.duration(),
                          .warmup_seconds = config.rules.warmup_seconds,
                          .runs = config.rules.runs}};
    // Mit fester Zeitbasis ist die Zahl der Frames bekannt, in Echtzeit bis 1 000 je Sekunde.
    const usize expected_frames = reproducible ? fixed_frame_count(path.duration(), fixed_step)
                                               : static_cast<usize>(path.duration() * 1000.0);
    std::vector<RunRecorder> recorders;
    recorders.reserve(config.rules.runs);
    for (u32 run = 0; run < config.rules.runs; ++run) {
        recorders.emplace_back(expected_frames, config.detail);
    }
    profile::set_sections_enabled(config.detail);
    std::vector<profile::SectionTime> sections(profile::max_sections);
    GpuResults gpu_results{device.frames_in_flight(), recorders};
    f64 last_total_ms = 0.0;
    // Zeit, in der kein Frame begann, weil das Fenster fehlte.
    f64 pause_ms = 0.0;
    u32 last_run = 0;

    auto start = Clock::now();
    while (!schedule.done() || gpu_results.pending() > 0) {
        if (display != nullptr && !display->poll(device)) {
            profile::set_sections_enabled(false);
            device.wait_idle();
            return std::unexpected("abgebrochen");
        }
        // Nach dem letzten Lauf steht die Kamera am Ende, bis alle GPU-Zeiten da sind.
        const FrameTicket ticket = schedule.current();
        const f64 time = schedule.done() ? path.duration() : ticket.time;
        const CameraPose pose = path.at(time);
        scene.set_camera(pose);
        static_cast<void>(scene.update_terrain(false));
        f64 wait_ms = 0.0;
        if (reproducible && !scene.terrain_ready()) {
            // Das Warten steht nicht in der CPU-Zeit der Abschnitte.
            profile::set_sections_enabled(false);
            const auto wait_start = Clock::now();
            static_cast<void>(scene.update_terrain(true));
            wait_ms = ms_since(wait_start);
            profile::set_sections_enabled(config.detail);
        }

        const f64 shown_ms = gpu_results.frame_ms();
        status = std::format("{}\n{}\nZeit {:.1f} von {:.1f} s\nBild {:.2f} ms ({:.0f} fps)\n"
                             "{} × {}, Zeitbasis {}",
                             desc.title.empty() ? name : desc.title,
                             phase_text(ticket, config.rules.runs), time, path.duration(), shown_ms,
                             shown_ms > 0.0 ? 1000.0 / shown_ms : 0.0, config.extent.width,
                             config.extent.height, time_base.name());
        auto frame = begin_frame();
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
            recorder.note_gpu_memory(device.memory_budget().used_bytes);
            last_run = ticket.run;
        }
        schedule.advance(last_total_ms / 1000.0);
        // Ende eines Laufs: Arbeitsspeicher einmal je Lauf (kostet einen Aufruf des Systems).
        if (ticket.phase == Phase::Measure &&
            (schedule.done() || schedule.current().run != last_run)) {
            recorders[last_run].note_ram(platform::process_memory().resident_bytes);
            log::info("Benchmark: {} Lauf {} fertig, {} Frames", name, last_run + 1,
                      recorders[last_run].frames());
            start = Clock::now();
        }
    }
    profile::set_sections_enabled(false);
    device.wait_idle();
    if (!gpu_results.complete()) {
        return std::unexpected("Zeitstempel der GPU fehlen; die Bildzeiten sind unvollständig");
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
