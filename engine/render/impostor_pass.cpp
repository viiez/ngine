module;

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

// Impostors ferner Pflanzen (R6.7, REND-20, TD-77, ADR 0062): Atlas je Art beim Anlegen einer
// Pflanzentabelle (impostors.cpp), Pflanzen je Chunk in einem Puffer, der nur mit einer neuen
// Fassung des Chunks neu entsteht, und ein Draw je Chunk in der Ferne (impostor.slang). Der
// Vertex-Shader wirft Pflanzen außerhalb ihrer Weite weg; zum Netz hin blenden beide über das
// Rauschen des TAA ineinander.
module ngine.render;

import ngine.core;
import ngine.math;
import ngine.rhi;
import ngine.asset;
import ngine.voxel;
import ngine.world;
import :renderer_detail;

namespace ngine::render {

using math::DVec3;
using math::Vec3;
using math::Vec4;

namespace {

// Puffer von Chunks, die so viele Frames niemand zeichnete, gibt der Renderer frei.
constexpr u64 impostor_chunk_lifetime = 120;

asset::Image atlas_image(const ImpostorAtlas& atlas, const std::vector<u8>& pixels) {
    asset::Image image{.name = "Impostor", .width = atlas.size(), .height = atlas.size()};
    image.pixels.resize(pixels.size());
    std::ranges::transform(pixels, image.pixels.begin(), [](u8 v) { return std::byte{v}; });
    return image;
}

} // namespace

void RendererCore::create_impostor(detail::PlantKindGpu& kind, const PlantModel& model,
                                   const world::VegetationKind& desc) {
    std::vector<ImpostorPart> parts;
    if (!model.trunk.indices.empty()) {
        parts.push_back({.vertices = model.trunk.vertices,
                         .indices = model.trunk.indices,
                         .color = desc.trunk_color});
    }
    parts.push_back(
        {.vertices = model.crown.vertices, .indices = model.crown.indices, .color = desc.color});
    const ImpostorAtlas atlas = bake_impostor(parts);
    if (atlas.radius <= 0.0f) {
        return;
    }
    auto albedo = materials.add_texture(atlas_image(atlas, atlas.albedo), true);
    auto normal = materials.add_texture(atlas_image(atlas, atlas.normal), false);
    if (!albedo || !normal) {
        log::error("Renderer, Impostor „{}“: {}", desc.name,
                   !albedo ? albedo.error() : normal.error());
        if (albedo) {
            materials.remove_texture(*albedo);
        }
        if (normal) {
            materials.remove_texture(*normal);
        }
        return;
    }
    kind.impostor_albedo = *albedo;
    kind.impostor_normal = *normal;
    kind.impostor_frames = atlas.frames;
    kind.impostor_sphere = math::extend(atlas.center, atlas.radius);
}

void RendererCore::release_impostors(detail::PlantSet& set) {
    for (detail::PlantKindGpu& kind : set.kinds) {
        if (kind.impostor_albedo) {
            materials.remove_texture(*kind.impostor_albedo);
        }
        if (kind.impostor_normal) {
            materials.remove_texture(*kind.impostor_normal);
        }
        kind.impostor_albedo.reset();
        kind.impostor_normal.reset();
    }
}

void RendererCore::collect_impostor_chunk(u64 block, u64 version, const detail::DrawnChunk& drawn,
                                          const detail::PlantSet& set, DVec3 origin, f32 density,
                                          u64 kinds) {
    detail::ImpostorChunk& chunk = impostor_chunks[block];
    chunk.last_used = frame_number;
    if (!chunk.plants || chunk.version != version) {
        std::vector<detail::GpuImpostorPlant> plants;
        const world::VegetationTable& table = set.table;
        for (const voxel::Plant& plant : drawn.gpu->plants) {
            if (plant.kind >= table.kinds.size() || plant.kind >= set.kinds.size() ||
                plant.rank >= density || !set.kinds[plant.kind].impostor_albedo ||
                table.kinds[plant.kind].model != 0) {
                continue;
            }
            const DVec3 position =
                drawn.base + DVec3{plant.x, plant.y, plant.z} * voxel::voxel_size;
            plants.push_back(
                {.position = math::extend(math::to_f32(position - origin), plant.scale),
                 .yaw_cos = std::cos(plant.yaw),
                 .yaw_sin = std::sin(plant.yaw),
                 .kind = plant.kind});
        }
        chunk.version = version;
        chunk.count = static_cast<u32>(plants.size());
        chunk.plants.reset();
        if (!plants.empty()) {
            // Der alte Puffer wird erst freigegeben, wenn die GPU fertig ist (Löschliste).
            auto buffer = device->create_buffer({.size = plants.size() * sizeof(plants[0]),
                                                 .usage = rhi::BufferUsage::Storage,
                                                 .memory = rhi::MemoryUsage::CpuWrite});
            if (!buffer) {
                log::error("Renderer, Puffer der Impostors: {}", buffer.error());
                chunk.count = 0;
                return;
            }
            (*buffer)->write(0, std::as_bytes(std::span{plants}));
            chunk.plants = *std::move(buffer);
        }
    }
    if (chunk.count == 0 || !chunk.plants) {
        return;
    }
    impostor_draws.push_back(
        {.plants = chunk.plants->device_address(), .kinds = kinds, .count = chunk.count});
    ++stats.impostor_chunks;
    stats.impostor_plants += chunk.count;
}

u64 RendererCore::write_impostor_kinds(const Renderer& renderer, usize slot) {
    std::erase_if(impostor_chunks, [&](const auto& entry) {
        return entry.second.last_used + impostor_chunk_lifetime < frame_number;
    });
    std::array<detail::GpuImpostorKind, detail::max_plant_sets * detail::max_plant_kinds> kinds{};
    const f32 distance = std::max(renderer.vegetation_distance, 0.0f);
    const f32 near_end = std::max(renderer.impostor_distance, 0.0f);
    for (usize s = 0; s < plant_sets.size(); ++s) {
        const detail::PlantSet& set = plant_sets[s];
        for (usize k = 0; k < set.kinds.size() && k < detail::max_plant_kinds; ++k) {
            const detail::PlantKindGpu& kind = set.kinds[k];
            if (!kind.impostor_albedo || !kind.impostor_normal || k >= set.table.kinds.size()) {
                continue;
            }
            const f32 end = plant_distance(set.table.kinds[k], distance);
            detail::GpuImpostorKind& gpu = kinds[s * detail::max_plant_kinds + k];
            gpu.sphere = kind.impostor_sphere;
            gpu.textures[0] = *kind.impostor_albedo;
            gpu.textures[1] = *kind.impostor_normal;
            gpu.textures[2] = kind.impostor_frames;
            gpu.textures[3] = linear_clamp;
            gpu.fade[0] = near_end * impostor_blend;
            gpu.fade[1] = near_end;
            gpu.fade[2] = end * 0.8f;
            gpu.fade[3] = end;
        }
    }
    rhi::Buffer& buffer = *impostor_kind_buffers[slot];
    buffer.write(0, std::as_bytes(std::span{kinds}));
    return buffer.device_address();
}

void RendererCore::draw_impostors(rhi::CommandList& commands, const detail::FrameInfo& frame) {
    if (impostor_draws.empty() || !impostor) {
        return;
    }
    commands.bind_pipeline(*impostor);
    for (const detail::ImpostorPush& draw : impostor_draws) {
        detail::ImpostorPush push = draw;
        push.frame = frame.frame_address;
        commands.push_constants(std::as_bytes(std::span{&push, 1}));
        commands.draw(6, push.count);
    }
}

} // namespace ngine::render
