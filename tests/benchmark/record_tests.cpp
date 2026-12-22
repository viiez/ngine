#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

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

TEST_CASE("Run recorder keeps frame times and the camera checksum", "[benchmark]") {
    benchmark::RunRecorder a{4, false};
    benchmark::RunRecorder b{4, false};
    for (u32 frame = 0; frame < 4; ++frame) {
        const benchmark::CameraPose pose{.eye = {static_cast<f64>(frame), 0.0, 0.0}, .target = {}};
        a.add_frame(10.0 + frame, pose, {});
        b.add_frame(20.0, pose, {});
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
        SKIP("Abschnitte voll (der Test für den Überlauf lief im selben Prozess)");
    }
    benchmark::RunRecorder recorder{3, true};
    // Frame 0 kennt nur die Abschnitte bis first, spätere Frames auch second.
    std::vector<ngine::profile::SectionTime> times(first + 1u);
    times[first] = {.ns = 2'000'000, .calls = 1};
    recorder.add_frame(16.0, {}, times);
    times.resize(second + 1u);
    times[second] = {.ns = 1'000'000, .calls = 2};
    recorder.add_frame(17.0, {}, times);
    recorder.add_frame(18.0, {}, times);
    // GPU-Zeiten kommen verspätet und nicht für jeden Frame; gleichnamige Pässe zählen zusammen.
    const std::array<benchmark::GpuPass, 3> frame0{
        {{"schatten", 1.0}, {"szene", 4.0}, {"schatten", 0.5}}};
    const std::array<benchmark::GpuPass, 2> frame2{{{"szene", 5.0}, {"nachbearbeitung", 2.0}}};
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

    REQUIRE(run.gpu.names == std::vector<std::string>{"schatten", "szene", "nachbearbeitung"});
    CHECK(run.gpu.frame(0)[0] == Approx(1.5));
    CHECK(run.gpu.frame(0)[1] == Approx(4.0));
    CHECK(run.gpu.frame(1)[1] == 0.0);
    CHECK(run.gpu.frame(2)[1] == Approx(5.0));
    CHECK(run.gpu.frame(2)[2] == Approx(2.0));
}
