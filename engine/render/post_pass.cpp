module;

#include <ngine/profile.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

// Bildaufbau nach dem Vorwärts-Pass (R6.2, REND-11, REND-17): temporale Kantenglättung mit dem
// Verlauf der letzten Frames, Bloom aus einer Kette verkleinerter Bilder, Histogramm und
// automatische Belichtung, zuletzt Tone Mapping mit Nachschärfen und Farbtabelle.
module ngine.render;

import ngine.core;
import ngine.math;
import ngine.profile;
import ngine.rhi;
import :renderer_detail;

namespace ngine::render {

using detail::FrameInfo;
using detail::hdr_format;
using detail::PostFrame;
using rhi::ResourceState;

namespace {

// Bereich des Histogramms der Helligkeit in log2 (etwa 1/1000 bis 1000).
constexpr f32 histogram_log_min = -10.0f;
constexpr f32 histogram_log_range = 20.0f;
constexpr u32 histogram_bins = 256;
// Mittlere Helligkeit (log2-Mittel der Fächer zwischen 50 und 95 %), auf die die Belichtung
// zielt. Abgestimmt auf die Tageslicht-Szenen bis R6.1, damit sie mit Faktor 1 aussehen wie bisher;
// die Kamera verschiebt das Ziel mit exposure_compensation.
constexpr f32 exposure_key = 0.4f;
// Anteil des neuen Bilds in der TAA.
constexpr f32 taa_current_weight = 0.1f;
// Anteil der kleineren Stufe beim Hochrechnen des Bloom.
constexpr f32 bloom_scatter = 0.7f;

u32 groups_for(u32 size, u32 group) {
    return (size + group - 1) / group;
}

} // namespace

PostFrame RendererCore::post_frame(const std::optional<CameraView>& camera,
                                   const Renderer& renderer) {
    // Zeit seit dem letzten Frame, begrenzt: Nach einer langen Pause springt die Belichtung nicht.
    const f64 now =
        std::chrono::duration<f64>(std::chrono::steady_clock::now().time_since_epoch()).count();
    f32 dt = renderer.frame_time.value_or(
        last_frame_seconds ? static_cast<f32>(now - *last_frame_seconds) : 0.0f);
    last_frame_seconds = now;
    dt = std::clamp(dt, 0.0f, 0.25f);

    PostFrame post;
    if (!camera) {
        return post;
    }
    post.taa = renderer.temporal_aa;
    post.show_motion = renderer.show_motion;
    post.sharpen = renderer.temporal_aa ? std::max(renderer.sharpen, 0.0f) : 0.0f;
    if (camera->post) {
        const PostProcess& camera_post = *camera->post;
        post.bloom =
            renderer.bloom && camera_post.bloom_intensity > 0.0f && renderer.bloom_levels > 0;
        post.bloom_levels = std::clamp(renderer.bloom_levels, 1u, 8u);
        post.bloom_intensity = std::clamp(camera_post.bloom_intensity, 0.0f, 1.0f);
        post.auto_exposure = renderer.auto_exposure && camera_post.auto_exposure;
        post.exposure_min =
            exposure_from_ev(std::min(camera_post.exposure_min, camera_post.exposure_max));
        post.exposure_max =
            exposure_from_ev(std::max(camera_post.exposure_min, camera_post.exposure_max));
        post.exposure_key = exposure_key * exposure_from_ev(camera_post.exposure_compensation);
        post.adapt = 1.0f - std::exp(-dt * std::max(camera_post.adaptation_speed, 0.0f));
        post.grading = !grading_is_identity(camera_post);
        post.settings = camera_post;
        // Kameraeffekte (R6.8): Unschärfe in eigenen Pässen, der Rest im Tone Mapping.
        if (renderer.camera_effects) {
            post.depth_of_field = has_depth_of_field(camera_post);
            post.motion_blur = has_motion_blur(camera_post);
            post.dof_samples = std::clamp(renderer.dof_samples, 1u, 64u);
            post.motion_blur_samples = std::clamp(renderer.motion_blur_samples, 1u, 32u);
            post.vignette = std::clamp(camera_post.vignette, 0.0f, 1.0f);
            post.grain = std::clamp(camera_post.film_grain, 0.0f, 1.0f);
            post.aberration = std::clamp(camera_post.chromatic_aberration, 0.0f, 1.0f);
            post.lens_dirt = std::clamp(camera_post.lens_dirt, 0.0f, 1.0f);
            post.lens_flare =
                has_lens_flare(camera_post) ? std::clamp(camera_post.lens_flare, 0.0f, 1.0f) : 0.0f;
        }
    }
    post.near_plane = camera->camera.near_plane;
    return post;
}

bool RendererCore::ensure_history(rhi::Extent2D extent) {
    if (history[0] && history_extent.width == extent.width &&
        history_extent.height == extent.height) {
        return true;
    }
    for (auto& texture : history) {
        // Alte Texturen gibt das Device frei, wenn die GPU fertig ist.
        auto created = device->create_texture(
            {.extent = extent,
             .format = hdr_format,
             .usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::Storage});
        if (!created) {
            log::error("Renderer, Verlauf der TAA: {}", created.error());
            history = {};
            history_extent = {};
            return false;
        }
        texture = *std::move(created);
    }
    history_extent = extent;
    history_valid = false;
    return true;
}

bool RendererCore::ensure_exposure() {
    if (exposure_state && exposure_histogram_buffer) {
        return true;
    }
    auto state = device->create_buffer(
        {.size = 16, .usage = rhi::BufferUsage::Storage, .memory = rhi::MemoryUsage::Gpu});
    auto bins = device->create_buffer({.size = u64{histogram_bins} * sizeof(u32),
                                       .usage = rhi::BufferUsage::Storage,
                                       .memory = rhi::MemoryUsage::Gpu});
    if (!state || !bins) {
        log::error("Renderer, Puffer der Belichtung: {}", !state ? state.error() : bins.error());
        return false;
    }
    exposure_state = *std::move(state);
    exposure_histogram_buffer = *std::move(bins);
    exposure_valid = false;
    return true;
}

void RendererCore::ensure_lut(const PostProcess& post) {
    if (lut && lut_source && grading_is_identity(*lut_source) == grading_is_identity(post) &&
        lut_source->contrast == post.contrast && lut_source->saturation == post.saturation &&
        lut_source->temperature == post.temperature && lut_source->tint == post.tint &&
        lut_source->color_filter.x == post.color_filter.x &&
        lut_source->color_filter.y == post.color_filter.y &&
        lut_source->color_filter.z == post.color_filter.z) {
        return;
    }
    NGINE_PROFILE_ZONE("Renderer::ensure_lut");
    if (!lut) {
        auto created = device->create_texture(
            {.extent = {lut_size * lut_size, lut_size},
             .format = rhi::Format::RGBA16Float,
             .usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst});
        if (!created) {
            log::error("Renderer, Farbtabelle: {}", created.error());
            return;
        }
        lut = *std::move(created);
    }
    const std::vector<u16> pixels = make_lut(post);
    device->upload(*lut, std::as_bytes(std::span{pixels}));
    lut_source = post;
}

RendererCore::PostTargets RendererCore::add_post_passes(RenderGraph& graph, const FrameInfo& frame,
                                                        const PostFrame& post,
                                                        const ForwardTargets& forward) {
    PostTargets result{.hdr = forward.hdr, .motion = forward.motion};
    // TAA rechnet von der Größe der Szene in die des Ziels (R6.7, TAAU); alles danach in der des
    // Ziels.
    const rhi::Extent2D input = frame.extent;
    const rhi::Extent2D extent = frame.output_extent;

    // TAA: neues Bild und Verlauf in den anderen Verlauf, der danach das Bild ist.
    if (post.taa && ensure_history(extent)) {
        const u32 current = history_next;
        const u32 previous = 1 - current;
        const TextureHandle target =
            graph.import_texture("Verlauf der TAA", *history[current], ResourceState::Undefined,
                                 ResourceState::ShaderRead);
        const bool valid = history_valid;
        const TextureHandle before =
            valid ? graph.import_texture("Verlauf der TAA (letzter)", *history[previous],
                                         ResourceState::ShaderRead, ResourceState::ShaderRead)
                  : TextureHandle{};
        graph.add_pass(
            taa_pass_name,
            [&](PassBuilder& pass) {
                pass.read(forward.hdr, ResourceState::ShaderRead);
                pass.read(forward.depth, ResourceState::ShaderRead);
                pass.read(forward.motion, ResourceState::ShaderRead);
                if (valid) {
                    pass.read(before, ResourceState::ShaderRead);
                }
                pass.write(target, ResourceState::ShaderWrite);
            },
            [this, frame, forward, target, before, valid, extent, input](PassContext& context) {
                const detail::TaaPush push{
                    .frame = frame.frame_address,
                    .color = context.texture(forward.hdr).sampled_index(),
                    .depth = context.texture(forward.depth).sampled_index(),
                    .motion = context.texture(forward.motion).sampled_index(),
                    .history = valid ? context.texture(before).sampled_index() : 0u,
                    .target = context.texture(target).storage_index(),
                    .sampler = linear_clamp,
                    .size = {extent.width, extent.height},
                    .valid = valid ? 1u : 0u,
                    .current_weight = taa_current_weight,
                    .input_size = {input.width, input.height},
                };
                context.commands.bind_pipeline(*taa);
                context.commands.push_constants(std::as_bytes(std::span{&push, 1}));
                context.commands.dispatch(groups_for(extent.width, 8),
                                          groups_for(extent.height, 8));
            });
        history_next = previous;
        history_valid = true;
        result.hdr = target;
    } else {
        history_valid = false;
    }

    // Tiefenschärfe und Bewegungsunschärfe (R6.8) auf dem geglätteten Bild, vor Bloom und
    // Belichtung.
    result.hdr = add_camera_passes(graph, frame, post, result.hdr, forward);

    // Bloom: abwärts in immer halb so große Bilder, dann aufwärts zurück bis zur halben Größe.
    // Die Stufe in einem Viertel der Größe liest danach der Pass der Linsenreflexe (R6.8).
    std::optional<TextureHandle> flare_source;
    rhi::Extent2D flare_size{};
    if (post.bloom) {
        std::vector<TextureHandle> down;
        std::vector<rhi::Extent2D> sizes;
        rhi::Extent2D size{std::max(extent.width / 2, 1u), std::max(extent.height / 2, 1u)};
        for (u32 level = 0; level < post.bloom_levels; ++level) {
            down.push_back(graph.create_texture("Bloom", {.extent = size, .format = hdr_format}));
            sizes.push_back(size);
            if (size.width <= 4 || size.height <= 4) {
                break;
            }
            size = {std::max(size.width / 2, 1u), std::max(size.height / 2, 1u)};
        }
        for (usize level = 0; level < down.size(); ++level) {
            const TextureHandle source = level == 0 ? result.hdr : down[level - 1];
            const TextureHandle target = down[level];
            const rhi::Extent2D target_size = sizes[level];
            const u32 first = level == 0 ? 1u : 0u;
            graph.add_pass(
                "Bloom abwärts",
                [&](PassBuilder& pass) {
                    pass.read(source, ResourceState::ShaderRead);
                    pass.write(target, ResourceState::ShaderWrite);
                },
                [this, source, target, target_size, first](PassContext& context) {
                    const detail::BloomPush push{
                        .source = context.texture(source).sampled_index(),
                        .target = context.texture(target).storage_index(),
                        .sampler = linear_clamp,
                        .size = {target_size.width, target_size.height},
                        .first = first,
                    };
                    context.commands.bind_pipeline(*bloom_down);
                    context.commands.push_constants(std::as_bytes(std::span{&push, 1}));
                    context.commands.dispatch(groups_for(target_size.width, 8),
                                              groups_for(target_size.height, 8));
                });
        }
        const usize flare_level = std::min<usize>(1, down.size() - 1);
        flare_source = down[flare_level];
        flare_size = sizes[flare_level];
        TextureHandle smaller = down.back();
        for (usize level = down.size() - 1; level-- > 0;) {
            const TextureHandle detail_level = down[level];
            const TextureHandle target = graph.create_texture(
                "Bloom aufwärts", {.extent = sizes[level], .format = hdr_format});
            const rhi::Extent2D target_size = sizes[level];
            graph.add_pass(
                "Bloom aufwärts",
                [&](PassBuilder& pass) {
                    pass.read(smaller, ResourceState::ShaderRead);
                    pass.read(detail_level, ResourceState::ShaderRead);
                    pass.write(target, ResourceState::ShaderWrite);
                },
                [this, smaller, detail_level, target, target_size](PassContext& context) {
                    const detail::BloomPush push{
                        .source = context.texture(smaller).sampled_index(),
                        .detail = context.texture(detail_level).sampled_index(),
                        .target = context.texture(target).storage_index(),
                        .sampler = linear_clamp,
                        .size = {target_size.width, target_size.height},
                        .scatter = bloom_scatter,
                    };
                    context.commands.bind_pipeline(*bloom_up);
                    context.commands.push_constants(std::as_bytes(std::span{&push, 1}));
                    context.commands.dispatch(groups_for(target_size.width, 8),
                                              groups_for(target_size.height, 8));
                });
            smaller = target;
        }
        result.bloom = smaller;
        result.bloom_on = true;
    }

    // Automatische Belichtung: Histogramm leeren und füllen, dann Mittel und Anpassung.
    if (post.auto_exposure && ensure_exposure()) {
        const BufferHandle bins =
            graph.import_buffer("Histogramm", *exposure_histogram_buffer, ResourceState::Undefined,
                                ResourceState::Undefined);
        const BufferHandle state = graph.import_buffer(
            "Belichtung", *exposure_state, ResourceState::Undefined, ResourceState::ShaderRead);
        const bool reset = !exposure_valid;
        graph.add_pass(
            "Histogramm leeren",
            [&](PassBuilder& pass) {
                pass.write(bins, ResourceState::TransferDst);
                if (reset) {
                    pass.write(state, ResourceState::TransferDst);
                }
            },
            [bins, state, reset](PassContext& context) {
                context.commands.fill_buffer(context.buffer(bins), 0,
                                             u64{histogram_bins} * sizeof(u32), 0);
                if (reset) {
                    context.commands.fill_buffer(context.buffer(state), 0, 16, 0);
                }
            });
        const TextureHandle source = result.hdr;
        const detail::ExposurePush base{
            .histogram = exposure_histogram_buffer->device_address(),
            .state = exposure_state->device_address(),
            .size = {extent.width, extent.height},
            .log_min = histogram_log_min,
            .log_range = histogram_log_range,
            .exposure_min = post.exposure_min,
            .exposure_max = post.exposure_max,
            .adapt = reset ? 1.0f : post.adapt,
            .key = post.exposure_key,
        };
        graph.add_pass(
            "Histogramm",
            [&](PassBuilder& pass) {
                pass.read(source, ResourceState::ShaderRead);
                pass.write(bins, ResourceState::ShaderWrite);
            },
            [this, source, base, extent](PassContext& context) {
                detail::ExposurePush push = base;
                push.source = context.texture(source).sampled_index();
                context.commands.bind_pipeline(*histogram);
                context.commands.push_constants(std::as_bytes(std::span{&push, 1}));
                context.commands.dispatch(groups_for(extent.width, 16),
                                          groups_for(extent.height, 16));
            });
        graph.add_pass(
            "Belichtung",
            [&](PassBuilder& pass) {
                pass.read(bins, ResourceState::ShaderRead);
                pass.write(state, ResourceState::ShaderWrite);
            },
            [this, base](PassContext& context) {
                context.commands.bind_pipeline(*exposure);
                context.commands.push_constants(std::as_bytes(std::span{&base, 1}));
                context.commands.dispatch(1);
            });
        exposure_valid = true;
        result.exposure = state;
    } else {
        // Beim Wiedereinschalten beginnt die Belichtung beim Ziel, nicht bei einem alten Wert.
        exposure_valid = false;
    }

    // Linsenreflexe (R6.8): Geister und Ring aus der Stufe des Bloom in einem Viertel der Größe,
    // mit der Belichtung dieses Frames (die Schwelle gilt im belichteten Bild).
    if (post.lens_flare > 0.0f && flare_source && lens_flare && ensure_exposure()) {
        const TextureHandle source = *flare_source;
        const TextureHandle target =
            graph.create_texture("Linsenreflexe", {.extent = flare_size, .format = hdr_format});
        const std::optional<BufferHandle> state = result.exposure;
        const detail::FlarePush base{
            .exposure_state = exposure_state->device_address(),
            .sampler = linear_clamp,
            .auto_exposure = state ? 1u : 0u,
            .size = {flare_size.width, flare_size.height},
            .exposure = frame.exposure,
            .threshold = lens_flare_threshold,
            .ghosts = lens_flare_ghosts,
            .spacing = lens_flare_spacing,
        };
        const rhi::Extent2D size = flare_size;
        graph.add_pass(
            lens_flare_pass_name,
            [&](PassBuilder& pass) {
                pass.read(source, ResourceState::ShaderRead);
                if (state) {
                    pass.read(*state, ResourceState::ShaderRead);
                }
                pass.write(target, ResourceState::ShaderWrite);
            },
            [this, source, target, base, size](PassContext& context) {
                detail::FlarePush push = base;
                push.source = context.texture(source).sampled_index();
                push.target = context.texture(target).storage_index();
                context.commands.bind_pipeline(*lens_flare);
                context.commands.push_constants(std::as_bytes(std::span{&push, 1}));
                context.commands.dispatch(groups_for(size.width, 8), groups_for(size.height, 8));
            });
        result.flare = target;
        stats.lens_flare = true;
    }
    return result;
}

void RendererCore::add_tonemap_pass(RenderGraph& graph, const FrameInfo& frame,
                                    const PostFrame& post, const PostTargets& image,
                                    TextureHandle target) {
    if (post.grading && post.settings) {
        ensure_lut(*post.settings);
    }
    const bool grading = post.grading && post.settings && lut != nullptr;
    // Der Shader bekommt immer einen gültigen Zeiger (siehe tonemap.slang), auch ohne Belichtung.
    const bool have_state = ensure_exposure();
    detail::TonemapPush base{
        .exposure_state = have_state ? exposure_state->device_address() : 0,
        .sampler = linear_clamp,
        .exposure = frame.exposure,
        .bloom_intensity = image.bloom_on ? post.bloom_intensity : 0.0f,
        .sharpen = post.sharpen,
        .encode_srgb = rhi::is_srgb(target_format) ? 0u : 1u,
        .size = {frame.output_extent.width, frame.output_extent.height},
        .lut_size = grading ? lut_size : 0u,
        .auto_exposure = image.exposure ? 1u : 0u,
        .show_motion = post.show_motion ? 1u : 0u,
        .vignette = post.vignette,
        .grain = post.grain,
        .aberration = post.aberration,
        .lens_dirt = image.bloom_on ? post.lens_dirt : 0.0f,
        .frame_index = static_cast<u32>(frame_number),
        .lens_flare = image.flare ? post.lens_flare : 0.0f,
    };
    // Linsenschmutz (R6.8): eingebaute Textur, erst wenn sie jemand braucht.
    if (base.lens_dirt > 0.0f && lens_dirt_texture == rhi::invalid_index) {
        create_effect_textures();
    }
    const u32 dirt = lens_dirt_texture;
    graph.add_pass(
        "Tone Mapping",
        [&](PassBuilder& pass) {
            pass.read(image.hdr, ResourceState::ShaderRead);
            if (image.bloom_on) {
                pass.read(image.bloom, ResourceState::ShaderRead);
            }
            if (image.exposure) {
                pass.read(*image.exposure, ResourceState::ShaderRead);
            }
            if (post.show_motion) {
                pass.read(image.motion, ResourceState::ShaderRead);
            }
            if (image.flare) {
                pass.read(*image.flare, ResourceState::ShaderRead);
            }
            pass.write(target, ResourceState::ColorTarget);
        },
        [this, image, target, base, grading, dirt](PassContext& context) {
            detail::TonemapPush push = base;
            // Was nicht gilt, zeigt auf das HDR-Bild, damit jeder Index gültig ist.
            push.hdr = context.texture(image.hdr).sampled_index();
            push.bloom = image.bloom_on ? context.texture(image.bloom).sampled_index() : push.hdr;
            push.lut = grading ? lut->sampled_index() : push.hdr;
            push.motion =
                push.show_motion != 0 ? context.texture(image.motion).sampled_index() : push.hdr;
            push.dirt = dirt != rhi::invalid_index ? dirt : push.hdr;
            push.flare = image.flare ? context.texture(*image.flare).sampled_index() : push.hdr;
            if (dirt == rhi::invalid_index) {
                push.lens_dirt = 0.0f;
            }
            context.commands.begin_rendering(context.texture(target), std::nullopt);
            context.commands.bind_pipeline(*tonemap);
            context.commands.push_constants(std::as_bytes(std::span{&push, 1}));
            context.commands.draw(3);
            context.commands.end_rendering();
        });
}

} // namespace ngine::render
