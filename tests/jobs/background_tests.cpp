#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <functional>
#include <latch>
#include <optional>
#include <thread>

import ngine.core;
import ngine.jobs;

// Hintergrundarbeit (R7.4, ADR 0066): Obergrenze, Warten, Vererbung und Beenden, mit 0, 1 und
// vielen Workern.

using namespace ngine;

namespace {

// Höchste Zahl gleichzeitig laufender Jobs.
struct Overlap {
    std::atomic<int> running{0};
    std::atomic<int> most{0};

    void enter() {
        const int now = running.fetch_add(1) + 1;
        int seen = most.load();
        while (now > seen && !most.compare_exchange_weak(seen, now)) {
        }
    }
    void leave() {
        running.fetch_sub(1);
    }
};

// Wartet ohne mitzuhelfen, damit nur Worker rechnen; false nach zehn Sekunden.
bool eventually(const std::function<bool()>& condition) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{10};
    while (!condition()) {
        if (std::chrono::steady_clock::now() > deadline) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::microseconds{100});
    }
    return true;
}

} // namespace

TEST_CASE("Background jobs run with any number of workers", "[jobs][background]") {
    for (const u32 workers : {0u, 1u, 2u, 8u}) {
        jobs::JobSystem system{{.worker_count = workers}};
        std::atomic<int> sum{0};
        jobs::Counter counter;
        for (int i = 1; i <= 1000; ++i) {
            system.run_background([&sum, i] { sum.fetch_add(i, std::memory_order_relaxed); },
                                  &counter);
        }
        system.wait(counter);
        CHECK(sum.load() == 500'500);
    }
}

TEST_CASE("Half of the workers take background jobs unless told otherwise", "[jobs][background]") {
    const auto limit = [](u32 workers, std::optional<u32> wanted = {}) {
        return jobs::JobSystem{{.worker_count = workers, .background_limit = wanted}}
            .background_limit();
    };
    CHECK(limit(1) == 1);
    CHECK(limit(2) == 1);
    CHECK(limit(3) == 2);
    CHECK(limit(8) == 4);
    CHECK(limit(4, 1) == 1);
    CHECK(limit(4, 100) == 4);
    CHECK(limit(4, 0) == 1);
}

TEST_CASE("Background jobs leave workers for the frame", "[jobs][background]") {
    jobs::JobSystem system{{.worker_count = 4, .background_limit = 2}};
    Overlap overlap;
    std::atomic<bool> release{false};
    std::atomic<int> finished{0};
    constexpr int count = 20;
    for (int i = 0; i < count; ++i) {
        system.run_background([&] {
            overlap.enter();
            while (!release) {
                std::this_thread::yield();
            }
            overlap.leave();
            ++finished;
        });
    }
    REQUIRE(eventually([&] { return overlap.running == 2; }));
    // Beide Plätze sind belegt. Arbeit am Bild läuft weiter, auch auf den Workern: Der
    // Hauptthread und zwei Worker treffen sich hier.
    std::latch meeting{3};
    system.parallel_for(3, 1, [&](usize, usize) { meeting.arrive_and_wait(); });
    CHECK(overlap.running == 2);
    CHECK(finished == 0);

    release = true;
    CHECK(eventually([&] { return finished == count; }));
    CHECK(overlap.most == 2);
}

TEST_CASE("Jobs started by background jobs count as background", "[jobs][background]") {
    jobs::JobSystem system{{.worker_count = 4, .background_limit = 1}};
    Overlap overlap;
    std::atomic<int> finished{0};
    const auto child = [&] {
        overlap.enter();
        std::this_thread::sleep_for(std::chrono::microseconds{200});
        overlap.leave();
        ++finished;
    };
    system.run_background([&] {
        for (int i = 0; i < 20; ++i) {
            system.run(child);
        }
    });
    CHECK(eventually([&] { return finished == 20; }));
    CHECK(overlap.most == 1);

    // Danach ist derselbe Worker wieder frei für das Bild.
    std::latch meeting{5};
    system.parallel_for(5, 1, [&](usize, usize) { meeting.arrive_and_wait(); });
}

TEST_CASE("Waiting for the frame does not pick up background jobs", "[jobs][background]") {
    jobs::JobSystem system{{.worker_count = 1}};
    const std::thread::id main = std::this_thread::get_id();
    std::atomic<bool> release{false};
    std::atomic<bool> started{false};
    std::atomic<int> on_main{0};
    jobs::Counter other;
    system.run_background(
        [&] {
            started = true;
            while (!release) {
                std::this_thread::yield();
            }
        },
        &other);
    REQUIRE(eventually([&] { return started.load(); }));
    for (int i = 0; i < 50; ++i) {
        system.run_background([&] { on_main += std::this_thread::get_id() == main ? 1 : 0; },
                              &other);
    }
    // Der einzige Worker ist belegt; der Hauptthread rechnet das Bild allein.
    std::atomic<int> parts{0};
    system.parallel_for(100, 1, [&](usize, usize) { ++parts; });
    CHECK(parts == 100);
    CHECK(on_main == 0);
    CHECK(other.pending() == 51);

    // Auch das Warten auf einen eigenen Hintergrundjob nimmt keine fremden.
    bool own = false;
    jobs::Counter mine;
    system.run_background([&] { own = true; }, &mine);
    system.wait(mine);
    CHECK(own);
    CHECK(on_main == 0);
    release = true;
    system.wait(other);
}

TEST_CASE("Background jobs may wait for their own jobs at the limit", "[jobs][background]") {
    // Alle Plätze gehören Jobs, die auf weitere Hintergrundjobs warten, drei Ebenen tief.
    for (const u32 workers : {0u, 1u, 2u, 4u}) {
        jobs::JobSystem system{{.worker_count = workers, .background_limit = 1}};
        std::atomic<int> leaves{0};
        const std::function<void(int)> work = [&](int depth) {
            if (depth == 0) {
                ++leaves;
                return;
            }
            jobs::Counter inner;
            for (int i = 0; i < 4; ++i) {
                system.run([&, depth] { work(depth - 1); }, &inner);
            }
            system.wait(inner);
            system.parallel_for(8, 1, [&](usize, usize) { ++leaves; });
            jobs::TaskGraph graph;
            const auto first = graph.add([&] { ++leaves; });
            graph.precede(first, graph.add([&] { ++leaves; }));
            graph.run_and_wait(system);
        };
        jobs::Counter counter;
        for (int i = 0; i < 4; ++i) {
            system.run_background([&] { work(3); }, &counter);
        }
        system.wait(counter);
        // Je Baum 64 Blätter und 1 + 4 + 16 innere Knoten mit 8 + 2 eigenen.
        CHECK(leaves == 4 * (64 + 21 * 10));
    }
}

TEST_CASE("Waiting outside the background lifts the limit", "[jobs][background]") {
    // Wie das Laden beim Start: Es gibt kein Bild, das Worker bräuchte.
    jobs::JobSystem system{{.worker_count = 4, .background_limit = 1}};
    Overlap overlap;
    jobs::Counter counter;
    for (int i = 0; i < 5; ++i) {
        system.run_background(
            [&] {
                overlap.enter();
                CHECK(eventually([&] { return overlap.most == 5; }));
                overlap.leave();
            },
            &counter);
    }
    system.wait(counter);
    CHECK(overlap.most == 5);

    // Danach gilt sie wieder.
    overlap.most = 0;
    std::atomic<int> finished{0};
    for (int i = 0; i < 20; ++i) {
        system.run_background([&] {
            overlap.enter();
            std::this_thread::sleep_for(std::chrono::microseconds{200});
            overlap.leave();
            ++finished;
        });
    }
    CHECK(eventually([&] { return finished == 20; }));
    CHECK(overlap.most == 1);
}

TEST_CASE("A sleeping waiter wakes up for background jobs beyond the limit", "[jobs][background]") {
    // Beide Plätze sind belegt; den dritten Job kann nur der wartende Thread nehmen.
    jobs::JobSystem system{{.worker_count = 2, .background_limit = 2}};
    std::atomic<int> running{0};
    std::atomic<bool> helped{false};
    jobs::Counter counter;
    system.run_background(
        [&] {
            ++running;
            CHECK(eventually([&] { return running == 2; }));
            // Lange genug, dass wait() schläft.
            std::this_thread::sleep_for(std::chrono::milliseconds{20});
            system.run_background([&] { helped = true; }, &counter);
            CHECK(eventually([&] { return helped.load(); }));
        },
        &counter);
    system.run_background(
        [&] {
            ++running;
            CHECK(eventually([&] { return helped.load(); }));
        },
        &counter);
    CHECK(eventually([&] { return running == 2; }));
    system.wait(counter);
    CHECK(helped);
}

TEST_CASE("Destroying the job system finishes background jobs and their children",
          "[jobs][background]") {
    for (const u32 workers : {0u, 1u, 4u}) {
        std::atomic<int> count{0};
        {
            jobs::JobSystem system{{.worker_count = workers}};
            for (int i = 0; i < 50; ++i) {
                system.run_background([&] {
                    ++count;
                    system.run([&] {
                        ++count;
                        system.run_background([&] { ++count; });
                    });
                });
            }
        }
        CHECK(count == 150);
    }
}

TEST_CASE("Frame and background work survive a stress test together",
          "[jobs][background][stress]") {
    for (const u32 workers : {1u, 3u, 8u}) {
        jobs::JobSystem system{{.worker_count = workers}};
        std::atomic<u64> frame_sum{0};
        std::atomic<u64> background_sum{0};
        std::atomic<bool> stop{false};
        // Ein fremder Thread legt Hintergrund nach, wie ein Ladebildschirm neben dem Spiel.
        u64 expected_foreign = 0;
        std::jthread foreign{[&] {
            while (!stop) {
                jobs::Counter counter;
                for (int i = 0; i < 20; ++i) {
                    system.run_background([&] { ++background_sum; }, &counter);
                    ++expected_foreign;
                }
                system.wait(counter);
            }
        }};
        jobs::Counter background;
        u64 expected_background = 0;
        constexpr int frames = 300;
        for (int frame = 0; frame < frames; ++frame) {
            for (int i = 0; i < 5; ++i) {
                // Reiht sich zweimal neu ein, wie Meshing in Scheiben.
                system.run_background(
                    [&] {
                        ++background_sum;
                        system.run(
                            [&] {
                                ++background_sum;
                                system.run([&] { ++background_sum; }, &background);
                            },
                            &background);
                    },
                    &background);
                expected_background += 3;
            }
            system.parallel_for(64, 1, [&](usize begin, usize end) { frame_sum += end - begin; });
        }
        system.wait(background);
        stop = true;
        foreign.join();
        CHECK(frame_sum == u64{64} * frames);
        CHECK(background_sum == expected_background + expected_foreign);
    }
}
