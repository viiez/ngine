module;

#include <algorithm>
#include <atomic>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

export module ngine.jobs:system;

import ngine.core;
import :deque;
import :function;

export namespace ngine::jobs {
class Counter;
} // namespace ngine::jobs

namespace ngine::jobs::detail {

// Ein Job liegt in einem Pool des Threads, der ihn angelegt hat, und kehrt nach der Ausführung
// dorthin zurück. Zwei Cache-Zeilen groß.
struct alignas(64) Job {
    JobFunction function;
    Counter* counter = nullptr;
    Job* next_free = nullptr;
    u32 owner = 0;
    bool background = false;
};
static_assert(sizeof(Job) == 128);

struct Slot;
// Sperren, gemeinsame Warteschlange und Threads. Liegt in system.cpp, damit die Schnittstelle
// weder <thread> noch <mutex> braucht (kleinere Moduldateien, weniger MSVC-Probleme).
struct Shared;

} // namespace ngine::jobs::detail

export namespace ngine::jobs {

// Zählt laufende Jobs. JobSystem::run() erhöht ihn, das Ende eines Jobs verringert ihn;
// JobSystem::wait() wartet, bis er null ist. Muss leben, bis er null ist.
class Counter {
public:
    Counter() = default;
    Counter(const Counter&) = delete;
    Counter& operator=(const Counter&) = delete;

    [[nodiscard]] bool done() const noexcept {
        return value_.load(std::memory_order_acquire) == 0;
    }
    [[nodiscard]] u32 pending() const noexcept {
        return value_.load(std::memory_order_relaxed);
    }

private:
    friend class JobSystem;
    friend class TaskGraph;
    std::atomic<u32> value_{0};
    // Zählt (auch) Hintergrundjobs: Dann muss wait() dort mithelfen.
    std::atomic<bool> background_{false};
};

// Messung R7.4: was der aufrufende Thread seit dem letzten Aufruf in wait() ohne Arbeit verbrachte.
struct WaitStats {
    // Längste Zeit am Stück, bis der letzte fremde Job fertig war.
    f64 longest_idle_ms = 0.0;
    // Längste einzelne Abgabe des Kerns (yield bzw. Schlaf).
    f64 longest_pause_ms = 0.0;
};
[[nodiscard]] WaitStats take_wait_stats() noexcept;

struct JobSystemDesc {
    // Anzahl der Worker-Threads. Ohne Angabe: ein Thread pro Kern, abzüglich des Threads, der
    // das JobSystem erzeugt (er arbeitet beim Warten mit). 0 heißt: alles läuft beim Warten.
    std::optional<u32> worker_count;
    // So viele Worker rechnen höchstens gleichzeitig im Hintergrund. Ohne Angabe die Hälfte,
    // aufgerundet: Bei mehr als einem Worker bleibt immer einer für das Bild.
    std::optional<u32> background_limit;
};

// Verteilt Jobs auf Worker-Threads mit Work-Stealing.
//
// Es gibt zwei Arten Arbeit (ADR 0066): Arbeit am Bild (run(), parallel_for()), auf die jemand im
// selben Bild wartet, und Hintergrund (run_background()) wie Laden und Streaming. Worker nehmen
// Hintergrund erst, wenn sie keine Arbeit am Bild finden, und nur background_limit von ihnen
// zugleich. Was ein Hintergrundjob startet, ist wieder Hintergrund. Ein laufender Job wird nicht
// unterbrochen: Hintergrundjobs sollen höchstens wenige Millisekunden dauern und sich sonst neu
// einreihen. Ohne Worker ist beides gleich.
//
// Jeder Worker und der erzeugende Thread haben eine eigene Deque: Neue Jobs landen vorne in der
// eigenen Deque, untätige Threads stehlen hinten bei anderen. Jobs aus anderen Threads landen in
// einer gemeinsamen Warteschlange. Ohne Arbeit schlafen die Worker.
//
// Alle Funktionen dürfen aus jedem Thread aufgerufen werden, auch aus Jobs heraus. wait()
// blockiert nicht, sondern arbeitet andere Jobs ab. Der Destruktor arbeitet alle offenen Jobs ab.
// Wirft ein Job eine Ausnahme, endet das Programm.
class JobSystem {
public:
    explicit JobSystem(const JobSystemDesc& desc = {});
    ~JobSystem();
    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;

    // Startet function als Job am Bild, in einem Hintergrundjob als Hintergrund. Mit counter lässt
    // sich auf das Ende warten.
    template <typename F>
    void run(F&& function, Counter* counter = nullptr) {
        start(std::forward<F>(function), counter, in_background());
    }

    // Startet function als Hintergrundjob.
    template <typename F>
    void run_background(F&& function, Counter* counter = nullptr) {
        start(std::forward<F>(function), counter, true);
    }

    // Arbeitet Jobs ab, bis counter null ist: Arbeit am Bild und die Hintergrundjobs dieses
    // Zählers, nie fremden Hintergrund. Solange jemand außerhalb des Hintergrunds auf
    // Hintergrundjobs wartet (Laden beim Start, Beenden), dürfen alle Worker dort rechnen.
    void wait(const Counter& counter);

