module;

#include <span>

// Verdeckung des Umgebungslichts (R6.6, REND-12, ADR 0061): nach allem Undurchsichtigen aus der
// Tiefe, im Bildraum (SSAO) oder per Strahl (RTAO), dann geglättet auf den Anteil des
// Umgebungslichts im HDR-Bild aufgetragen (occlusion.slang). Durchsichtiges und Debug-Linien
// zeichnet der Vorwärts-Pass danach in das neue Bild.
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

TextureHandle RendererCore::add_occlusion_passes(RenderGraph& graph, const FrameInfo& frame,
                                                 TextureHandle hdr, TextureHandle depth) {
    const u32 mode = frame.rays.occlusion;
    const rhi::Pipeline* compute = mode == 2 ? occlusion_rays.get() : occlusion_screen.get();
    if (mode == 0 || compute == nullptr || !occlusion_apply) {
        return hdr;
    }
    const rhi::Extent2D extent = frame.extent;
    const TextureHandle raw = graph.create_texture(
        "Verdeckung", {.extent = extent, .format = rhi::Format::R32Float});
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
        mode == 2 ? "Verdeckung (Strahlen)" : "Verdeckung (Bildraum)",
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
    graph.add_pass(
        "Verdeckung auftragen",
        [&](PassBuilder& pass) {
            pass.read(depth, ResourceState::ShaderRead);
            pass.read(hdr, ResourceState::ShaderRead);
            pass.read(raw, ResourceState::ShaderRead);
            pass.write(result, ResourceState::ShaderWrite);
        },
        [this, base, depth, hdr, raw, result, extent](PassContext& context) {
            detail::OcclusionPush push = base;
            push.depth = context.texture(depth).sampled_index();
            push.source = context.texture(hdr).sampled_index();
            push.occlusion = context.texture(raw).sampled_index();
            push.target = context.texture(result).storage_index();
            context.commands.bind_pipeline(*occlusion_apply);
            context.commands.push_constants(std::as_bytes(std::span{&push, 1}));
            context.commands.dispatch(groups_for(extent.width, 8), groups_for(extent.height, 8));
        });
    return result;
}

} // namespace ngine::render
