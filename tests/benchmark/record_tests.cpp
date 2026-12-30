#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <string>
#include <vector>

import ngine.core;
import ngine.profile;
import benchmark.path;
import benchmark.record;
import benchmark.report;

using Catch::Approx;
using ngine::f64;
using ngine::u32;
using ngine::usize;

TEST_CASE("Frame time leaves out only the idle time of the GPU while waiting", "[benchmark]") {
    using benchmark::GpuSpan;
    constexpr GpuSpan previous{.begin_ms = 90.0, .end_ms = 100.0};
    // Die GPU hatte durchgehend zu tun: Warten auf der CPU ändert nichts.
    constexpr GpuSpan busy{.begin_ms = 100.0, .end_ms = 110.0};
    CHECK(benchmark::frame_time(previous, busy, 0.0) == 10.0);
    CHECK(benchmark::frame_time(previous, busy, 25.0) == 10.0);
    // Sie stand 20 ms: Mit 25 ms Warten fällt der ganze Leerlauf weg, mit 15 ms nur dieser Teil,
    // ohne Warten zählt er als Ruckler.
    constexpr GpuSpan late{.begin_ms = 120.0, .end_ms = 130.0};
    CHECK(benchmark::frame_time(previous, late, 25.0) == 10.0);
    CHECK(benchmark::frame_time(previous, late, 15.0) == 15.0);
    CHECK(benchmark::frame_time(previous, late, 0.0) == 30.0);
    // Überlappen sich zwei Frames auf der GPU, zählt nur der Abstand der Enden.
    constexpr GpuSpan overlapping{.begin_ms = 97.0, .end_ms = 105.0};
    CHECK(benchmark::frame_time(previous, overlapping, 25.0) == 5.0);
}

TEST_CASE("Frames after a terrain wait are neither doubled nor nearly free", "[benchmark]") {
    // Wie auf der RTX 3060 Ti (Schritt 2): 11 ms GPU je Frame, zwei Frames im Flug, vor jedem
    // sechsten 30 ms Warten aufs Terrain. Die Bildzeit bleibt bei jedem Frame 11 ms.
    constexpr f64 work = 11.0;
    f64 cpu = 0.0;
    std::vector<benchmark::GpuSpan> spans{{.begin_ms = 0.0, .end_ms = work}};
    for (usize frame = 1; frame < 60; ++frame) {
        // Der Platz des vorletzten Frames muss frei sein, dann zeichnet die CPU 1 ms auf.
        const f64 slot_free = frame >= 2 ? spans[frame - 2].end_ms : 0.0;
        const f64 waited = frame % 6 == 0 ? 30.0 : 0.0;
        cpu = std::max(cpu + waited, slot_free) + 1.0;
        const f64 begin = std::max(cpu, spans.back().end_ms);
        spans.push_back({.begin_ms = begin, .end_ms = begin + work});
        CHECK(benchmark::frame_time(spans[frame - 1], spans[frame], waited) == Approx(work));
    }
}

TEST_CASE("Run recorder keeps frame times and the camera checksum", "[benchmark]") {
    benchmark::RunRecorder a{4, false};
    benchmark::RunRecorder b{4, false};
    for (u32 frame = 0; frame < 4; ++frame) {
        const benchmark::CameraPose pose{.eye = {static_cast<f64>(frame), 0.0, 0.0}, .target = {}};
        a.add_frame(pose, {});
        b.add_frame(pose, {});
    }
    // Die Bildzeiten kommen später, wenn die GPU mit den Frames fertig ist.
    for (u32 frame = 0; frame < 4; ++frame) {
        a.set_frame_time(frame, 10.0 + frame);
        b.set_frame_time(frame, 20.0);
    }
    a.add_wait(3.0);
    a.add_wait(0.0);
    a.note_gpu_memory(100);
    a.note_gpu_memory(50);
    a.note_ram(7);
    const benchmark::Run run = a.finish();
    CHECK(run.frame_ms == std::vector<f64>{10.0, 11.0, 12.0, 13.0});
    CHECK(run.cpu.empty());
    CHECK(run.gpu.empty());
    CHECK(run.allocations.empty());
    CHECK(run.terrain_wait_ms == 3.0);
    CHECK(run.terrain_wait_frames == 1);
    CHECK(run.gpu_memory_bytes == 100);
    CHECK(run.ram_bytes == 7);
    // Dieselben Posen ergeben dieselbe Prüfsumme, egal wie lange die Frames dauerten.
    CHECK(run.camera_hash == b.camera_hash());
    CHECK(run.camera_hash != benchmark::pose_hash_seed);
}

TEST_CASE("Run recorder breaks frames down by section and pass", "[benchmark]") {
    // Abschnitte der Engine sind prozessweit; zwei eigene für den Test.
    const ngine::profile::SectionId first = ngine::profile::register_section("test.record.a");
    const ngine::profile::SectionId second = ngine::profile::register_section("test.record.b");
    if (first == ngine::profile::overflow_section || second == ngine::profile::overflow_section) {
        SKIP("Sections full (the overflow test ran in the same process)");
    }
    benchmark::RunRecorder recorder{3, true};
    // Frame 0 kennt nur die Abschnitte bis first, spätere Frames auch second.
    std::vector<ngine::profile::SectionTime> times(first + 1u);
    times[first] = {.ns = 2'000'000, .calls = 1};
    recorder.add_frame({}, times, 40);
    times.resize(second + 1u);
    times[second] = {.ns = 1'000'000, .calls = 2, .allocations = 30};
    recorder.add_frame({}, times, 70);
    recorder.add_frame({}, times, 70);
    // GPU-Zeiten kommen verspätet und nicht für jeden Frame; gleichnamige Pässe zählen zusammen.
    const std::array<benchmark::GpuPass, 3> frame0{
        {{"shadows", 1.0}, {"scene", 4.0}, {"shadows", 0.5}}};
    const std::array<benchmark::GpuPass, 2> frame2{{{"scene", 5.0}, {"post-processing", 2.0}}};
    recorder.add_gpu(0, frame0);
    recorder.add_gpu(2, frame2);
    const benchmark::Run run = recorder.finish();

    REQUIRE(run.cpu.names.size() >= 2);
    usize a = run.cpu.names.size();
    usize b = run.cpu.names.size();
    for (usize i = 0; i < run.cpu.names.size(); ++i) {
        a = run.cpu.names[i] == "test.record.a" ? i : a;
        b = run.cpu.names[i] == "test.record.b" ? i : b;
    }
    REQUIRE(a < run.cpu.names.size());
    REQUIRE(b < run.cpu.names.size());
    CHECK(run.cpu.frame(0)[a] == Approx(2.0));
    CHECK(run.cpu.frame(0)[b] == 0.0);
    CHECK(run.cpu.frame(2)[b] == Approx(1.0));

    // Anforderungen auf dem Heap: je Frame und nur die Abschnitte, die welche stellen.
    CHECK(run.allocations == std::vector<f64>{40.0, 70.0, 70.0});
    REQUIRE(run.section_allocations.names == std::vector<std::string>{"test.record.b"});
    CHECK(run.section_allocations.values == std::vector<f64>{0.0, 30.0, 30.0});

    REQUIRE(run.gpu.names == std::vector<std::string>{"shadows", "scene", "post-processing"});
    CHECK(run.gpu.frame(0)[0] == Approx(1.5));
    CHECK(run.gpu.frame(0)[1] == Approx(4.0));
    CHECK(run.gpu.frame(1)[1] == 0.0);
    CHECK(run.gpu.frame(2)[1] == Approx(5.0));
    CHECK(run.gpu.frame(2)[2] == Approx(2.0));
}
