#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <memory>
#include <span>
#include <string>
#include <vector>

import ngine.core;
import ngine.rhi;
import ngine.rhi.vulkan;

// Beschleunigungsstrukturen der RHI (R6.6, ADR 0061). Ob Strahlen sie richtig treffen, prüfen die
// Tests des Renderers (weiche Schatten, Verdeckung, Probes); hier geht es um Bau, Größen und den
// Rückfall ohne die Stufe Raytracing.

using namespace ngine;

namespace {

bool gpu_required() {
// getenv gilt bei MSVC als unsicher (C4996); hier wird nur gelesen.
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
    const char* value = std::getenv("NGINE_REQUIRE_GPU");
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    return value != nullptr && *value != '\0';
}

std::unique_ptr<rhi::Device> make_device(rhi::Features disabled = {}) {
    auto device = rhi::vulkan::create_device({.application_name = "NGine Tests",
                                              .enable_validation = true,
                                              .disabled_features = disabled});
    if (!device) {
        if (gpu_required()) {
            FAIL("No usable Vulkan device: " + device.error());
        }
        SKIP("No usable Vulkan device: " + device.error());
    }
    return std::move(*device);
}

u64 align_up(u64 value, u64 alignment) {
    return alignment == 0 ? value : (value + alignment - 1) / alignment * alignment;
}

} // namespace

TEST_CASE("Vulkan builds bottom and top level acceleration structures", "[rhi][vulkan][gpu]") {
    const auto device = make_device();
    if (!device->capabilities().features.ray_tracing) {
        SKIP("The device does not have the raytracing feature");
    }
    INFO("Device: " << device->capabilities().device_name);

    // Ein Quadrat aus zwei Dreiecken, Eckpunkte mit 12 Bytes, Indizes direkt dahinter.
    constexpr std::array<f32, 12> positions{-1.0f, 0.0f, -1.0f, 1.0f,  0.0f, -1.0f,
                                            1.0f,  0.0f, 1.0f,  -1.0f, 0.0f, 1.0f};
    constexpr std::array<u32, 6> indices{0, 1, 2, 0, 2, 3};
    auto geometry = device->create_buffer(
        {.size = 128, .usage = rhi::BufferUsage::Storage, .memory = rhi::MemoryUsage::Gpu});
    REQUIRE(geometry);
    device->upload(**geometry, 0, std::as_bytes(std::span{positions}));
    device->upload(**geometry, 64, std::as_bytes(std::span{indices}));

    const rhi::BlasTriangles quad{.vertex_address = (*geometry)->device_address(),
                                  .vertex_stride = 12,
                                  .max_vertex = 3,
                                  .index_address = (*geometry)->device_address() + 64,
                                  .triangle_count = 2};
    const rhi::AccelerationSizes trace =
        device->blas_sizes(std::span{&quad, 1}, rhi::BuildPreference::FastTrace);
    const rhi::AccelerationSizes build =
        device->blas_sizes(std::span{&quad, 1}, rhi::BuildPreference::FastBuild);
    CHECK(trace.structure > 0);
    CHECK(trace.scratch > 0);
    CHECK(build.structure > 0);

    auto blas =
        device->create_acceleration_structure(rhi::AccelerationType::Bottom, trace.structure);
    auto second =
        device->create_acceleration_structure(rhi::AccelerationType::Bottom, build.structure);
    REQUIRE(blas);
    REQUIRE(second);
    CHECK((*blas)->type() == rhi::AccelerationType::Bottom);
    CHECK((*blas)->device_address() != 0);
    CHECK((*blas)->device_address() != (*second)->device_address());

    // Zwei Instanzen derselben BLAS, eine davon verschoben und nur mit einem anderen Bit der Maske.
    std::array<rhi::AccelerationInstance, 2> instances{};
    for (u32 i = 0; i < instances.size(); ++i) {
        rhi::AccelerationInstance& instance = instances[i];
        instance.transform[0] = 1.0f;
        instance.transform[5] = 1.0f;
        instance.transform[10] = 1.0f;
        instance.transform[3] = static_cast<f32>(i) * 4.0f;
        instance.custom_and_mask = i | ((i == 0 ? 0x01u : 0x80u) << 24);
        instance.offset_and_flags = (rhi::instance_cull_disable | rhi::instance_force_opaque) << 24;
        instance.blas = (*blas)->device_address();
    }
    auto instance_buffer = device->create_buffer({.size = sizeof(instances),
                                                  .usage = rhi::BufferUsage::Storage,
                                                  .memory = rhi::MemoryUsage::CpuWrite});
    REQUIRE(instance_buffer);
    (*instance_buffer)->write(0, std::as_bytes(std::span{instances}));

    const rhi::AccelerationSizes top = device->tlas_sizes(8);
    CHECK(top.structure > 0);
    auto tlas = device->create_acceleration_structure(rhi::AccelerationType::Top, top.structure);
    REQUIRE(tlas);
    CHECK((*tlas)->type() == rhi::AccelerationType::Top);

    // Beide BLAS in einem Arbeitsspeicher an getrennten, ausgerichteten Stellen, dann die TLAS.
    const u64 alignment = std::max<u64>(device->capabilities().acceleration_scratch_alignment, 256);
    const u64 second_offset = align_up(trace.scratch, alignment);
    const u64 scratch_size = std::max(second_offset + build.scratch, top.scratch) + alignment;
    auto scratch = device->create_buffer({.size = scratch_size,
                                          .usage = rhi::BufferUsage::Storage,
                                          .memory = rhi::MemoryUsage::Gpu});
    REQUIRE(scratch);
    for (int frame = 0; frame < 2; ++frame) {
        // Zweimal: Der zweite Bau schreibt dieselben Strukturen neu (wie jedes Bild).
        device->execute([&](rhi::CommandList& commands) {
            commands.acceleration_barrier();
            commands.build_blas(**blas, std::span{&quad, 1}, rhi::BuildPreference::FastTrace,
                                **scratch, 0);
            commands.build_blas(**second, std::span{&quad, 1}, rhi::BuildPreference::FastBuild,
                                **scratch, second_offset);
            commands.acceleration_barrier();
            commands.build_tlas(**tlas, **instance_buffer, 0, 2, **scratch, 0);
            commands.acceleration_barrier();
        });
    }
    CHECK(device->validation_errors() == 0);
}

TEST_CASE("Vulkan without the ray tracing tier builds no acceleration structures",
          "[rhi][vulkan][gpu]") {
    const auto device = make_device({.ray_tracing = true});
    CHECK_FALSE(device->capabilities().features.ray_tracing);
    const rhi::BlasTriangles triangle{.vertex_stride = 12, .max_vertex = 2, .triangle_count = 1};
    CHECK(device->blas_sizes(std::span{&triangle, 1}, rhi::BuildPreference::FastTrace).structure ==
          0);
    CHECK(device->tlas_sizes(16).structure == 0);
    CHECK_FALSE(device->create_acceleration_structure(rhi::AccelerationType::Top, 4096));
    CHECK(device->validation_errors() == 0);
}
