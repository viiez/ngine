module;

#include <algorithm>
#include <span>
#include <utility>

// Verdeckung des Umgebungslichts (R6.6, REND-12, ADR 0061): nach allem Undurchsichtigen aus der
// Tiefe, im Bildraum (SSAO) oder per Strahl (RTAO), dann im Bild und über Bilder geglättet auf den
// Anteil des Umgebungslichts im HDR-Bild aufgetragen (occlusion.slang). Seit R6.7 (ADR 0062)
// übernimmt das ein Denoiser (denoise.slang), der auch das indirekte Licht der Probes filtert.
// Durchsichtiges und Debug-Linien zeichnet der Vorwärts-Pass danach in das neue Bild.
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
    const bool occlusion = mode != 0 && compute != nullptr;
    // Denoiser (R6.7): ersetzt Glätten und Verlauf aus R6.6 und filtert auch das indirekte Licht.
    const bool denoise = frame.rays.denoise && denoise_motion && denoise_temporal && denoise_filter;
    if (!denoise) {
        denoise_history_valid = false;
        if (!occlusion || !occlusion_apply) {
            occlusion_history_valid = false;
            return hdr;
        }
    } else {
        occlusion_history_valid = false;
        if (!occlusion && !frame.rays.denoise_indirect) {
            denoise_history_valid = false;
            return hdr;
        }
    }
    const rhi::Extent2D extent = frame.extent;
    // Verdeckung und Tiefe entlang der Blickrichtung je Pixel (das Glätten liest beides).
    TextureHandle raw;
    const detail::OcclusionPush base{
        .frame = frame.frame_address,
        .size = {extent.width, extent.height},
        .radius = frame.rays.occlusion_radius,
        .strength = frame.rays.occlusion_strength,
        .samples = frame.rays.occlusion_samples,
    };
    if (occlusion) {
        raw = graph.create_texture("Verdeckung",
                                   {.extent = extent, .format = rhi::Format::RG16Float});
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
                context.commands.dispatch(groups_for(extent.width, 8),
                                          groups_for(extent.height, 8));
            });
    }
    if (denoise) {
        return add_denoise_passes(graph, frame, hdr, depth, motion, raw);
    }
    const TextureHandle result =
        graph.create_texture("HDR (verdeckt)", {.extent = extent, .format = detail::hdr_format});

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

bool RendererCore::ensure_denoise_history(rhi::Extent2D extent) {
    if (denoise_history_a[0] && denoise_history_extent.width == extent.width &&
        denoise_history_extent.height == extent.height) {
        return true;
    }
    for (auto* textures : {&denoise_history_a, &denoise_history_b}) {
        for (auto& texture : *textures) {
            // Alte Texturen gibt das Device frei, wenn die GPU fertig ist.
            auto created = device->create_texture(
                {.extent = extent,
                 .format = rhi::Format::RGBA16Float,
                 .usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::Storage});
            if (!created) {
                log::error("Renderer, Verlauf des Denoisers: {}", created.error());
                denoise_history_a = {};
                denoise_history_b = {};
                denoise_history_extent = {};
                denoise_history_valid = false;
                return false;
            }
            texture = *std::move(created);
        }
    }
    denoise_history_extent = extent;
    denoise_history_valid = false;
    return true;
}

