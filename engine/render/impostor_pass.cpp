module;

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <span>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

// Impostors ferner Pflanzen (R6.7, REND-20, TD-77, ADR 0062): Atlas je Art, gebacken im
// Hintergrund, sobald die Art Impostors braucht (impostors.cpp, Job im JobSystem der Ressourcen),
// und im Hintergrund hochgeladen; Pflanzen je Chunk in einem Puffer, der nur mit einer neuen
// Fassung des Chunks neu entsteht, und ein Draw je Chunk in der Ferne (impostor.slang). Der
// Vertex-Shader wirft Pflanzen außerhalb ihrer Weite weg; zum Netz hin blenden beide über das
// Rauschen des TAA ineinander.
module ngine.render;

import ngine.core;
import ngine.math;
import ngine.rhi;
import ngine.asset;
import ngine.jobs;
import ngine.voxel;
import ngine.world;
import ngine.terrain;
import :renderer_detail;

namespace ngine::render {

using math::DVec3;
using math::Vec3;
using math::Vec4;

namespace {

// Puffer von Chunks, die so viele Frames niemand zeichnete, gibt der Renderer frei.
constexpr u64 impostor_chunk_lifetime = 120;

asset::Image atlas_image(u32 size, const std::vector<u8>& pixels) {
    asset::Image image{.name = "Impostor", .width = size, .height = size};
    image.pixels.resize(pixels.size());
    std::ranges::transform(pixels, image.pixels.begin(), [](u8 v) { return std::byte{v}; });
    return image;
}

// Startet function als Hintergrundjob, ohne JobSystem gleich hier.
template <typename F>
void run_job(jobs::JobSystem* jobs, F&& function) {
    if (jobs != nullptr) {
        jobs->run_background(std::forward<F>(function));
    } else {
        function();
    }
}

// Mip-Kette einer der beiden Texturen; die letzte meldet den Atlas als fertig.
void bake_chain(detail::ImpostorBake& bake, bool albedo) {
    const u32 size = bake.atlas.size();
    std::vector<u8>& source = albedo ? bake.atlas.albedo : bake.atlas.normal;
    (albedo ? bake.albedo : bake.normal) =
        asset::mip_chain(atlas_image(size, source), albedo, bake.levels);
    source = {};
    if (bake.chains_left.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        bake.baked.store(true, std::memory_order_release);
    }
}

// Eine Ansicht; die letzte startet die Mip-Ketten.
void bake_view(jobs::JobSystem* jobs, const std::shared_ptr<detail::ImpostorBake>& bake, u32 view) {
    bake_impostor_view(bake->atlas, bake->parts, view);
    if (bake->views_left.fetch_sub(1, std::memory_order_acq_rel) != 1) {
        return;
    }
    const u32 size = bake->atlas.size();
    bake->levels = rhi::full_mip_count({size, size});
    bake->chains_left.store(2, std::memory_order_relaxed);
    run_job(jobs, [bake] { bake_chain(*bake, true); });
    run_job(jobs, [bake] { bake_chain(*bake, false); });
}

// Form bauen, Atlas anlegen, je Ansicht einen Job starten. Fasst nur bake an (eigene Kopie der
// Art), nie den Renderer.
void bake_start(jobs::JobSystem* jobs, const std::shared_ptr<detail::ImpostorBake>& bake) {
    bake->model = build_plant_model(bake->desc);
    if (!bake->model.trunk.indices.empty()) {
        bake->parts.push_back({.vertices = bake->model.trunk.vertices,
                               .indices = bake->model.trunk.indices,
                               .color = bake->desc.trunk_color});
    }
    bake->parts.push_back({.vertices = bake->model.crown.vertices,
                           .indices = bake->model.crown.indices,
                           .color = bake->desc.color});
    bake->atlas = begin_impostor(bake->parts);
    const u32 views = bake->atlas.frames * bake->atlas.frames;
    if (bake->atlas.radius <= 0.0f || views == 0) {
        // Nichts zu sehen: fertig ohne Texturen, der Renderer versucht es nicht noch einmal.
        bake->baked.store(true, std::memory_order_release);
        return;
    }
    bake->views_left.store(views, std::memory_order_relaxed);
    for (u32 view = 0; view < views; ++view) {
        run_job(jobs, [jobs, bake, view] { bake_view(jobs, bake, view); });
    }
}

} // namespace

void RendererCore::update_impostors(bool wanted, f32 impostor_end, f32 distance) {
    jobs::JobSystem* jobs = resources != nullptr ? resources->jobs() : nullptr;
    // Ohne Worker liefen Jobs erst beim Warten: dann lieber gleich hier backen.
    if (jobs != nullptr && jobs->worker_count() == 0) {
        jobs = nullptr;
    }
    for (detail::PlantSet& set : plant_sets) {
        for (usize k = 0; k < set.kinds.size() && k < set.table.kinds.size(); ++k) {
            detail::PlantKindGpu& kind = set.kinds[k];
            const terrain::VegetationKind& desc = set.table.kinds[k];
            if (!kind.impostor_albedo && !kind.impostor_bake && !kind.impostor_failed &&
                desc.model == 0 && wanted && impostor_end < plant_distance(desc, distance)) {
                // Erst backen, wenn die Art ab impostor_end als Impostor erscheinen soll (nicht
                // mit --no-impostors, ohne Vegetation oder wenn ihre Weite davor endet). Der Job
                // hält den Auftrag selbst, auch wenn die Tabelle vorher wegfällt.
                auto bake = std::make_shared<detail::ImpostorBake>();
                bake->desc = desc;
                run_job(jobs, [jobs, bake] { bake_start(jobs, bake); });
                kind.impostor_bake = std::move(bake);
            }
            if (kind.impostor_bake) {
                finish_impostor(kind, desc);
            }
            if (kind.impostor_albedo) {
                ++stats.impostor_atlases;
            } else if (kind.impostor_bake) {
                ++stats.impostor_baking;
            }
        }
    }
}

void RendererCore::finish_impostor(detail::PlantKindGpu& kind,
                                   const terrain::VegetationKind& desc) {
    detail::ImpostorBake& bake = *kind.impostor_bake;
    if (!bake.baked.load(std::memory_order_acquire)) {
        return;
    }
    const auto fail = [&](std::string_view error) {
        if (!error.empty()) {
            log::error("Renderer, impostor '{}': {}", desc.name, error);
        }
        kind.impostor_failed = true;
        kind.impostor_bake.reset();
    };
    if (!bake.albedo_texture) {
        // Fertig gebacken: beide Texturen im Hintergrund hochladen (ein Ticket für beide).
        if (bake.albedo.empty() || bake.normal.empty()) {
            fail({});
            return;
        }
        const u32 size = bake.atlas.size();
        rhi::UploadTicket ticket;
        auto albedo = materials.add_texture_async({size, size}, rhi::Format::RGBA8Srgb, bake.levels,
                                                  bake.albedo, ticket);
        if (!albedo) {
            fail(albedo.error());
            return;
        }
        auto normal = materials.add_texture_async({size, size}, rhi::Format::RGBA8Unorm,
                                                  bake.levels, bake.normal, ticket);
        if (!normal) {
            materials.remove_texture(*albedo);
            fail(normal.error());
            return;
        }
        bake.albedo_texture = *albedo;
        bake.normal_texture = *normal;
        bake.ticket = ticket;
        bake.albedo = {};
        bake.normal = {};
    }
    if (!device->upload_done(bake.ticket)) {
        return;
    }
    // Hochgeladen: ab jetzt zeichnet die Art in der Ferne Impostors.
    kind.impostor_albedo = bake.albedo_texture;
    kind.impostor_normal = bake.normal_texture;
    kind.impostor_frames = bake.atlas.frames;
    kind.impostor_sphere = math::extend(bake.atlas.center, bake.atlas.radius);
    kind.impostor_bake.reset();
}

void RendererCore::release_impostors(detail::PlantSet& set) {
    for (detail::PlantKindGpu& kind : set.kinds) {
        // Texturen, deren Upload noch läuft, gehören noch dem Auftrag; die Löschliste wartet auch
        // auf die Kopien im Hintergrund. Ein Job, der noch backt, endet für sich allein.
        if (kind.impostor_bake) {
            if (kind.impostor_bake->albedo_texture) {
                kind.impostor_albedo = kind.impostor_bake->albedo_texture;
                kind.impostor_normal = kind.impostor_bake->normal_texture;
            }
            kind.impostor_bake.reset();
        }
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
        const terrain::VegetationTable& table = set.table;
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
                log::error("Renderer, impostor buffer: {}", buffer.error());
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
