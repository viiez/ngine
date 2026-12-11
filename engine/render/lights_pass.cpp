module;

#include <cstddef>
#include <span>

// Lichter im Dunkeln (R6.3, ADR 0058): Bitmasken der Lichter je Zelle des Froxel-Gitters
// (clusters.slang) und Atlas der Schatten für Spot- und Punktlichter. Was in welche Kachel kommt,
// legt Renderer::add_passes() fest (local_tiles).
module ngine.render;

import ngine.core;
import ngine.math;
import ngine.rhi;
import :renderer_detail;

namespace ngine::render {

using detail::FrameInfo;
using rhi::ResourceState;

BufferHandle RendererCore::add_cluster_pass(RenderGraph& graph, const FrameInfo& frame,
                                            usize slot) {
    const BufferHandle masks = graph.import_buffer(
        "Zellen", *cluster_buffers[slot], ResourceState::Undefined, ResourceState::Undefined);
    if (frame.cluster_count == 0) {
        return masks;
    }
    graph.add_pass(
        "Lichter einsortieren",
        [&](PassBuilder& pass) { pass.write(masks, ResourceState::ShaderWrite); },
        [this, frame](PassContext& context) {
            context.commands.bind_pipeline(*cluster);
            context.commands.push_constants(std::as_bytes(std::span{&frame.clusters, 1}));
            context.commands.dispatch((frame.cluster_count + 63) / 64);
        });
    return masks;
}

TextureHandle RendererCore::add_local_shadow_pass(RenderGraph& graph, const FrameInfo& frame,
                                                  const DrivenHandles& handles) {
    if (local_tiles.empty() || frame.atlas_resolution == 0) {
        return {};
    }
    const u32 resolution = frame.atlas_resolution;
    const TextureHandle atlas = graph.create_texture(
        "Schattenatlas", {.extent = {resolution, resolution}, .format = detail::depth_format});
    graph.add_pass(
        "Schatten (Lichter)",
        [&](PassBuilder& pass) {
            pass.write(atlas, ResourceState::DepthTarget);
            if (handles.counters.valid()) {
                if (frame.mesh_shaders) {
                    pass.write(handles.counters, ResourceState::ShaderWrite);
                } else {
                    pass.read(handles.commands, ResourceState::IndirectRead);
                    pass.read(handles.counters, ResourceState::IndirectRead);
                }
            }
        },
        [this, atlas, frame, handles](PassContext& context) {
            context.commands.begin_rendering(
                {.depth = &context.texture(atlas), .clear_depth = 1.0f});
            const rhi::Buffer* commands =
                handles.commands.valid() ? &context.buffer(handles.commands) : nullptr;
            const rhi::Buffer* counters =
                handles.counters.valid() ? &context.buffer(handles.counters) : nullptr;
            // Jede Kachel mit eigenem Scissor; die Matrix der Kachel bildet schon in sie ab.
            for (const detail::LocalShadowTile& tile : local_tiles) {
                context.commands.set_scissor({.x = static_cast<i32>(tile.tile.x),
                                              .y = static_cast<i32>(tile.tile.y),
                                              .width = tile.tile.size,
                                              .height = tile.tile.size});
                draw_job(context.commands, frame, static_cast<detail::Job>(tile.job),
                         shadow_pipelines(frame.mesh_shaders), tile.view, commands, counters);
            }
            context.commands.end_rendering();
        });
    stats.local_shadow_draws +=
        job_draw_calls(frame.mesh_shaders) * static_cast<u32>(local_tiles.size());
    return atlas;
}

} // namespace ngine::render
