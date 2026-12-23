module;

#include <ngine/profile.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

// Raytracing im Renderer (R6.6, ADR 0061): übernimmt die Geometrie der Strahlen aus der
// Instanztabelle in die RayTable, baut BLAS mit Budget je Bild, schreibt die Instanzen der TLAS auf
// der GPU (raytracing.slang) und baut die TLAS. Dazu die Probes für indirektes Licht
// (probes.slang): je Bild ein Teil von ihnen schießt Strahlen und mischt das Ergebnis in die
// Texturen.
module ngine.render;

import ngine.core;
import ngine.math;
import ngine.profile;
import ngine.rhi;
import ngine.voxel;
import :renderer_detail;

namespace ngine::render {

using detail::FrameInfo;
using rhi::ResourceState;

namespace {

u32 groups_for(u64 size, u32 group) {
    return static_cast<u32>((size + group - 1) / group);
}

u64 align_up(u64 value, u64 alignment) {
    return (value + alignment - 1) / alignment * alignment;
}

// Ein Puffer mit mindestens size Bytes (mit Luft beim Wachsen); true, wenn er neu ist.
bool grow_buffer(rhi::Device& device, std::unique_ptr<rhi::Buffer>& buffer, u64 size,
                 rhi::MemoryUsage memory, std::string_view name, bool& created) {
    created = false;
    if (buffer && buffer->size() >= size) {
        return true;
    }
    // Der alte Puffer wird erst freigegeben, wenn die GPU fertig ist (Löschliste).
    auto fresh = device.create_buffer(
        {.size = size + size / 2, .usage = rhi::BufferUsage::Storage, .memory = memory});
    if (!fresh) {
        log::error("Renderer, {}: {}", name, fresh.error());
        buffer.reset();
        return false;
    }
    buffer = *std::move(fresh);
    created = true;
    return true;
}

// Zufällige Drehung je Bild (gleichverteilt, Shoemake), damit die Strahlen der Probes über Bilder
// alle Richtungen treffen. Zeilen der Matrix.
std::array<math::Vec4, 3> random_rotation(u64 frame) {
    const u64 h = voxel::mix_seed(frame, 0x5EED);
    const auto unit = [&](u32 shift) {
        return static_cast<f32>((h >> shift) & 0xFFFFF) / static_cast<f32>(0x100000);
    };
    constexpr f32 two_pi = 6.28318530718f;
    const f32 u1 = unit(0);
    const f32 u2 = unit(20);
    const f32 u3 = unit(40);
    const f32 a = std::sqrt(1.0f - u1);
    const f32 b = std::sqrt(u1);
    const f32 x = a * std::sin(two_pi * u2);
    const f32 y = a * std::cos(two_pi * u2);
    const f32 z = b * std::sin(two_pi * u3);
    const f32 w = b * std::cos(two_pi * u3);
    return {math::Vec4{1.0f - 2.0f * (y * y + z * z), 2.0f * (x * y - w * z),
                       2.0f * (x * z + w * y), 0.0f},
            math::Vec4{2.0f * (x * y + w * z), 1.0f - 2.0f * (x * x + z * z),
                       2.0f * (y * z - w * x), 0.0f},
            math::Vec4{2.0f * (x * z - w * y), 2.0f * (y * z + w * x),
                       1.0f - 2.0f * (x * x + y * y), 0.0f}};
}

// Gitter der Probes aus den Einstellungen, geklemmt auf das, was ein Bild schafft: höchstens
// 65535 Gruppen je Dispatch (Strahlen und Aktualisieren).
ProbeGridDesc probe_grid(const Renderer& renderer) {
    ProbeGridDesc desc;
    for (u32 axis = 0; axis < 3; ++axis) {
        desc.counts[axis] = std::clamp(renderer.gi_probes[axis], 2u, 64u);
    }
    desc.spacing = std::max(renderer.gi_spacing, 0.25f);
    desc.cascades = std::clamp(renderer.gi_cascades, 1u, max_probe_cascades);
    desc.rays = std::clamp(renderer.gi_rays, 16u, 128u);
    const u64 total = u64{probes_per_cascade(desc)} * desc.cascades;
    const u64 per_frame_limit = std::min<u64>(65535, u64{65535} * 64 / desc.rays);
    const auto minimum = static_cast<u32>((total + per_frame_limit - 1) / per_frame_limit);
    desc.update_period = std::clamp(renderer.gi_update_period, std::max(minimum, 1u), 64u);
    return desc;
}

} // namespace

bool RendererCore::ensure_probes(const ProbeGridDesc& desc) {
    const auto same = [&](const ProbeGridDesc& other) {
        return other.counts == desc.counts && other.spacing == desc.spacing &&
               other.cascades == desc.cascades && other.cascade_scale == desc.cascade_scale &&
               other.rays == desc.rays && other.update_period == desc.update_period;
    };
    if (probe_desc && same(*probe_desc) && probe_irradiance && probe_distance && probe_cells &&
        probe_rays) {
        return true;
    }
    probe_desc.reset();
    probes_valid = false;
    const auto texture = [&](u32 texels, rhi::Format format) {
        return device->create_texture(
            {.extent = probe_texture_extent(desc, texels),
             .format = format,
             .usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::Storage});
    };
    auto irradiance = texture(probe_irradiance_texels, rhi::Format::RGBA16Float);
    auto distance = texture(probe_distance_texels, rhi::Format::RG16Float);
    const u64 total = u64{probes_per_cascade(desc)} * desc.cascades;
    const u64 per_frame = (total + desc.update_period - 1) / desc.update_period;
    auto cells = device->create_buffer({.size = total * sizeof(i32) * 4,
                                        .usage = rhi::BufferUsage::Storage,
                                        .memory = rhi::MemoryUsage::Gpu});
    auto rays = device->create_buffer({.size = std::max<u64>(per_frame * desc.rays, 1) * 16,
                                       .usage = rhi::BufferUsage::Storage,
                                       .memory = rhi::MemoryUsage::Gpu});
    if (!irradiance || !distance || !cells || !rays) {
        log::error("Renderer, Probes: {}", !irradiance ? irradiance.error()
                                           : !distance ? distance.error()
                                           : !cells    ? cells.error()
                                                       : rays.error());
        probe_irradiance.reset();
        probe_distance.reset();
        probe_cells.reset();
        probe_rays.reset();
        return false;
    }
    probe_irradiance = *std::move(irradiance);
    probe_distance = *std::move(distance);
    probe_cells = *std::move(cells);
    probe_rays = *std::move(rays);
    // Keine Probe hat Werte (w = 0 in jeder Zelle).
    const std::vector<std::byte> zeros(probe_cells->size(), std::byte{0});
    device->upload(*probe_cells, 0, zeros);
    probe_desc = desc;
    return true;
}

detail::RayFrame RendererCore::prepare_rays(const Renderer& renderer, bool active, bool camera,
                                            bool sun_shadows, usize slot, math::DVec3 origin,
                                            math::DVec3 anchor_point, rhi::Buffer& frame_buffer) {
    NGINE_PROFILE_ZONE("Renderer::prepare_rays");
    detail::RayFrame result;
    blas_jobs.clear();

    // Geänderte Geometrie der Instanzen übernehmen. Ohne Raytracing hat keine Instanz Geometrie
    // für Strahlen (ray_reach 0): Alle Plätze fallen weg, ungenutzte BLAS nach einigen Bildern.
    const std::span<const RayGeometry> ray_geometry = instance_table.rays();
    for (const u32 index : instance_table.take_ray_changes()) {
        ray_table.bind(index, index < ray_geometry.size() && instance_table.live(index)
                                  ? ray_geometry[index]
                                  : RayGeometry{});
    }
    const std::vector<u32> dirty = ray_table.take_dirty();
    for (std::vector<u32>& pending : ray_record_pending) {
        pending.insert(pending.end(), dirty.begin(), dirty.end());
    }

    const u32 count = instance_table.capacity();
    if (active) {
        // TLAS und ihre Instanzen für alle Plätze der Tabelle (mit Luft).
        if (!tlas || count > tlas_capacity) {
            const u32 capacity = std::max(count + count / 2, 64u);
            const rhi::AccelerationSizes sizes = device->tlas_sizes(capacity);
            auto structure =
                device->create_acceleration_structure(rhi::AccelerationType::Top, sizes.structure);
            auto instances =
                device->create_buffer({.size = u64{capacity} * sizeof(rhi::AccelerationInstance),
                                       .usage = rhi::BufferUsage::Storage,
                                       .memory = rhi::MemoryUsage::Gpu});
            if (structure && instances) {
                tlas = *std::move(structure);
                tlas_instances = *std::move(instances);
                tlas_capacity = capacity;
                tlas_scratch = sizes.scratch;
            } else {
                log::error("Renderer, TLAS: {}",
                           !structure ? structure.error() : instances.error());
                tlas.reset();
                tlas_instances.reset();
                tlas_capacity = 0;
                active = false;
            }
        }
    }
    if (active && !empty_blas) {
        // Leere Plätze zeigen auf ein winziges Dreieck weit unter der Welt (raytracing.slang).
        constexpr std::array<f32, 9> positions{0.0f, 0.0f, 0.0f,   0.001f, 0.0f,
                                               0.0f, 0.0f, 0.001f, 0.0f};
        constexpr std::array<u32, 3> indices{0, 1, 2};
        constexpr u64 index_offset = 64;
        const rhi::BlasTriangles triangle{
            .vertex_stride = 12, .max_vertex = 2, .triangle_count = 1};
        const rhi::AccelerationSizes sizes =
            device->blas_sizes(std::span{&triangle, 1}, rhi::BuildPreference::FastTrace);
        auto buffer = device->create_buffer({.size = 128,
                                             .usage = rhi::BufferUsage::Storage,
                                             .memory = rhi::MemoryUsage::CpuWrite});
        auto structure =
            device->create_acceleration_structure(rhi::AccelerationType::Bottom, sizes.structure);
        if (buffer && structure) {
            empty_geometry = *std::move(buffer);
            empty_geometry->write(0, std::as_bytes(std::span{positions}));
            empty_geometry->write(index_offset, std::as_bytes(std::span{indices}));
            empty_blas = *std::move(structure);
            rhi::BlasTriangles input = triangle;
            input.vertex_address = empty_geometry->device_address();
            input.index_address = empty_geometry->device_address() + index_offset;
            blas_jobs.push_back({.target = empty_blas.get(),
                                 .triangles = input,
                                 .preference = rhi::BuildPreference::FastTrace});
        } else {
            log::error("Renderer, leere BLAS: {}", !buffer ? buffer.error() : structure.error());
            active = false;
        }
    }
    if (active) {
        // BLAS dieses Bilds: verformte immer, sonst nach Vorrang bis zum Budget. Alle Bauten
        // eines Stapels teilen sich den Arbeitsspeicher in getrennten Bereichen; ist er voll,
        // beginnt ein neuer Stapel nach einer Barriere.
        constexpr u64 batch_bytes = u64{64} << 20U;
        const u64 alignment =
            std::max<u64>(device->capabilities().acceleration_scratch_alignment, 256);
        u64 used = 0;
        u64 needed = tlas_scratch;
        if (!blas_jobs.empty()) {
            // Die leere BLAS vorneweg.
            const rhi::AccelerationSizes sizes = device->blas_sizes(
                std::span{&blas_jobs.front().triangles, 1}, rhi::BuildPreference::FastTrace);
            used = sizes.scratch;
            needed = std::max(needed, used);
        }
        for (const BlasBuild& build : ray_table.take_builds(renderer.blas_budget)) {
            const rhi::BuildPreference preference = build.every_frame
                                                        ? rhi::BuildPreference::FastBuild
                                                        : rhi::BuildPreference::FastTrace;
            const rhi::AccelerationSizes sizes =
                device->blas_sizes(std::span{&build.triangles, 1}, preference);
            if (sizes.structure == 0) {
                ray_table.built(build.key, nullptr, 0);
                continue;
            }
            rhi::AccelerationStructure* target = ray_table.structure(build.key);
            std::unique_ptr<rhi::AccelerationStructure> fresh;
            if (target == nullptr || !build.every_frame || target->size() < sizes.structure) {
                auto created = device->create_acceleration_structure(rhi::AccelerationType::Bottom,
                                                                     sizes.structure);
                if (!created) {
                    log::error("Renderer, BLAS: {}", created.error());
                    ray_table.built(build.key, nullptr, 0);
                    continue;
                }
                fresh = *std::move(created);
                target = fresh.get();
            }
            u64 offset = align_up(used, alignment);
            bool barrier = false;
            if (used > 0 && offset + sizes.scratch > batch_bytes) {
                offset = 0;
                barrier = true;
            }
            used = offset + sizes.scratch;
            needed = std::max(needed, used);
            blas_jobs.push_back({.target = target,
                                 .triangles = build.triangles,
                                 .preference = preference,
                                 .scratch_offset = offset,
                                 .barrier = barrier});
            const u64 address = target->device_address();
            const u64 bytes = target->size();
            ray_table.built(build.key, std::move(fresh), address, bytes);
        }
        bool created = false;
        if (!grow_buffer(*device, ray_scratch, needed + alignment, rhi::MemoryUsage::Gpu,
                         "Arbeitsspeicher der Strukturen", created)) {
            blas_jobs.clear();
            active = false;
        }
    }
    // Einträge der Strahlen in den Puffer dieses Platzes: alle Plätze der Tabelle, frische Puffer
    // ganz (der Rest ist 0, keine BLAS).
    if (active) {
        bool created = false;
        if (!grow_buffer(*device, ray_record_buffers[slot],
                         u64{std::max(count, 1u)} * sizeof(GpuRayRecord),
                         rhi::MemoryUsage::CpuWrite, "Einträge der Strahlen", created)) {
            active = false;
        } else {
            rhi::Buffer& buffer = *ray_record_buffers[slot];
            const std::span<const GpuRayRecord> records = ray_table.records();
            std::vector<u32>& pending = ray_record_pending[slot];
            if (created || ray_record_all[slot] != 0) {
                std::vector<GpuRayRecord> all(buffer.size() / sizeof(GpuRayRecord));
                std::ranges::copy(records.first(std::min(records.size(), all.size())), all.begin());
                buffer.write(0, std::as_bytes(std::span{all}));
                ray_record_all[slot] = 0;
            } else {
                std::ranges::sort(pending);
                const auto last = std::ranges::unique(pending);
                pending.erase(last.begin(), last.end());
                for (usize i = 0; i < pending.size();) {
                    usize end = i + 1;
                    while (end < pending.size() && pending[end] == pending[end - 1] + 1) {
                        ++end;
                    }
                    const u32 first = pending[i];
                    if (first < records.size()) {
                        const usize run = std::min(end - i, records.size() - first);
                        buffer.write(u64{first} * sizeof(GpuRayRecord),
                                     std::as_bytes(records.subspan(first, run)));
                    }
                    i = end;
                }
            }
            pending.clear();
        }
    }
    if (!active) {
        // Ohne Raytracing: TLAS und Arbeitsspeicher freigeben; jeder Platz schreibt beim nächsten
        // Mal alle Einträge.
        tlas.reset();
        tlas_instances.reset();
        ray_scratch.reset();
        empty_blas.reset();
        empty_geometry.reset();
        tlas_capacity = 0;
        tlas_scratch = 0;
        blas_jobs.clear();
        std::ranges::fill(ray_record_all, u8{1});
        for (std::vector<u32>& pending : ray_record_pending) {
            pending.clear();
        }
    }
    ray_table.end_frame(frame_number);
    result.active = active;
    // Auch ohne Instanzen mindestens ein leerer Platz: Probes, Schatten und Verdeckung verfolgen
    // die TLAS in jedem Bild. Eine nie gebaute ist undefinierter Speicher, in der zweiten Szene
    // mit den Resten der ersten; das kostete auf der RTX 3060 Ti das Gerät (R7.2).
    result.instances = active ? std::max(count, 1u) : 0;
    result.distance = std::max(renderer.ray_distance, 1.0f);
    result.camera = math::extend(math::to_f32(origin - anchor_point), 0.0f);

    // Probes (DDGI) nur mit Raytracing.
    const bool probes_wanted =
        active && renderer.global_illumination && probe_trace && probe_update;
    if (probes_wanted && ensure_probes(probe_grid(renderer))) {
        const ProbeGridDesc& desc = *probe_desc;
        const std::vector<ProbeCascade> cascades = probe_cascades(desc, origin);
        const ProbeUpdate update = render::probe_update(desc, frame_number);
        detail::GpuProbes gpu{};
        gpu.counts[0] = desc.counts[0];
        gpu.counts[1] = desc.counts[1];
        gpu.counts[2] = desc.counts[2];
        gpu.counts[3] = static_cast<u32>(cascades.size());
        gpu.textures[0] = probe_irradiance->sampled_index();
        gpu.textures[1] = probe_distance->sampled_index();
        gpu.textures[2] = linear_clamp;
        gpu.storage[0] = probe_irradiance->storage_index();
        gpu.storage[1] = probe_distance->storage_index();
        gpu.update[0] = desc.rays;
        gpu.update[1] = std::max(desc.update_period, 1u);
        gpu.update[2] = update.phase;
        gpu.update[3] = update.count;
        // Anteil des alten Werts, Versätze in Abständen der Probes, Helligkeit.
        gpu.params = {0.9f, 0.2f, 0.3f, 1.0f};
        std::array<math::Vec4, 3> rotation = random_rotation(frame_number);
        // Versatz der geschichteten Richtungen (R6.7) im vierten Wert der Zeilen.
        const math::Vec2 strata = stratified_offset(frame_number);
        rotation[0].w = strata.x;
        rotation[1].w = strata.y;
        std::ranges::copy(rotation, std::begin(gpu.rotation));
        gpu.cells = probe_cells->device_address();
        for (usize k = 0; k < cascades.size(); ++k) {
            const ProbeCascade& cascade = cascades[k];
            gpu.cascades[k].origin = math::extend(math::to_f32(cascade.origin - origin),
                                                  static_cast<f32>(cascade.spacing));
            for (u32 axis = 0; axis < 3; ++axis) {
                gpu.cascades[k].cell[axis] = static_cast<i32>(cascade.cell[axis]);
            }
        }
        probe_buffers[slot]->write(0, std::as_bytes(std::span{&gpu, 1}));
        result.probes = true;
        result.probe_update = update;
        result.probe_rays = desc.rays;
        result.probe_address = probe_buffers[slot]->device_address();
        stats.probes = probes_per_cascade(desc) * static_cast<u32>(cascades.size());
        stats.probes_updated = update.count;
    } else if (!probes_wanted && probe_desc) {
        probe_desc.reset();
        probe_irradiance.reset();
        probe_distance.reset();
        probe_cells.reset();
        probe_rays.reset();
        probes_valid = false;
    }

    // Weiche Schatten ersetzen die Kaskaden nur, wenn die Sonne überhaupt Schatten wirft.
    result.shadows = active && sun_shadows && renderer.soft_shadows;
    // Verdeckung: per Strahl mit Raytracing, sonst im Bildraum.
    if (camera && renderer.ambient_occlusion && occlusion_apply) {
        if (active && occlusion_rays) {
            result.occlusion = 2;
            result.occlusion_samples = std::clamp(renderer.ao_rays, 1u, 16u);
        } else if (occlusion_screen) {
            result.occlusion = 1;
            result.occlusion_samples = std::clamp(renderer.ao_samples, 1u, 64u);
        }
        result.occlusion_radius = std::clamp(renderer.ao_radius, 0.05f, 10.0f);
        result.occlusion_strength = std::max(renderer.ao_strength, 0.0f);
    }
    // Denoiser (R6.7): für die Verdeckung und das indirekte Licht der Probes, nur mit Kamera.
    result.denoise = camera && renderer.denoise && denoise_filter != nullptr;
    result.denoise_indirect = result.denoise && result.probes;
    result.denoise_passes = std::clamp(renderer.denoise_passes, 1u, 5u);
    result.denoise_history = std::clamp(renderer.denoise_history, 1.0f, 256.0f);

    // In den Frame-Puffer: TLAS, Probes, Werte und Schalter. Die Weite der Schatten der Pflanzen
    // (ray_params.w) gilt auch ohne Raytracing (Prüfen der Meshlets, TD-70).
    struct RayTail {
        u64 tlas = 0;
        u64 probes = 0;
        math::Vec4 ray_params;
        u32 ray_options[4] = {};
        u64 ray_records = 0;
        u64 ray_instances = 0;
        u64 ray_materials = 0;
        u64 ray_reserved = 0;
    };
    // Danach folgen die Decals und Effekte (R6.8), die renderer.cpp schreibt.
    static_assert(sizeof(RayTail) == offsetof(GpuFrame, decals) - offsetof(GpuFrame, tlas));
    constexpr f32 degrees = 3.14159265358979f / 180.0f;
    const f32 reach = result.distance;
    RayTail tail{
        .tlas = result.active ? tlas->device_address() : 0,
        .probes = result.probes ? result.probe_address : 0,
        .ray_params = {std::tan(std::clamp(renderer.sun_angle, 0.0f, 20.0f) * 0.5f * degrees),
                       std::clamp(renderer.soft_shadow_distance, 1.0f, reach), reach,
                       renderer.vegetation_shadows},
        .ray_records = result.active ? ray_record_buffers[slot]->device_address() : 0,
        .ray_instances =
            result.active && driven[slot].instances ? driven[slot].instances->device_address() : 0,
        .ray_materials = result.active ? materials.address() : 0,
    };
    tail.ray_options[0] =
        (result.shadows ? frame_ray_shadows : 0u) | (result.probes ? frame_ray_probes : 0u) |
        (result.ambient_pass() ? frame_ambient_alpha : 0u) |
        (renderer.show_indirect ? frame_show_indirect : 0u) |
        (result.occlusion != 0 && renderer.show_occlusion ? frame_show_occlusion : 0u);
    // Rauschen der Strahlen wandert nur mit TAA über die Bilder (das glättet es); ohne TAA steht
    // es still, statt zu flimmern.
    tail.ray_options[1] = renderer.temporal_aa ? static_cast<u32>(frame_number) : 0u;
    // Strahlen je Pixel für weiche Schatten.
    tail.ray_options[2] = std::clamp(renderer.soft_shadow_rays, 1u, 16u);
    frame_buffer.write(offsetof(GpuFrame, tlas), std::as_bytes(std::span{&tail, 1}));

    const BlasStats& blas = ray_table.stats();
    stats.ray_tracing = result.active;
    stats.ray_instances = result.active ? blas.records : 0;
    stats.ray_stale = result.active ? blas.stale : 0;
    stats.blas_count = blas.structures;
    stats.blas_bytes = blas.bytes;
    stats.blas_builds = result.active ? blas.builds : 0;
    stats.blas_triangles = result.active ? blas.triangles_built : 0;
    stats.blas_pending = result.active ? blas.pending : 0;
    stats.soft_shadows = result.shadows;
    stats.ambient_occlusion = result.occlusion;
    return result;
}

void RendererCore::add_ray_pass(RenderGraph& graph, const FrameInfo& frame, usize slot) {
    const detail::RayFrame& rays = frame.rays;
    if (!rays.active || !tlas || !tlas_instances || !ray_scratch || !tlas_fill || !empty_blas ||
        !driven[slot].instances || !ray_record_buffers[slot]) {
        return;
    }
    const detail::TlasPush push{.instances = driven[slot].instances->device_address(),
                                .records = ray_record_buffers[slot]->device_address(),
                                .output = tlas_instances->device_address(),
                                .count = rays.instances,
                                .distance = rays.distance,
                                .camera = rays.camera,
                                .empty = empty_blas->device_address()};
    graph.add_pass(
        ray_pass_names[0], [](PassBuilder& pass) { pass.side_effect(); },
        [this, jobs = blas_jobs, push](PassContext& context) {
            rhi::CommandList& commands = context.commands;
            // Wartet auf das letzte Bild (Strahlen auf dieselben Strukturen) und auf Eingaben,
            // die Shader geschrieben haben (Skinning).
            commands.acceleration_barrier();
            for (const detail::BlasJob& job : jobs) {
                if (job.barrier) {
                    commands.acceleration_barrier();
                }
                commands.build_blas(*job.target, std::span{&job.triangles, 1}, job.preference,
                                    *ray_scratch, job.scratch_offset);
            }
            commands.bind_pipeline(*tlas_fill);
            commands.push_constants(std::as_bytes(std::span{&push, 1}));
            commands.dispatch(groups_for(push.count, 64));
            // Instanzen geschrieben, BLAS fertig, Arbeitsspeicher frei.
            commands.acceleration_barrier();
            commands.build_tlas(*tlas, *tlas_instances, 0, push.count, *ray_scratch, 0);
            commands.acceleration_barrier();
        });
}

RendererCore::ProbeHandles
RendererCore::add_probe_passes(RenderGraph& graph, const FrameInfo& frame, BufferHandle ambient) {
    ProbeHandles handles;
    const detail::RayFrame& rays = frame.rays;
    if (!rays.probes || !probe_irradiance || !probe_distance || !probe_cells || !probe_rays) {
        return handles;
    }
    const ResourceState initial =
        probes_valid ? ResourceState::ShaderRead : ResourceState::Undefined;
    handles.irradiance = graph.import_texture("Probes (Bestrahlung)", *probe_irradiance, initial,
                                              ResourceState::ShaderRead);
    handles.distance = graph.import_texture("Probes (Abstand)", *probe_distance, initial,
                                            ResourceState::ShaderRead);
    handles.cells = graph.import_buffer("Probes (Zellen)", *probe_cells, ResourceState::ShaderRead,
                                        ResourceState::ShaderRead);
    const BufferHandle ray_results = graph.import_buffer(
        "Probes (Treffer)", *probe_rays, ResourceState::Undefined, ResourceState::Undefined);
    const detail::ProbePush push{.frame = frame.frame_address,
                                 .rays = probe_rays->device_address(),
                                 .materials = materials.address(),
                                 .terrain_materials = frame.terrain_materials};
    const u32 count = rays.probe_update.count;
    const u64 threads = u64{count} * rays.probe_rays;
    const ProbeHandles h = handles;
    graph.add_pass(
        ray_pass_names[1],
        [&](PassBuilder& pass) {
            pass.read(h.irradiance, ResourceState::ShaderRead);
            pass.read(h.distance, ResourceState::ShaderRead);
            pass.read(h.cells, ResourceState::ShaderRead);
            if (ambient.valid()) {
                pass.read(ambient, ResourceState::ShaderRead);
            }
            pass.write(ray_results, ResourceState::ShaderWrite);
        },
        [this, push, threads](PassContext& context) {
            context.commands.bind_pipeline(*probe_trace);
            context.commands.push_constants(std::as_bytes(std::span{&push, 1}));
            context.commands.dispatch(groups_for(threads, 64));
        });
    graph.add_pass(
        ray_pass_names[2],
        [&](PassBuilder& pass) {
            pass.read(ray_results, ResourceState::ShaderRead);
            pass.write(h.irradiance, ResourceState::ShaderWrite);
            pass.write(h.distance, ResourceState::ShaderWrite);
            pass.write(h.cells, ResourceState::ShaderWrite);
        },
        [this, push, count](PassContext& context) {
            context.commands.bind_pipeline(*probe_update);
            context.commands.push_constants(std::as_bytes(std::span{&push, 1}));
            context.commands.dispatch(count);
        });
    probes_valid = true;
    return handles;
}

} // namespace ngine::render
