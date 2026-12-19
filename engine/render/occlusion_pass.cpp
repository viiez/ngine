module;

#include <span>
#include <utility>

// Verdeckung des Umgebungslichts (R6.6, REND-12, ADR 0061): nach allem Undurchsichtigen aus der
// Tiefe, im Bildraum (SSAO) oder per Strahl (RTAO), dann im Bild und über Bilder geglättet auf den
// Anteil des Umgebungslichts im HDR-Bild aufgetragen (occlusion.slang). Durchsichtiges und
// Debug-Linien zeichnet der Vorwärts-Pass danach in das neue Bild.
module ngine.render;

import ngine.core;
import ngine.rhi;
import :renderer_detail;

namespace ngine::render {

using detail::FrameInfo;
using rhi::ResourceState;

namespace {

u32 groups_for(u32 size, u32 group) {
    return (size + group - 1) / group;
}

} // namespace

bool RendererCore::ensure_occlusion_history(rhi::Extent2D extent) {
    if (occlusion_history[0] && occlusion_history_extent.width == extent.width &&
        occlusion_history_extent.height == extent.height) {
        return true;
    }
    for (auto& texture : occlusion_history) {
        // Alte Texturen gibt das Device frei, wenn die GPU fertig ist.
        auto created = device->create_texture(
            {.extent = extent,
             .format = rhi::Format::RG16Float,
             .usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::Storage});
        if (!created) {
            log::error("Renderer, Verlauf der Verdeckung: {}", created.error());
            occlusion_history = {};
            occlusion_history_extent = {};
            occlusion_history_valid = false;
            return false;
        }
        texture = *std::move(created);
    }
    occlusion_history_extent = extent;
    occlusion_history_valid = false;
    return true;
}

TextureHandle RendererCore::add_occlusion_passes(RenderGraph& graph, const FrameInfo& frame,
                                                 TextureHandle hdr, TextureHandle depth,
                                                 TextureHandle motion) {
    const u32 mode = frame.rays.occlusion;
    const rhi::Pipeline* compute = mode == 2 ? occlusion_rays.get() : occlusion_screen.get();
    if (mode == 0 || compute == nullptr || !occlusion_apply) {
        occlusion_history_valid = false;
        return hdr;
    }
    const rhi::Extent2D extent = frame.extent;
    // Verdeckung und Tiefe entlang der Blickrichtung je Pixel (das Glätten liest beides).
    const TextureHandle raw =
        graph.create_texture("Verdeckung", {.extent = extent, .format = rhi::Format::RG16Float});
    const TextureHandle result =
        graph.create_texture("HDR (verdeckt)", {.extent = extent, .format = detail::hdr_format});
    const detail::OcclusionPush base{
        .frame = frame.frame_address,
        .size = {extent.width, extent.height},
        .radius = frame.rays.occlusion_radius,
        .strength = frame.rays.occlusion_strength,
        .samples = frame.rays.occlusion_samples,
    };
    graph.add_pass(
        mode == 2 ? ray_pass_names[3] : ray_pass_names[4],
        [&](PassBuilder& pass) {
            pass.read(depth, ResourceState::ShaderRead);
            pass.write(raw, ResourceState::ShaderWrite);
        },
        [compute, base, depth, raw, extent](PassContext& context) {
            detail::OcclusionPush push = base;
            push.depth = context.texture(depth).sampled_index();
            push.target = context.texture(raw).storage_index();
            context.commands.bind_pipeline(*compute);
            context.commands.push_constants(std::as_bytes(std::span{&push, 1}));
            context.commands.dispatch(groups_for(extent.width, 8), groups_for(extent.height, 8));
        });

    // Verlauf über Bilder (TD-85): in den einen schreiben, den anderen vom letzten Bild lesen.
    TextureHandle history_target;
    TextureHandle history_before;
    const bool keep_history = ensure_occlusion_history(extent);
    const bool valid = keep_history && occlusion_history_valid;
    if (keep_history) {
        const u32 current = occlusion_history_next;
        const u32 previous = 1 - current;
        history_target = graph.import_texture("Verlauf der Verdeckung", *occlusion_history[current],
                                              ResourceState::Undefined, ResourceState::ShaderRead);
        if (valid) {
            history_before = graph.import_texture(
                "Verlauf der Verdeckung (letzter)", *occlusion_history[previous],
                ResourceState::ShaderRead, ResourceState::ShaderRead);
        }
        occlusion_history_next = previous;
    }
    occlusion_history_valid = keep_history;

    graph.add_pass(
        ray_pass_names[5],
        [&](PassBuilder& pass) {
            pass.read(depth, ResourceState::ShaderRead);
            pass.read(hdr, ResourceState::ShaderRead);
            pass.read(raw, ResourceState::ShaderRead);
            if (keep_history) {
                pass.read(motion, ResourceState::ShaderRead);
                pass.write(history_target, ResourceState::ShaderWrite);
            }
            if (valid) {
                pass.read(history_before, ResourceState::ShaderRead);
            }
            pass.write(result, ResourceState::ShaderWrite);
        },
        [this, base, depth, hdr, raw, result, extent, motion, keep_history, valid, history_target,
         history_before](PassContext& context) {
            detail::OcclusionPush push = base;
            push.depth = context.texture(depth).sampled_index();
            push.source = context.texture(hdr).sampled_index();
            push.occlusion = context.texture(raw).sampled_index();
            push.target = context.texture(result).storage_index();
            if (keep_history) {
                push.motion = context.texture(motion).sampled_index();
                push.history_target = context.texture(history_target).storage_index();
                push.history_flags |= 2u;
            }
            if (valid) {
                push.history = context.texture(history_before).sampled_index();
                push.history_flags |= 1u;
            }
            context.commands.bind_pipeline(*occlusion_apply);
            context.commands.push_constants(std::as_bytes(std::span{&push, 1}));
            context.commands.dispatch(groups_for(extent.width, 8), groups_for(extent.height, 8));
        });
    return result;
}

} // namespace ngine::render
