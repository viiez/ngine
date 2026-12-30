#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>

import ngine.core;
import ngine.jobs;

// Aufwand des Job-Systems selbst (CORE-05): leere Jobs, damit nur Anlegen, Verteilen und Warten
// zählen. Alle Kerne, wie im Spiel.

using namespace ngine;

namespace {

void spin(std::chrono::microseconds duration) {
    const auto end = std::chrono::steady_clock::now() + duration;
    while (std::chrono::steady_clock::now() < end) {
    }
}

} // namespace

TEST_CASE("Jobs", "[jobs]") {
    jobs::JobSystem jobs;
    std::atomic<u64> ran{0};

    BENCHMARK("One job, start and wait") {
        jobs::Counter counter;
        jobs.run([&ran] { ran.fetch_add(1, std::memory_order_relaxed); }, &counter);
        jobs.wait(counter);
    };

    constexpr usize count = 4096;
    BENCHMARK("parallel_for with 4,096 empty parts") {
        jobs.parallel_for(count, 1, [&ran](usize begin, usize end) {
            ran.fetch_add(end - begin, std::memory_order_relaxed);
        });
    };

    // Zehn Stufen zu zehn Aufgaben, jede wartet auf alle der Stufe davor; so groß ist etwa der
    // Ablaufplan der Systeme einer Welt.
    jobs::TaskGraph graph;
    constexpr u32 width = 10;
    constexpr u32 depth = 10;
    for (u32 level = 0; level < depth; ++level) {
        for (u32 i = 0; i < width; ++i) {
            const auto task = graph.add([&ran] { ran.fetch_add(1, std::memory_order_relaxed); });
            for (u32 before = 0; level > 0 && before < width; ++before) {
                graph.precede((level - 1) * width + before, task);
            }
        }
    }
    BENCHMARK("TaskGraph with 100 tasks in 10 levels") {
        graph.run_and_wait(jobs);
    };

    REQUIRE(ran.load() >= count);
}

// Was ein Bild unter Hintergrundlast länger braucht (ADR 0066): 64 Teile zu 20 us, daneben dauernd
// acht Hintergrundjobs zu 3 ms. Ein laufender Job wird nicht unterbrochen, seine Kerne fehlen dem
// Bild; mehr als die Obergrenze sollen es nicht sein.
TEST_CASE("Jobs under background load", "[jobs]") {
    jobs::JobSystem jobs;
    const auto frame = [&jobs] {
        jobs.parallel_for(64, 1, [](usize, usize) { spin(std::chrono::microseconds{20}); });
    };
    BENCHMARK("Frame of 64 parts, 20 us each") {
        frame();
    };

    std::atomic<bool> stop{false};
    jobs::Counter counter;
    struct Load {
        jobs::JobSystem& jobs;
        std::atomic<bool>& stop;
        jobs::Counter& counter;
        void operator()() const {
            spin(std::chrono::milliseconds{3});
            if (!stop) {
                jobs.run_background(*this, &counter);
            }
        }
    };
    for (int i = 0; i < 8; ++i) {
        jobs.run_background(Load{jobs, stop, counter}, &counter);
    }
    BENCHMARK("Same frame with 8 background jobs open") {
        frame();
    };
    stop = true;
    jobs.wait(counter);
    REQUIRE(counter.done());
}
