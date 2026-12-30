#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <string_view>
#include <thread>
#include <vector>

import ngine.core;
import ngine.jobs;
import ngine.reflect;
import ngine.world;
import ngine.asset;
import ngine.audio;
import ngine.net;
import ngine.rhi;
import ngine.rhi.vulkan;

// Welt, GPU-Gerät, Ressourcen, Transport und Audio gehören einem Thread. Der Debug-Build meldet
// Zugriffe aus einem anderen Thread und aus Jobs (R7.4, TD-118).

using namespace ngine;

namespace {

std::atomic<int> violations{0};

// Zählt Verstöße, statt das Programm zu beenden.
class CountViolations {
public:
    CountViolations() {
        violations = 0;
        set_thread_violation_handler([](std::string_view) { ++violations; });
    }
    ~CountViolations() {
        set_thread_violation_handler(nullptr);
    }
    CountViolations(const CountViolations&) = delete;
    CountViolations& operator=(const CountViolations&) = delete;
};

// access darf überall hier laufen, denn alle anderen warten so lange; gemeldet werden muss es
// trotzdem.
template <typename F>
bool reported_in_other_thread(F&& access) {
    const CountViolations count;
    std::thread{access}.join();
    return violations > 0;
}

// Ohne Worker läuft der Job beim Warten im Besitzer selbst.
template <typename F>
bool reported_in_job(F&& access) {
    const CountViolations count;
    jobs::JobSystem jobs{{.worker_count = 0}};
    jobs::Counter counter;
    jobs.run([&access] { access(); }, &counter);
    jobs.wait(counter);
    return violations > 0;
}

template <typename F>
bool reported_here(F&& access) {
    const CountViolations count;
    access();
    return violations > 0;
}

template <typename F>
void check_rule(F&& access) {
    if constexpr (!thread_checks) {
        SKIP("Thread checks only run in debug builds");
    }
    CHECK_FALSE(reported_here(access));
    CHECK(reported_in_other_thread(access));
    CHECK(reported_in_job(access));
}

struct Health {
    f32 value = 0.0f;
};

} // namespace

TEST_CASE("A thread owner accepts only its thread outside of jobs", "[core][jobs]") {
    ThreadOwner owner;
    CHECK(owner.here());
    bool other = true;
    std::thread{[&] { other = owner.here(); }}.join();
    CHECK_FALSE(other);

    // Der Besitzer rechnet beim Warten selbst Jobs, auch verschachtelt.
    jobs::JobSystem jobs{{.worker_count = 0}};
    bool in_job = true;
    bool after_nested_job = true;
    jobs::Counter counter;
    jobs.run(
        [&] {
            in_job = owner.here();
            jobs::Counter inner;
            jobs.run([] {}, &inner);
            jobs.wait(inner);
            after_nested_job = owner.here();
        },
        &counter);
    jobs.wait(counter);
    CHECK_FALSE(in_job);
    CHECK_FALSE(after_nested_job);
    CHECK(owner.here());

    // Übergabe an einen anderen Thread.
    std::thread{[&] {
        owner.take();
        other = owner.here();
    }}.join();
    CHECK(other);
    CHECK_FALSE(owner.here());
}

TEST_CASE("Worlds report access from other threads and jobs", "[world][jobs]") {
    reflect::TypeRegistry types;
    world::register_types(types);
    types.add<Health>("Health").field("value", &Health::value);
    world::World world{types};
    world::Entity entity = world.create("Player");
    entity.set(Health{3.0f});
    const world::Query<const Health> query = world.query<const Health>();

    check_rule([&] { static_cast<void>(world.entity_count()); });
    check_rule([&] { static_cast<void>(entity.get<Health>()); });
    check_rule([&] { entity.set(Health{4.0f}); });
    check_rule([&] { static_cast<void>(world.create()); });
    check_rule([&] { query.each([](const Health&) {}); });
    // Die Zeit lesen Systeme und Jobs mit Absicht.
    CHECK_FALSE(reported_in_job([&] { static_cast<void>(world.time()); }));
}

TEST_CASE("Systems read components of other entities without a report", "[world][jobs]") {
    // Während Systeme laufen, regelt der Ablaufplan, wer was liest. Nachschlagen eines Typs darf
    // dabei nichts eintragen (unter ThreadSanitizer sonst ein Datenrennen).
    reflect::TypeRegistry types;
    world::register_types(types);
    types.add<Health>("Health").field("value", &Health::value);
    world::World world{types};
    jobs::JobSystem jobs{{.worker_count = 3}};
    const world::Entity target = world.create("Target");
    // Angemeldet und angelegt über die Beschreibung des Typs: Den Schlüssel von Health schlagen
    // erst die Systeme nach.
    const world::ComponentId health = world.component(*types.find<Health>());
    static_cast<void>(world.ensure(target.id(), health));
    std::atomic<int> missing{0};
    world::Schedule schedule{world};
    for (const char* name : {"first", "second", "third", "fourth"}) {
        schedule.add<const world::Name>(
            name, [&](const world::Name&) { missing += target.get<Health>() == nullptr ? 1 : 0; });
    }
    CHECK_FALSE(reported_here([&] { schedule.run(jobs); }));
    CHECK(missing == 4);
}

TEST_CASE("The resource manager reports access from other threads and jobs", "[asset][jobs]") {
    asset::ResourceManager resources;
    check_rule([&] { static_cast<void>(resources.add<int>(1, 5)); });
    check_rule([&] { static_cast<void>(resources.find<int>(1)); });
    check_rule([&] { resources.update(); });
}

TEST_CASE("The audio engine reports access from other threads and jobs", "[audio][jobs]") {
    audio::AudioEngine engine{{.mode = audio::DeviceMode::Manual}};
    check_rule([&] { engine.stop_all(); });
    check_rule([&] { engine.update(); });
}

TEST_CASE("Transports of the process belong to one thread", "[net]") {
    auto transport = net::Transport::create();
    REQUIRE(transport);
    std::vector<net::Event> events;
    check_rule([&] { (*transport)->poll(events); });
    // Ein zweiter Transport in einem anderen Thread: Seine Ereignisse kämen im ersten an.
    check_rule([&] { static_cast<void>(net::Transport::create()); });

    // Nach dem letzten Transport beginnt ein anderer Thread neu.
    transport->reset();
    CHECK_FALSE(reported_in_other_thread([] { static_cast<void>(net::Transport::create()); }));
}

TEST_CASE("The GPU device reports access from other threads and jobs", "[rhi][vulkan][gpu]") {
    auto device = rhi::vulkan::create_device({.application_name = "NGine Tests"});
    if (!device) {
        SKIP("No usable Vulkan device: " + device.error());
    }
    const rhi::BufferDesc desc{
        .size = 64, .usage = rhi::BufferUsage::Storage, .memory = rhi::MemoryUsage::Gpu};
    check_rule([&] { static_cast<void>((*device)->create_buffer(desc)); });
    check_rule([&] { (*device)->wait_idle(); });
    // Auch das Zerstören: Es merkt sich, mit welcher Abgabe die GPU fertig sein muss.
    auto buffer = (*device)->create_buffer(desc);
    REQUIRE(buffer);
    CHECK(reported_in_other_thread([&] { buffer->reset(); }));
}
