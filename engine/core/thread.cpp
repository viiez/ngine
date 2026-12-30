module;

#include <atomic>
#include <format>
#include <string_view>

module ngine.core;

namespace ngine {

namespace {

// Eigene Nummern statt std::thread::id: kein <thread> in der Schnittstelle, und eine Nummer wird
// nach dem Ende ihres Threads nicht neu vergeben.
u32 current_thread() noexcept {
    static std::atomic<u32> next{1};
    thread_local const u32 id = next.fetch_add(1, std::memory_order_relaxed);
    return id;
}

// Verschachtelt: Ein Job, der wartet, führt weitere aus.
thread_local u32 running_jobs = 0;

std::atomic<ThreadViolationHandler> violation_handler{nullptr};

} // namespace

ThreadOwner::ThreadOwner() noexcept : thread_{current_thread()} {}

bool ThreadOwner::here() const noexcept {
    return running_jobs == 0 && thread_ == current_thread();
}

void ThreadOwner::take() noexcept {
    thread_ = current_thread();
}

void ThreadOwner::violation(std::string_view what) {
    if (const auto handler = violation_handler.load(std::memory_order_acquire)) {
        handler(what);
        return;
    }
    verify(false, std::format("{} belongs to one thread, but {} uses it", what,
                              running_jobs > 0 ? "a job" : "another thread"));
}

void set_thread_violation_handler(ThreadViolationHandler handler) noexcept {
    violation_handler.store(handler, std::memory_order_release);
}

JobScope::JobScope() noexcept {
    ++running_jobs;
}

JobScope::~JobScope() {
    --running_jobs;
}

} // namespace ngine
