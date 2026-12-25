module;

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

// Passes des Renderers (TD-36): Schattenkarten der Sonne, Vorwärts-Pass in ein HDR-Ziel (seit R3.5
// in zwei Phasen mit Hi-Z dazwischen, seit R6.3 mit Atlas und Zellen der lokalen Lichter) und der
// ID-Puffer für die Auswahl per Klick.
module ngine.render;

import ngine.core;
import ngine.math;
import ngine.rhi;
import :renderer_detail;

namespace ngine::render {

using detail::depth_format;
using detail::FrameInfo;
using detail::hdr_format;
using detail::id_format;
using detail::motion_format;
using rhi::ResourceState;

namespace {

// Was ein Pass mit Gruppen von Meshlets im Graph benutzt: im Mesh-Shader-Pfad schreibt der
// Task-Shader die Statistik und liest das Hi-Z, im Rückfallpfad liest der Draw Befehle und Zähler.
void use_driven(PassBuilder& pass, const FrameInfo& frame,
                const RendererCore::DrivenHandles& handles,
                std::span<const TextureHandle> hiz_reads) {
    if (!handles.counters.valid()) {
        return;
    }
    if (frame.mesh_shaders) {
        pass.write(handles.counters, ResourceState::ShaderWrite);
        for (const TextureHandle level : hiz_reads) {
            pass.read(level, ResourceState::ShaderRead);
        }
    } else {
        pass.read(handles.commands, ResourceState::IndirectRead);
        pass.read(handles.counters, ResourceState::IndirectRead);
    }
}

const rhi::Buffer* command_buffer(PassContext& context,
                                  const RendererCore::DrivenHandles& handles) {
    return handles.commands.valid() ? &context.buffer(handles.commands) : nullptr;
}

const rhi::Buffer* counter_buffer(PassContext& context,
                                  const RendererCore::DrivenHandles& handles) {
    return handles.counters.valid() ? &context.buffer(handles.counters) : nullptr;
}

} // namespace

std::array<TextureHandle, cascade_count>
RendererCore::add_shadow_passes(RenderGraph& graph, const FrameInfo& frame,
                                const DrivenHandles& handles) {
    std::array<TextureHandle, cascade_count> shadow_maps{};
    if (!frame.shadows_on) {
        return shadow_maps;
    }
    const u32 resolution = frame.shadow_resolution;
    for (u32 i = 0; i < cascade_count; ++i) {
        shadow_maps[i] = graph.create_texture(
            "Shadows", {.extent = {resolution, resolution}, .format = depth_format});
        const TextureHandle map = shadow_maps[i];
        graph.add_pass(
            "Shadows",
            [&](PassBuilder& pass) {
                pass.write(map, ResourceState::DepthTarget);
                use_driven(pass, frame, handles, {});
            },
            [this, map, i, frame, handles](PassContext& context) {
                context.commands.begin_rendering(
                    {.depth = &context.texture(map), .clear_depth = 1.0f});
                const auto job =
                    static_cast<detail::Job>(static_cast<u32>(detail::Job::Shadow0) + i);
                draw_job(context.commands, frame, job, shadow_pipelines(frame.mesh_shaders), i,
                         command_buffer(context, handles), counter_buffer(context, handles));
                context.commands.end_rendering();
            });
        stats.shadow_draws += job_draw_calls(frame.mesh_shaders);
    }
    return shadow_maps;
}

RendererCore::ForwardTargets RendererCore::add_forward_passes(RenderGraph& graph,
                                                              const FrameInfo& frame,
                                                              const LightInputs& inputs,
                                                              const DrivenHandles& handles) {
    const std::array<TextureHandle, cascade_count>& shadow_maps = inputs.shadow_maps;
    const TextureHandle hdr =
        graph.create_texture("HDR", {.extent = frame.extent, .format = hdr_format});
    const TextureHandle depth =
        graph.create_texture("Depth", {.extent = frame.extent, .format = depth_format});
    // Bewegung je Pixel für die TAA (R6.2); der Himmel bleibt 0, die TAA rechnet ihn selbst.
    const TextureHandle motion =
        graph.create_texture("Motion", {.extent = frame.extent, .format = motion_format});
    // Verdeckung (R6.6): Undurchsichtiges zuerst, dann die Verdeckung auf dem HDR-Bild, danach
    // Durchsichtiges und Linien in das neue Bild.
    const bool late_finish = frame.rays.ambient_pass();
    const auto targets_for = [&](PassBuilder& pass, TextureHandle color) {
        pass.write(color, ResourceState::ColorTarget);
        pass.write(motion, ResourceState::ColorTarget);
        pass.write(depth, ResourceState::DepthTarget);
        if (frame.shadows_on) {
            for (const TextureHandle map : shadow_maps) {
                pass.read(map, ResourceState::ShaderRead);
            }
        }
        // Lichter im Dunkeln (R6.3): Atlas der lokalen Schatten und Bitmasken der Zellen.
        if (inputs.atlas.valid()) {
            pass.read(inputs.atlas, ResourceState::ShaderRead);
        }
        if (inputs.clusters.valid()) {
            pass.read(inputs.clusters, ResourceState::ShaderRead);
        }
        // Himmel und Nebel (R6.4): Umgebungslicht, Luftperspektive und Nebel.
        if (inputs.sky.sh.valid()) {
            pass.read(inputs.sky.sh, ResourceState::ShaderRead);
        }
        if (inputs.sky.aerial.valid()) {
            pass.read(inputs.sky.aerial, ResourceState::ShaderRead);
        }
        if (inputs.sky.fog.valid()) {
            pass.read(inputs.sky.fog, ResourceState::ShaderRead);
        }
        // Probes des indirekten Lichts (R6.6).
        if (inputs.probes.irradiance.valid()) {
            pass.read(inputs.probes.irradiance, ResourceState::ShaderRead);
            pass.read(inputs.probes.distance, ResourceState::ShaderRead);
            pass.read(inputs.probes.cells, ResourceState::ShaderRead);
        }
    };
    const auto targets = [&](PassBuilder& pass) { targets_for(pass, hdr); };
    // Durchsichtiges (von hinten nach vorn) und Debug-Linien kommen nach allem Undurchsichtigen.
    // Durchsichtiges geprüft auf der GPU, sortiert je Teilnetz (TD-43).
    const auto finish = [this, frame](rhi::CommandList& commands, const rhi::Buffer* indirect,
                                      const rhi::Buffer* counts) {
        draw_blend(commands, frame, indirect, counts);
        if (line_count > 0) {
            const detail::DebugPush line_push{.lines = frame.lines_address,
                                              .frame = frame.frame_address,
                                              .viewport = {static_cast<f32>(frame.extent.width),
                                                           static_cast<f32>(frame.extent.height)},
                                              .width = debug.width};
            commands.bind_pipeline(*debug_lines);
            commands.push_constants(std::as_bytes(std::span{&line_push, 1}));
            commands.draw(line_count * 6);
        }
        // Linien über allem liegen im Puffer hinter den anderen.
        if (top_line_count > 0) {
            const detail::DebugPush line_push{.lines = frame.lines_address +
                                                       u64{line_count} * sizeof(GpuDebugLine),
                                              .frame = frame.frame_address,
                                              .viewport = {static_cast<f32>(frame.extent.width),
                                                           static_cast<f32>(frame.extent.height)},
                                              .width = debug.width};
            commands.bind_pipeline(*debug_lines_on_top);
            commands.push_constants(std::as_bytes(std::span{&line_push, 1}));
            commands.draw(top_line_count * 6);
        }
    };

    stats.forward_draws +=
        (job_draw_calls(frame.mesh_shaders) + static_cast<u32>(blend_draws.size())) *
        (frame.occlusion ? 2u : 1u);
    // Gras (R6.5) und Impostors (R6.7) in eigenen Pässen nach allem Undurchsichtigen;
    // Durchsichtiges und Linien folgen dann im letzten davon.
    const bool grass_pass = !grass_draws.empty();
    const bool impostor_pass = !impostor_draws.empty() && impostor.get() != nullptr;
    stats.forward_draws += static_cast<u32>(grass_draws.size() + impostor_draws.size());
    const auto add_late_pass = [&](bool impostors, bool last,
                                   std::span<const TextureHandle> hiz_reads) {
        graph.add_pass(
            impostors ? impostor_pass_name : grass_pass_name,
            [&](PassBuilder& pass) {
                targets(pass);
                use_driven(pass, frame, handles, hiz_reads);
            },
            [this, hdr, depth, motion, frame, handles, finish, late_finish, impostors,
             last](PassContext& context) {
                context.commands.begin_rendering({.color = &context.texture(hdr),
                                                  .clear_color = std::nullopt,
                                                  .second_color = &context.texture(motion),
                                                  .second_clear_color = std::nullopt,
                                                  .depth = &context.texture(depth),
                                                  .clear_depth = std::nullopt});
                if (impostors) {
                    draw_impostors(context.commands, frame);
                } else {
                    draw_grass(context.commands, frame);
                }
                if (last && !late_finish) {
                    finish(context.commands, command_buffer(context, handles),
                           counter_buffer(context, handles));
                }
                context.commands.end_rendering();
            });
    };
    const bool late_passes = grass_pass || impostor_pass;
    const auto add_late_passes = [&](std::span<const TextureHandle> hiz_reads) {
        if (grass_pass) {
            add_late_pass(false, !impostor_pass, hiz_reads);
        }
        if (impostor_pass) {
            add_late_pass(true, true, hiz_reads);
        }
    };

    // Himmel aus der Atmosphäre (R6.4) als Vollbild vorweg; der Vorwärts-Pass zeichnet darüber.
    // Ohne Atmosphäre löscht er das Ziel mit der Farbe des Himmels.
    const bool sky_drawn = inputs.sky.sky_view.valid();
    if (sky_drawn) {
        add_sky_draw(graph, frame, inputs.sky, hdr);
    }

    // Phase 1: was im letzten Frame sichtbar war (ohne Hi-Z: alles im Stumpf).
    graph.add_pass(
        "Forward",
        [&](PassBuilder& pass) {
            targets(pass);
            use_driven(pass, frame, handles, handles.hiz_previous);
        },
        [this, hdr, depth, motion, frame, shadow_maps, atlas = inputs.atlas, handles, finish,
         sky_drawn, late_passes, late_finish](PassContext& context) {
            if (frame.shadows_on) {
                std::array<u32, cascade_count> indices{};
                for (u32 i = 0; i < cascade_count; ++i) {
                    indices[i] = context.texture(shadow_maps[i]).sampled_index();
                }
                frame.frame_buffer->write(offsetof(GpuFrame, shadow_maps),
                                          std::as_bytes(std::span{indices}));
            }
            if (atlas.valid()) {
                const u32 index = context.texture(atlas).sampled_index();
                frame.frame_buffer->write(offsetof(GpuFrame, local_shadows),
                                          std::as_bytes(std::span{&index, 1}));
            }
            const math::Vec3 sky = frame.sky_color;
            const std::optional<rhi::Color> clear =
                sky_drawn ? std::nullopt
                          : std::optional<rhi::Color>{rhi::Color{sky.x, sky.y, sky.z, 1.0f}};
            context.commands.begin_rendering({.color = &context.texture(hdr),
                                              .clear_color = clear,
                                              .second_color = &context.texture(motion),
                                              .second_clear_color = rhi::Color{},
                                              .depth = &context.texture(depth),
                                              // Umgekehrte Tiefe: 0 ist unendlich fern.
                                              .clear_depth = 0.0f});
            draw_job(context.commands, frame, detail::Job::Forward,
                     forward_pipelines(frame.mesh_shaders), 0, command_buffer(context, handles),
                     counter_buffer(context, handles));
            if (!frame.occlusion && !late_passes && !late_finish) {
                finish(context.commands, command_buffer(context, handles),
                       counter_buffer(context, handles));
            }
            context.commands.end_rendering();
        });
    // Verdeckung und danach Durchsichtiges und Linien (R6.6).
    const auto complete = [&](std::span<const TextureHandle> hiz_reads) -> ForwardTargets {
        if (!late_finish) {
            return {.hdr = hdr, .depth = depth, .motion = motion};
        }
        const TextureHandle shaded = add_occlusion_passes(graph, frame, hdr, depth, motion);
        graph.add_pass(
            "Transparent",
            [&](PassBuilder& pass) {
                targets_for(pass, shaded);
                use_driven(pass, frame, handles, hiz_reads);
            },
            [shaded, depth, motion, handles, finish](PassContext& context) {
                context.commands.begin_rendering({.color = &context.texture(shaded),
                                                  .clear_color = std::nullopt,
                                                  .second_color = &context.texture(motion),
                                                  .second_clear_color = std::nullopt,
                                                  .depth = &context.texture(depth),
                                                  .clear_depth = std::nullopt});
                finish(context.commands, command_buffer(context, handles),
                       counter_buffer(context, handles));
                context.commands.end_rendering();
            });
        return {.hdr = shaded, .depth = depth, .motion = motion};
    };
    if (!frame.occlusion) {
        add_late_passes(handles.hiz_previous);
        return complete(handles.hiz_previous);
    }

    // Hi-Z aus der Tiefe nach Phase 1, dann Phase 2: was jetzt doch sichtbar ist.
    add_hiz_passes(graph, frame, depth, handles.hiz_current);
    std::vector<TextureHandle> hiz_all = handles.hiz_previous;
    hiz_all.insert(hiz_all.end(), handles.hiz_current.begin(), handles.hiz_current.end());
    if (!frame.mesh_shaders) {
        const std::array jobs{detail::Job::ForwardLate};
        add_cull_pass(graph, "Cull (Phase 2)", frame, jobs, handles.commands, handles.counters,
                      hiz_all);
    }
    graph.add_pass(
        "Forward (Phase 2)",
        [&](PassBuilder& pass) {
            targets(pass);
            use_driven(pass, frame, handles, hiz_all);
        },
        [this, hdr, depth, motion, frame, handles, finish, late_passes,
         late_finish](PassContext& context) {
            context.commands.begin_rendering({.color = &context.texture(hdr),
                                              .clear_color = std::nullopt,
                                              .second_color = &context.texture(motion),
                                              .second_clear_color = std::nullopt,
                                              .depth = &context.texture(depth),
                                              .clear_depth = std::nullopt});
            draw_job(context.commands, frame, detail::Job::ForwardLate,
                     forward_pipelines(frame.mesh_shaders), 0, command_buffer(context, handles),
                     counter_buffer(context, handles));
            if (!late_passes && !late_finish) {
                finish(context.commands, command_buffer(context, handles),
                       counter_buffer(context, handles));
            }
            context.commands.end_rendering();
        });
    add_late_passes(hiz_all);
    return complete(hiz_all);
}

void RendererCore::add_pick_passes(RenderGraph& graph, usize slot, detail::PickRequest request,
                                   detail::PickRequest pixel, const FrameInfo& frame,
                                   const DrivenHandles& handles) {
    const TextureHandle ids =
        graph.create_texture("IDs", {.extent = frame.extent, .format = id_format});
    const TextureHandle depth =
        graph.create_texture("ID Depth", {.extent = frame.extent, .format = depth_format});
    graph.add_pass(
        "Selection",
        [&](PassBuilder& pass) {
            pass.write(ids, ResourceState::ColorTarget);
            pass.write(depth, ResourceState::DepthTarget);
            use_driven(pass, frame, handles, {});
        },
        [this, ids, depth, frame, handles](PassContext& context) {
            // 0.0f hat dieselben Bits wie die Ganzzahl 0: „nichts getroffen“.
            context.commands.begin_rendering({.color = &context.texture(ids),
                                              .clear_color = rhi::Color{0.0f, 0.0f, 0.0f, 0.0f},
                                              .depth = &context.texture(depth),
                                              .clear_depth = 0.0f});
            draw_job(context.commands, frame, detail::Job::Pick, pick_pipelines(frame.mesh_shaders),
                     0, command_buffer(context, handles), counter_buffer(context, handles));
            context.commands.end_rendering();
        });
    const BufferHandle readback =
        graph.import_buffer("Selection Readback", *pick_buffers[slot], ResourceState::Undefined,
                            ResourceState::HostRead);
    graph.add_pass(
        "Selection Readback",
        [&](PassBuilder& pass) {
            pass.read(ids, ResourceState::TransferSrc);
            pass.write(readback, ResourceState::TransferDst);
            pass.side_effect();
        },
        [ids, readback, pixel](PassContext& context) {
            context.commands.copy_texture_to_buffer(context.texture(ids),
                                                    {.x = static_cast<i32>(pixel.x),
                                                     .y = static_cast<i32>(pixel.y),
                                                     .width = 1,
                                                     .height = 1},
                                                    context.buffer(readback), 0);
        });
    pick_pending[slot] = request;
}

} // namespace ngine::render
