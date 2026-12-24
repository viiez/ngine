#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <atomic>

import ngine.core;
import ngine.jobs;

// Aufwand des Job-Systems selbst (CORE-05): leere Jobs, damit nur Anlegen, Verteilen und Warten
// zählen. Alle Kerne, wie im Spiel.

using namespace ngine;

TEST_CASE("Jobs", "[jobs]") {
    jobs::JobSystem jobs;
    std::atomic<u64> ran{0};

    BENCHMARK("Ein Job, starten und warten") {
        jobs::Counter counter;
        jobs.run([&ran] { ran.fetch_add(1, std::memory_order_relaxed); }, &counter);
        jobs.wait(counter);
    };

    constexpr usize count = 4096;
    BENCHMARK("parallel_for mit 4.096 leeren Teilen") {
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
    BENCHMARK("TaskGraph mit 100 Aufgaben in 10 Stufen") {
        graph.run_and_wait(jobs);
    };

    REQUIRE(ran.load() >= count);
}