TextureHandle RendererCore::add_denoise_passes(RenderGraph& graph, const FrameInfo& frame,
                                               TextureHandle hdr, TextureHandle depth,
                                               TextureHandle motion, TextureHandle raw) {
    const rhi::Extent2D extent = frame.extent;
    if (!ensure_denoise_history(extent)) {
        return hdr;
    }
    const rhi::Extent2D tiles_extent{groups_for(extent.width, detail::denoise_tile),
                                     groups_for(extent.height, detail::denoise_tile)};
    u32 flags = 0;
    if (raw.valid()) {
        flags |= detail::denoise_occlusion;
    }
    if (frame.rays.denoise_indirect) {
        flags |= detail::denoise_indirect;
    }
    const bool valid = denoise_history_valid;
    if (valid) {
        flags |= detail::denoise_valid;
    }
    const detail::DenoisePush base{
        .frame = frame.frame_address,
        .size = {extent.width, extent.height},
        .flags = flags,
        .max_history = std::clamp(frame.rays.denoise_history, 1.0f, 256.0f),
        .strength = frame.rays.occlusion_strength,
        .tile_size = {tiles_extent.width, tiles_extent.height},
    };

    // Bewegung je Kachel.
    const TextureHandle tiles = graph.create_texture(
        "Bewegung je Kachel", {.extent = tiles_extent, .format = rhi::Format::RG16Float});
    graph.add_pass(
        denoise_pass_names[0],
        [&](PassBuilder& pass) {
            pass.read(depth, ResourceState::ShaderRead);
            pass.read(motion, ResourceState::ShaderRead);
            pass.write(tiles, ResourceState::ShaderWrite);
        },
        [this, base, depth, motion, tiles, tiles_extent](PassContext& context) {
            detail::DenoisePush push = base;
            push.depth = context.texture(depth).sampled_index();
            push.motion = context.texture(motion).sampled_index();
            push.target = context.texture(tiles).storage_index();
            context.commands.bind_pipeline(*denoise_motion);
            context.commands.push_constants(std::as_bytes(std::span{&push, 1}));
            context.commands.dispatch(groups_for(tiles_extent.width, 8),
                                      groups_for(tiles_extent.height, 8));
        });

    // Verlauf: in den einen Satz schreiben, den anderen vom letzten Bild lesen.
    const u32 current = denoise_history_next;
    const u32 previous = 1 - current;
    denoise_history_next = previous;
    denoise_history_valid = true;
    const TextureHandle target_a =
        graph.import_texture("Verlauf des Denoisers A", *denoise_history_a[current],
                             ResourceState::Undefined, ResourceState::ShaderRead);
    const TextureHandle target_b =
        graph.import_texture("Verlauf des Denoisers B", *denoise_history_b[current],
                             ResourceState::Undefined, ResourceState::ShaderRead);
    TextureHandle before_a;
    TextureHandle before_b;
    if (valid) {
        before_a =
            graph.import_texture("Verlauf des Denoisers A (letzter)", *denoise_history_a[previous],
                                 ResourceState::ShaderRead, ResourceState::ShaderRead);
        before_b =
            graph.import_texture("Verlauf des Denoisers B (letzter)", *denoise_history_b[previous],
                                 ResourceState::ShaderRead, ResourceState::ShaderRead);
    }
    const auto signal_desc =
        TransientTextureDesc{.extent = extent, .format = rhi::Format::RGBA16Float};
    TextureHandle signal = graph.create_texture("Signal des Denoisers", signal_desc);
    graph.add_pass(
        denoise_pass_names[1],
        [&](PassBuilder& pass) {
            pass.read(depth, ResourceState::ShaderRead);
            pass.read(motion, ResourceState::ShaderRead);
            pass.read(tiles, ResourceState::ShaderRead);
            if (raw.valid()) {
                pass.read(raw, ResourceState::ShaderRead);
            }
            if (valid) {
                pass.read(before_a, ResourceState::ShaderRead);
                pass.read(before_b, ResourceState::ShaderRead);
            }
            pass.write(signal, ResourceState::ShaderWrite);
            pass.write(target_a, ResourceState::ShaderWrite);
            pass.write(target_b, ResourceState::ShaderWrite);
        },
        [this, base, depth, motion, tiles, raw, valid, before_a, before_b, signal, target_a,
         target_b, extent](PassContext& context) {
            detail::DenoisePush push = base;
            push.depth = context.texture(depth).sampled_index();
            push.motion = context.texture(motion).sampled_index();
            push.tiles = context.texture(tiles).sampled_index();
            if (raw.valid()) {
                push.occlusion = context.texture(raw).sampled_index();
            }
            if (valid) {
                push.history_a = context.texture(before_a).sampled_index();
                push.history_b = context.texture(before_b).sampled_index();
            }
            push.target = context.texture(signal).storage_index();
            push.target_a = context.texture(target_a).storage_index();
            push.target_b = context.texture(target_b).storage_index();
            context.commands.bind_pipeline(*denoise_temporal);
            context.commands.push_constants(std::as_bytes(std::span{&push, 1}));
            context.commands.dispatch(groups_for(extent.width, 8), groups_for(extent.height, 8));
        });

    // Filter im Bild mit wachsendem Abstand; die letzte Stufe trägt auf das HDR-Bild auf.
    const u32 passes = std::clamp(frame.rays.denoise_passes, 1u, 5u);
    const TextureHandle result =
        graph.create_texture("HDR (entrauscht)", {.extent = extent, .format = detail::hdr_format});
    for (u32 i = 0; i < passes; ++i) {
        const bool last = i + 1 == passes;
        const TextureHandle source = signal;
        const TextureHandle target =
            last ? result : graph.create_texture("Signal des Denoisers", signal_desc);
        const u32 step = 1u << i;
        graph.add_pass(
            denoise_pass_names[2],
            [&](PassBuilder& pass) {
                pass.read(source, ResourceState::ShaderRead);
                pass.read(target_a, ResourceState::ShaderRead);
                pass.read(target_b, ResourceState::ShaderRead);
                if (last) {
                    pass.read(hdr, ResourceState::ShaderRead);
                    pass.read(motion, ResourceState::ShaderRead);
                }
                pass.write(target, ResourceState::ShaderWrite);
            },
            [this, base, source, target, target_a, target_b, hdr, motion, last, step,
             extent](PassContext& context) {
                detail::DenoisePush push = base;
                push.source = context.texture(source).sampled_index();
                push.history_a = context.texture(target_a).sampled_index();
                push.geometry = context.texture(target_b).sampled_index();
                push.target = context.texture(target).storage_index();
                push.step = step;
                if (last) {
                    push.hdr = context.texture(hdr).sampled_index();
                    push.motion = context.texture(motion).sampled_index();
                    push.flags |= detail::denoise_apply;
                }
                context.commands.bind_pipeline(*denoise_filter);
                context.commands.push_constants(std::as_bytes(std::span{&push, 1}));
                context.commands.dispatch(groups_for(extent.width, 8),
                                          groups_for(extent.height, 8));
            });
        signal = target;
    }
    stats.denoised = true;
    return result;
}

} // namespace ngine::render