    // Ruft function(begin, end) für Teilbereiche von [0, count) auf, jeder höchstens grain groß,
    // und wartet auf alle. Der Bereich wird rekursiv halbiert, damit sich die Teile beim
    // Stehlen gut verteilen.
    template <typename F>
    void parallel_for(usize count, usize grain, F&& function) {
        Counter counter;
        split(0, count, std::max<usize>(grain, 1), function, counter);
        wait(counter);
    }

    [[nodiscard]] u32 worker_count() const noexcept {
        return worker_count_;
    }
    [[nodiscard]] u32 background_limit() const noexcept {
        return background_limit_;
    }

private:
    template <typename F>
    void start(F&& function, Counter* counter, bool background) {
        detail::Job* job = allocate_job();
        job->function.emplace(std::forward<F>(function));
        job->counter = counter;
        // Ohne Worker nähme niemand Hintergrundjobs, auf die keiner wartet.
        job->background = background && worker_count_ > 0;
        if (counter != nullptr) {
            if (job->background) {
                counter->background_.store(true, std::memory_order_relaxed);
            }
            counter->value_.fetch_add(1, std::memory_order_relaxed);
        }
        submit(job);
    }

    // noexcept: Eine Ausnahme darf parallel_for() nicht verlassen, solange andere Teile noch
    // laufen; sie benutzen counter und function vom Stack des Aufrufers.
    template <typename F>
    void split(usize begin, usize end, usize grain, F& function, Counter& counter) noexcept {
        while (end - begin > grain) {
            const usize middle = begin + (end - begin) / 2;
            run([this, middle, end, grain, &function,
                 &counter] { split(middle, end, grain, function, counter); },
                &counter);
            end = middle;
        }
        if (begin < end) {
            function(begin, end);
        }
    }

    [[nodiscard]] u32 current_slot() const noexcept;
    [[nodiscard]] bool has_deque(u32 slot) const noexcept {
        return slot <= worker_count_;
    }

    [[nodiscard]] detail::Job* allocate_job();
    void free_job(detail::Job* job, u32 slot) noexcept;
    void submit(detail::Job* job);
    void submit_background(detail::Job* job);
    void signal() noexcept;
    void execute(detail::Job* job, u32 slot) noexcept;
    // Schläft, bis ein Zähler null wird oder neue Arbeit kommt.
    void sleep_until_change(const Counter& counter);
    void wake_waiters() noexcept;
    [[nodiscard]] detail::Job* job_while_waiting(const Counter& counter, u32 slot);
    // Arbeit am Bild.
    [[nodiscard]] detail::Job* find_job(u32 slot);

    [[nodiscard]] bool in_background() const noexcept;
    // Der älteste Hintergrundjob, wenn die Obergrenze es zulässt. Belegt einen Platz, bis
    // release_background() ihn freigibt.
    [[nodiscard]] detail::Job* take_background();
    void release_background();
    // Ein Hintergrundjob von counter (nullptr: irgendeiner), an der Obergrenze vorbei.
    [[nodiscard]] detail::Job* take_background_of(const Counter* counter);
    [[nodiscard]] u32 background_places() const noexcept;
    void lift_background_limit() noexcept;

    void finish_all();
    // Was ein Worker als Nächstes tut, und es tun.
    [[nodiscard]] detail::Job* next_job(u32 slot);
    void work_on(detail::Job* job, u32 slot);
    void worker_main(u32 slot);

    u32 worker_count_ = 0;
    // Index external_slot_: alle Threads, die weder Worker sind noch das JobSystem erzeugt haben.
    u32 external_slot_ = 0;
    // 0: erzeugender Thread, 1 bis worker_count_: Worker, external_slot_: alle anderen.
    std::vector<std::unique_ptr<detail::Slot>> slots_;

    std::unique_ptr<detail::Shared> shared_;
    // Größe der gemeinsamen Warteschlange, damit find_job() ohne Sperre nachsehen kann.
    std::atomic<usize> injection_size_{0};

    // Hintergrund: Größe der Schlange und belegte Plätze, geschrieben unter ihrer Sperre, damit
    // Worker ohne Sperre nachsehen können. background_waiters_ zählt Threads in wait(), die die
    // Obergrenze aufheben. Eigene Cache-Zeile, weil sich die Werte mit jedem Job ändern.
    u32 background_limit_ = 1;
    alignas(64) std::atomic<usize> background_queued_{0};
    std::atomic<u32> background_running_{0};
    std::atomic<u32> background_waiters_{0};

    // Aufwecken: Jede neue Arbeit erhöht epoch_; schlafende Worker warten auf eine Änderung. Auf
    // einer eigenen Cache-Zeile: Was darüber steht, liest jeder Thread für jeden Job.
    alignas(64) std::atomic<u32> epoch_{0};
    std::atomic<u32> sleeping_{0};
    std::atomic<bool> stop_{false};
    // Wer in wait() schläft. Eigene Zahl, damit signal() nicht statt eines Workers einen Wartenden
    // weckt, der den Job nicht nehmen darf.
    alignas(64) std::atomic<u32> waiters_{0};
    std::atomic<u32> waiters_epoch_{0};
    bool sleep_in_wait_ = false;

    // Zustand des erzeugenden Threads vor dem Konstruktor, wird im Destruktor wiederhergestellt.
    alignas(64) const JobSystem* previous_system_ = nullptr;
    u32 previous_slot_ = 0;
};

} // namespace ngine::jobs
