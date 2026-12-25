module;

#include <cmath>
#include <string_view>

// Ablauf eines Benchmarks (R7.2): erst Aufwärmen, dann die Läufe nach den Regeln, jeder von t = 0
// bis zum Ende des Flugs. Wie weit die Szene je Frame weiterläuft, entscheidet der Zeitgeber:
//
//   - FixedStep (Vorgabe): 1/60 s je Frame, egal wie lange der Frame gedauert hat. Jeder Lauf
//     zeichnet auf jeder Maschine dieselben Frames (Timedemo).
//   - Realtime: die gemessene Dauer des Frames. Die Szene folgt der Uhr, die Zahl der Frames hängt
//     von der Maschine ab.
//
// Aufwärmen zählt immer Sekunden der Uhr, nicht der Szene: Es soll Takt, Caches und Treiber in
// einen ruhigen Zustand bringen, und das dauert auf jeder Maschine ähnlich lange. Die Szene läuft
// dabei den Flug im Kreis.
//
// Vor jedem Lauf springt die Kamera vom Ende an den Anfang des Flugs. Damit das Hochladen des
// neuen Terrains und der Neubeginn der zeitlichen Filter nicht als längster Frame im Ergebnis
// stehen, steht sie dort erst einige Frames still (Einschwingen, nicht gemessen), und länger,
// solange der Renderer noch hochlädt.
export module benchmark.schedule;

import ngine.core;

namespace benchmark {

using namespace ngine;

// Schnittstelle für den Zeitgeber, damit weitere Arten (etwa aufgezeichnete Bildzeiten abspielen)
// ohne Änderung am Ablauf dazukommen.
export class TimeBase {
public:
    TimeBase() = default;
    TimeBase(const TimeBase&) = delete;
    TimeBase& operator=(const TimeBase&) = delete;
    TimeBase(TimeBase&&) = delete;
    TimeBase& operator=(TimeBase&&) = delete;
    virtual ~TimeBase() = default;

    // Wie weit die Szene nach einem Frame weiterläuft, der frame_seconds gedauert hat.
    [[nodiscard]] virtual f64 advance(f64 frame_seconds) const noexcept = 0;
    // true: Jeder Lauf zeichnet dieselben Frames; die App wartet dann vor jedem Frame auf das
    // Terrain, damit auch der Inhalt gleich ist.
    [[nodiscard]] virtual bool reproducible() const noexcept = 0;
    // Name im Bericht.
    [[nodiscard]] virtual std::string_view name() const noexcept = 0;
};

export class FixedStep final : public TimeBase {
public:
    static constexpr f64 default_step = 1.0 / 60.0;

    explicit FixedStep(f64 step = default_step) : step_{step} {
        verify(step > 0.0, "FixedStep: Schritt muss größer als 0 sein");
    }
    [[nodiscard]] f64 advance(f64 /*frame_seconds*/) const noexcept override {
        return step_;
    }
    [[nodiscard]] bool reproducible() const noexcept override {
        return true;
    }
    [[nodiscard]] std::string_view name() const noexcept override {
        return "fixed";
    }

private:
    f64 step_;
};

export class Realtime final : public TimeBase {
public:
    [[nodiscard]] f64 advance(f64 frame_seconds) const noexcept override {
        return frame_seconds;
    }
    [[nodiscard]] bool reproducible() const noexcept override {
        return false;
    }
    [[nodiscard]] std::string_view name() const noexcept override {
        return "realtime";
    }
};

export enum class Phase : u8 { Warmup, Settle, Measure, Done };

// Was der nächste Frame zeichnet.
export struct FrameTicket {
    Phase phase = Phase::Warmup;
    // Lauf und Frame darin, ab 0; beim Aufwärmen und Einschwingen zählt frame deren Frames.
    u32 run = 0;
    u32 frame = 0;
    // Zeit auf dem Flug in Sekunden.
    f64 time = 0.0;
};

export struct ScheduleDesc {
    // Dauer des Flugs in Sekunden (größer als 0).
    f64 duration = 60.0;
    f64 warmup_seconds = 10.0;
    u32 runs = 3;
    // Frames am Anfang des Flugs vor jedem Lauf, die nicht zählen.
    u32 settle_frames = 30;
};

// Höchstens das Zehnfache von settle_frames wartet ein Lauf, bis der Renderer fertig ist: Was
// jeden Frame neu entsteht (BLAS vieler verformter Figuren), wird es nie.
export inline constexpr u32 settle_limit = 10;

// Gang durch alle Frames eines Benchmarks:
//
//   for (RunSchedule schedule{time_base, desc}; !schedule.done(); schedule.advance(seconds)) {
//       const FrameTicket& frame = schedule.current();
//       ...
//   }
export class RunSchedule {
public:
    // Läufe enden, sobald die Zeit das Ende um mehr als diese Toleranz überschreitet; so zählt
    // ein Frame genau auf dem Ende trotz Rundung beim Aufsummieren mit.
    static constexpr f64 end_tolerance = 1e-6;

