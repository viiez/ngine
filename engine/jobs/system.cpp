module;

#include <ngine/profile.hpp>

#include <algorithm>
#include <atomic>
#include <deque>
#include <format>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

module ngine.jobs;

import ngine.core;
import ngine.memory;
import ngine.profile;

namespace ngine::jobs {

namespace detail {

// Arbeitsbereich eines Threads. Eigene Cache-Zeilen, damit Threads sich nicht ausbremsen.
struct alignas(64) Slot {
    WorkStealingDeque<Job*> deque;
    memory::ObjectPool<Job> pool{256, memory::Category::Jobs};
    // Freie Jobs dieses Slots, nur vom eigenen Thread benutzt.
    Job* free_list = nullptr;
    // Jobs, die andere Threads zurückgeben. Lock-freier Stapel; der eigene Thread holt ihn
    // immer komplett ab, deshalb gibt es kein ABA-Problem.
    alignas(64) std::atomic<Job*> returned{nullptr};
};

struct Shared {
    std::mutex injection_mutex;
    std::deque<Job*> injection;
    std::mutex background_mutex;
    std::deque<Job*> background;
    // Schützt das Anlegen von Jobs aus fremden Threads.
    std::mutex external_mutex;
    std::vector<std::thread> workers;
};

} // namespace detail

namespace {

// Welcher Thread zu welchem JobSystem gehört.
thread_local const JobSystem* tls_system = nullptr;
thread_local u32 tls_slot = 0;
// Läuft in diesem Thread gerade ein Hintergrundjob?
thread_local bool tls_background = false;

// Wie oft ein Worker ohne Arbeit weitersucht, bevor er schläft.
constexpr int spin_count = 64;

} // namespace

JobSystem::JobSystem(const JobSystemDesc& desc) {
    const u32 cores = std::max(1u, std::thread::hardware_concurrency());
    worker_count_ = desc.worker_count.value_or(std::max(1u, cores - 1));
    external_slot_ = worker_count_ + 1;
    background_limit_ = std::clamp(desc.background_limit.value_or((worker_count_ + 1) / 2), 1u,
                                   std::max(1u, worker_count_));

    slots_.reserve(external_slot_ + 1);
    for (u32 i = 0; i <= external_slot_; ++i) {
        slots_.push_back(std::make_unique<detail::Slot>());
    }

    previous_system_ = tls_system;
    previous_slot_ = tls_slot;
    tls_system = this;
    tls_slot = 0;

    shared_ = std::make_unique<detail::Shared>();
    shared_->workers.reserve(worker_count_);
    for (u32 i = 1; i <= worker_count_; ++i) {
        shared_->workers.emplace_back([this, i] { worker_main(i); });
    }
    log::debug("Job-System: {} Worker-Threads, {} for background work", worker_count_,
               background_limit_);
}

JobSystem::~JobSystem() {
    // Der erzeugende Thread hilft beim Abarbeiten; ohne Worker erledigt er alles allein.
    finish_all();
    stop_.store(true, std::memory_order_seq_cst);
    epoch_.fetch_add(1, std::memory_order_seq_cst);
    epoch_.notify_all();
    for (std::thread& worker : shared_->workers) {
        worker.join();
    }
    shared_->workers.clear();
    // Was ein Worker noch gestartet hat, als die anderen schon fertig waren.
    finish_all();

    // Alle Jobs zurück in ihre Pools, damit diese nichts als belegt melden.
    for (auto& slot : slots_) {
        detail::Job* job = slot->free_list;
        while (job != nullptr) {
            detail::Job* next = job->next_free;
            slot->pool.destroy(job);
            job = next;
        }
        job = slot->returned.exchange(nullptr, std::memory_order_acquire);
        while (job != nullptr) {
            detail::Job* next = job->next_free;
            slot->pool.destroy(job);
            job = next;
        }
    }

    if (tls_system == this) {
        tls_system = previous_system_;
        tls_slot = previous_slot_;
    }
}

u32 JobSystem::current_slot() const noexcept {
    return tls_system == this ? tls_slot : external_slot_;
}

detail::Job* JobSystem::allocate_job() {
    const u32 index = current_slot();
    detail::Slot& slot = *slots_[index];
    // Fremde Threads teilen sich einen Slot und brauchen deshalb eine Sperre.
    std::unique_lock lock{shared_->external_mutex, std::defer_lock};
    if (index == external_slot_) {
        lock.lock();
    }

    if (slot.free_list == nullptr) {
        slot.free_list = slot.returned.exchange(nullptr, std::memory_order_acquire);
    }
    detail::Job* job = slot.free_list;
    if (job != nullptr) {
        slot.free_list = job->next_free;
    } else {
        job = slot.pool.create();
        job->owner = index;
    }
    return job;
}

void JobSystem::free_job(detail::Job* job, u32 slot) noexcept {
    if (job->owner == slot && slot != external_slot_) {
        job->next_free = slots_[slot]->free_list;
        slots_[slot]->free_list = job;
        return;
    }
    std::atomic<detail::Job*>& returned = slots_[job->owner]->returned;
    detail::Job* head = returned.load(std::memory_order_relaxed);
    do {
        job->next_free = head;
    } while (!returned.compare_exchange_weak(head, job, std::memory_order_release,
                                             std::memory_order_relaxed));
}

bool JobSystem::in_background() const noexcept {
    return tls_system == this && tls_background;
}

u32 JobSystem::background_places() const noexcept {
    return background_waiters_.load(std::memory_order_relaxed) > 0 ? worker_count_
                                                                   : background_limit_;
}

void JobSystem::lift_background_limit() noexcept {
    background_waiters_.fetch_add(1, std::memory_order_seq_cst);
    if (background_queued_.load(std::memory_order_seq_cst) > 0) {
        // Für alle zusätzlichen Plätze zugleich. Ein Job, der gerade erst ankommt, weckt selbst.
        epoch_.fetch_add(1, std::memory_order_seq_cst);
        epoch_.notify_all();
    }
}

detail::Job* JobSystem::take_background() {
    if (background_queued_.load(std::memory_order_acquire) == 0 ||
        background_running_.load(std::memory_order_relaxed) >= background_places()) {
        return nullptr;
    }
    const std::scoped_lock lock{shared_->background_mutex};
    const u32 running = background_running_.load(std::memory_order_relaxed);
    if (shared_->background.empty() || running >= background_places()) {
        return nullptr;
    }
    background_running_.store(running + 1, std::memory_order_relaxed);
    detail::Job* job = shared_->background.front();
    shared_->background.pop_front();
    background_queued_.store(shared_->background.size(), std::memory_order_relaxed);
    return job;
}

void JobSystem::release_background() {
    bool more = false;
    {
        const std::scoped_lock lock{shared_->background_mutex};
        background_running_.store(background_running_.load(std::memory_order_relaxed) - 1,
                                  std::memory_order_relaxed);
        more = !shared_->background.empty();
    }
    if (more) {
        // Dieser Worker sucht zuerst Arbeit am Bild; den Platz darf auch ein anderer nehmen.
        signal();
    }
}

detail::Job* JobSystem::take_background_of(const Counter* counter) {
    if (background_queued_.load(std::memory_order_acquire) == 0) {
        return nullptr;
    }
    const std::scoped_lock lock{shared_->background_mutex};
    std::deque<detail::Job*>& queue = shared_->background;
    const auto it = std::ranges::find_if(queue, [&](const detail::Job* job) {
        return counter == nullptr || job->counter == counter;
    });
    if (it == queue.end()) {
        return nullptr;
    }
    detail::Job* job = *it;
    queue.erase(it);
    background_queued_.store(queue.size(), std::memory_order_relaxed);
    return job;
}

void JobSystem::submit_background(detail::Job* job) {
    bool place = false;
    {
        const std::scoped_lock lock{shared_->background_mutex};
        shared_->background.push_back(job);
        background_queued_.store(shared_->background.size(), std::memory_order_seq_cst);
        place = background_running_.load(std::memory_order_relaxed) < background_places();
    }
    // Ohne freien Platz wecken nur, wer den nächsten freigibt.
    if (place) {
        signal();
    }
}

void JobSystem::submit(detail::Job* job) {
    if (job->background) {
        submit_background(job);
        return;
    }
    const u32 slot = current_slot();
    if (has_deque(slot)) {
        slots_[slot]->deque.push(job);
    } else {
        const std::scoped_lock lock{shared_->injection_mutex};
        shared_->injection.push_back(job);
        injection_size_.fetch_add(1, std::memory_order_release);
    }
    signal();
}

// Weckt einen schlafenden Worker.
void JobSystem::signal() noexcept {
    // Zusammen mit sleeping_ im Worker (beides seq_cst) geht kein Wecksignal verloren.
    epoch_.fetch_add(1, std::memory_order_seq_cst);
    if (sleeping_.load(std::memory_order_seq_cst) > 0) {
        epoch_.notify_one();
    }
}

void JobSystem::execute(detail::Job* job, u32 slot) noexcept {
    // Auch das Zerstören der Funktion zählt zum Job.
    const bool outer = std::exchange(tls_background, job->background);
    {
        NGINE_PROFILE_ZONE("Job");
        const JobScope scope;
        job->function();
    }
    job->function.reset();
    tls_background = outer;
    Counter* counter = job->counter;
    free_job(job, slot);
    // Danach darf der Job den Zähler nicht mehr anfassen: Der Wartende kann ihn sofort zerstören.
    if (counter != nullptr) {
        counter->value_.fetch_sub(1, std::memory_order_release);
    }
}

detail::Job* JobSystem::find_job(u32 slot) {
    if (has_deque(slot)) {
        if (detail::Job* job = slots_[slot]->deque.pop()) {
            return job;
        }
    }
    if (injection_size_.load(std::memory_order_acquire) > 0) {
        const std::scoped_lock lock{shared_->injection_mutex};
        if (!shared_->injection.empty()) {
            detail::Job* job = shared_->injection.front();
            shared_->injection.pop_front();
            injection_size_.fetch_sub(1, std::memory_order_relaxed);
            return job;
        }
    }
    // Reihum bei den anderen stehlen, beginnend beim Nachbarn, damit nicht alle dasselbe Opfer
    // wählen.
    const u32 deques = worker_count_ + 1;
    for (u32 i = 1; i <= deques; ++i) {
        const u32 victim = (slot + i) % deques;
        if (victim == slot) {
            continue;
        }
        if (detail::Job* job = slots_[victim]->deque.steal()) {
            return job;
        }
    }
    return nullptr;
}

void JobSystem::wait(const Counter& counter) {
    const u32 slot = current_slot();
    bool lifted = false;
    int idle = 0;
    while (!counter.done()) {
        // Erst die eigenen Hintergrundjobs: Ist die Obergrenze erreicht, nimmt sie sonst keiner,
        // und es bliebe für immer beim Warten. Fremde bleiben liegen, sie würden das Warten
        // verlängern.
        detail::Job* job = nullptr;
        if (counter.background_.load(std::memory_order_relaxed)) {
            if (!lifted && !in_background()) {
                lift_background_limit();
                lifted = true;
            }
            job = take_background_of(&counter);
        }
        if (job == nullptr) {
            job = find_job(slot);
        }
        if (job != nullptr) {
            execute(job, slot);
            idle = 0;
        } else if (++idle > spin_count) {
            // Die fehlenden Jobs laufen woanders; Rechenzeit abgeben statt heiß zu warten.
            std::this_thread::yield();
        }
    }
    if (lifted) {
        background_waiters_.fetch_sub(1, std::memory_order_seq_cst);
    }
}

void JobSystem::finish_all() {
    const u32 slot = current_slot();
    while (true) {
        detail::Job* job = find_job(slot);
        if (job == nullptr) {
            job = take_background_of(nullptr);
        }
        if (job == nullptr) {
            return;
        }
        execute(job, slot);
    }
}

detail::Job* JobSystem::next_job(u32 slot) {
    detail::Job* job = find_job(slot);
    return job != nullptr ? job : take_background();
}

void JobSystem::work_on(detail::Job* job, u32 slot) {
    const bool background = job->background;
    execute(job, slot);
    if (background) {
        release_background();
    }
}

void JobSystem::worker_main(u32 slot) {
    tls_system = this;
    tls_slot = slot;
    profile::set_thread_name(std::format("Worker {}", slot).c_str());

    int idle = 0;
    while (true) {
        if (detail::Job* job = next_job(slot)) {
            work_on(job, slot);
            idle = 0;
            continue;
        }
        if (++idle < spin_count) {
            continue;
        }

        // Schlafen. Erst als schlafend melden, dann den Stand merken und nochmals suchen:
        // So kann zwischen Suche und Warten keine neue Arbeit unbemerkt ankommen.
        sleeping_.fetch_add(1, std::memory_order_seq_cst);
        const u32 epoch = epoch_.load(std::memory_order_seq_cst);
        if (detail::Job* job = next_job(slot)) {
            sleeping_.fetch_sub(1, std::memory_order_seq_cst);
            work_on(job, slot);
            idle = 0;
            continue;
        }
        if (stop_.load(std::memory_order_seq_cst)) {
            sleeping_.fetch_sub(1, std::memory_order_seq_cst);
            break;
        }
        epoch_.wait(epoch, std::memory_order_seq_cst);
        sleeping_.fetch_sub(1, std::memory_order_seq_cst);
        idle = 0;
    }
}

} // namespace ngine::jobs