    // time_base muss länger leben als der Ablauf.
    RunSchedule(const TimeBase& time_base, const ScheduleDesc& desc)
        : time_base_{&time_base}, desc_{desc} {
        verify(desc.duration > 0.0 && std::isfinite(desc.duration),
               "RunSchedule: Dauer muss größer als 0 sein");
        verify(desc.warmup_seconds >= 0.0, "RunSchedule: Aufwärmen darf nicht negativ sein");
        verify(desc.runs > 0, "RunSchedule: mindestens ein Lauf");
        current_ = desc.warmup_seconds > 0.0 ? FrameTicket{} : begin_run(0);
    }

    [[nodiscard]] const FrameTicket& current() const noexcept {
        return current_;
    }
    [[nodiscard]] bool done() const noexcept {
        return current_.phase == Phase::Done;
    }
    [[nodiscard]] const TimeBase& time_base() const noexcept {
        return *time_base_;
    }

    // Nach einem Frame, der frame_seconds gedauert hat (Uhr, einschließlich Warten). settled:
    // Der Renderer hat alles hochgeladen; bis dahin dauert das Einschwingen an (settle_limit).
    void advance(f64 frame_seconds, bool settled = true) noexcept {
        switch (current_.phase) {
        case Phase::Warmup:
            warmup_elapsed_ += frame_seconds;
            if (warmup_elapsed_ >= desc_.warmup_seconds) {
                current_ = begin_run(0);
                return;
            }
            ++current_.frame;
            current_.time =
                std::fmod(current_.time + time_base_->advance(frame_seconds), desc_.duration);
            return;
        case Phase::Settle:
            ++current_.frame;
            if (current_.frame >= desc_.settle_frames * (settled ? 1u : settle_limit)) {
                current_ = {.phase = Phase::Measure, .run = current_.run};
            }
            return;
        case Phase::Measure:
            current_.time += time_base_->advance(frame_seconds);
            ++current_.frame;
            if (current_.time > desc_.duration + end_tolerance) {
                const u32 next_run = current_.run + 1;
                current_ = next_run < desc_.runs
                               ? begin_run(next_run)
                               : FrameTicket{.phase = Phase::Done, .run = next_run};
            }
            return;
        case Phase::Done: return;
        }
    }

private:
    [[nodiscard]] FrameTicket begin_run(u32 run) const noexcept {
        return {.phase = desc_.settle_frames > 0 ? Phase::Settle : Phase::Measure, .run = run};
    }

    const TimeBase* time_base_;
    ScheduleDesc desc_;
    FrameTicket current_;
    f64 warmup_elapsed_ = 0.0;
};

// Frames je Lauf bei festem Schritt: von 0 bis duration einschließlich.
export [[nodiscard]] u32 fixed_frame_count(f64 duration, f64 step = FixedStep::default_step) {
    verify(duration > 0.0 && step > 0.0, "fixed_frame_count: Dauer und Schritt größer als 0");
    return static_cast<u32>(std::floor(duration / step + RunSchedule::end_tolerance / step)) + 1;
}

} // namespace benchmark
