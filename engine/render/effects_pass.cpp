module;

#include <ngine/profile.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <vector>

// Spuren, Lichtmasken und Kamera (R6.8, ADR 0063): eingebaute Texturen (erst, wenn sie jemand
// braucht), Decals der Welt für die Zellen und die Vorwärts-Shader, Lichtmasken und Lichtprofile
// der Lichter, Tiefenschärfe und Bewegungsunschärfe nach der TAA (camera.slang).
module ngine.render;

import ngine.core;
import ngine.math;
import ngine.scene;
import ngine.profile;
import ngine.rhi;
import ngine.asset;
import ngine.world;
import :renderer_detail;

namespace ngine::render {

using detail::FrameInfo;
using detail::hdr_format;
using math::Vec3;
using math::Vec4;
using rhi::ResourceState;

namespace {

u32 groups_for(u32 size, u32 group) {
    return (size + group - 1) / group;
}

// Eingebaute Textur im MaterialStore; invalid_index, wenn das nicht ging (dann fehlt der Effekt).
u32 builtin_texture(MaterialStore& materials, const asset::Image& image, bool srgb, bool mipmaps,
                    std::string_view what) {
    auto index = materials.add_texture(image, srgb, mipmaps);
    if (!index) {
        log::error("Renderer, {}: {}", what, index.error());
        return rhi::invalid_index;
    }
    return *index;
}

} // namespace

void RendererCore::create_effect_textures() {
    NGINE_PROFILE_ZONE("Renderer::create_effect_textures");
    if (particle_atlas == rhi::invalid_index) {
        particle_atlas =
            builtin_texture(materials, make_particle_atlas(), false, true, "Particle flipbooks");
    }
    if (decal_atlas == rhi::invalid_index) {
        decal_atlas = builtin_texture(materials, make_decal_atlas(), true, true, "Decal atlas");
    }
    if (lens_dirt_texture == rhi::invalid_index) {
        lens_dirt_texture = builtin_texture(materials, make_lens_dirt(), false, false, "Lens Dirt");
    }
    for (u32 i = 1; i < scene::light_cookie_count; ++i) {
        if (cookie_textures[i] == rhi::invalid_index) {
            cookie_textures[i] =
                builtin_texture(materials, make_light_cookie(static_cast<scene::LightCookie>(i)),
                                false, true, "Light Mask");
        }
    }
}

u32 RendererCore::collect_decals(world::World& world, math::DVec3 origin,
                                 const std::array<math::Vec4, 6>& planes, usize slot) {
    NGINE_PROFILE_ZONE("Renderer::collect_decals");
    struct Found {
        GpuDecal decal;
        f32 distance = 0.0f;
    };
    std::vector<Found> found;
    world.each<const world::WorldTransform, const scene::Decal>(
        [&](const world::WorldTransform& transform, const scene::Decal& decal) {
            if (!decal.active || !(decal.opacity > 0.0f)) {
                return;
            }
            const std::optional<GpuDecal> gpu = make_gpu_decal(transform.value, decal, origin);
            if (!gpu) {
                return;
            }
            const Vec3 center{gpu->bounds.x, gpu->bounds.y, gpu->bounds.z};
            // Nur, was den Stumpf der Kamera berührt.
            for (const Vec4& plane : planes) {
                if (math::dot(Vec3{plane.x, plane.y, plane.z}, center) + plane.w < -gpu->bounds.w) {
                    return;
                }
            }
            found.push_back({.decal = *gpu, .distance = math::length(center) - gpu->bounds.w});
        });
    if (found.empty()) {
        return 0;
    }
    // Die nächsten zuerst; weitere bleiben weg.
    std::ranges::sort(found, {}, &Found::distance);
    if (found.size() > max_decals) {
        stats.decals_skipped += static_cast<u32>(found.size() - max_decals);
        found.resize(max_decals);
    }
    if (decal_atlas == rhi::invalid_index) {
        create_effect_textures();
    }
    while (decal_buffers.size() <= slot) {
        decal_buffers.emplace_back();
    }
    if (!decal_buffers[slot]) {
        auto created = device->create_buffer({.size = u64{max_decals} * sizeof(GpuDecal),
                                              .usage = rhi::BufferUsage::Storage,
                                              .memory = rhi::MemoryUsage::CpuWrite});
        if (!created) {
            log::error("Renderer, decal buffer: {}", created.error());
            return 0;
        }
        decal_buffers[slot] = *std::move(created);
    }
    std::vector<GpuDecal> decals;
    decals.reserve(found.size());
    for (const Found& entry : found) {
        decals.push_back(entry.decal);
    }
    decal_buffers[slot]->write(0, std::as_bytes(std::span{decals}));
    return static_cast<u32>(decals.size());
}

u32 RendererCore::resolve_light_masks(LightList& list) {
    if (list.masks.empty()) {
        return 0;
    }
    NGINE_PROFILE_ZONE("Renderer::resolve_light_masks");
    // Textur aus dem Ressourcen-Manager, sobald sie hochgeladen ist (wie beim Terrain).
    const auto resolve = [&]<typename T>(std::unordered_map<asset::AssetId, asset::Handle<T>>& map,
                                         asset::AssetId id) -> u32 {
        if (id == 0 || resources == nullptr) {
            return no_light_mask;
        }
        auto [it, inserted] = map.try_emplace(id);
        if (inserted || !it->second) {
            it->second = resources->load<T>(id);
        }
        const T* texture = it->second.get();
        if (texture == nullptr || !device->upload_done(texture->ticket())) {
            return no_light_mask;
        }
        return texture->index();
    };
    u32 masked = 0;
    for (const LightMaskRequest& request : list.masks) {
        if (request.light >= list.lights.size()) {
            continue;
        }
        u32 cookie = no_light_mask;
        if (request.cookie_texture.valid()) {
            cookie = resolve(color_textures, request.cookie_texture.asset);
        } else if (request.cookie != scene::LightCookie::None) {
            const auto index = static_cast<u32>(request.cookie);
            if (index < scene::light_cookie_count) {
                if (cookie_textures[index] == rhi::invalid_index) {
                    create_effect_textures();
                }
                cookie = cookie_textures[index];
            }
        }
        const u32 ies =
            request.ies.valid() ? resolve(ies_textures, request.ies.asset) : no_light_mask;
        GpuLight& light = list.lights[request.light];
        light.direction.w = light_mask_bits(cookie);
        light.spot.w = light_mask_bits(ies);
        if (cookie != no_light_mask || ies != no_light_mask) {
            ++masked;
        }
    }
    return masked;
}

TextureHandle RendererCore::add_camera_passes(RenderGraph& graph, const FrameInfo& frame,
                                              const detail::PostFrame& post, TextureHandle color,
                                              const ForwardTargets& forward) {
    if (!post.settings || (!post.depth_of_field && !post.motion_blur)) {
        return color;
    }
    const scene::PostProcess& camera_post = *post.settings;
    const rhi::Extent2D extent = frame.output_extent;
    const rhi::Extent2D input = frame.extent;
    const detail::CameraPush base{
        .frame = frame.frame_address,
        .sampler = linear_clamp,
        .size = {extent.width, extent.height},
        .input_size = {input.width, input.height},
        .focus_distance = camera_post.focus_distance,
        .focus_range = camera_post.focus_range,
        .blur = std::clamp(camera_post.dof_blur, 0.0f, 0.05f),
        .near = post.near_plane,
        .shutter = std::clamp(camera_post.motion_blur, 0.0f, 1.0f),
        // Längste Spur: ein Zehntel des Bilds (Kamerasprünge, Schnitte).
        .max_length = 0.1f,
        .frame_index = static_cast<u32>(frame_number),
    };
    TextureHandle current = color;
    const auto add = [&](std::string_view name, const rhi::Pipeline* pipeline, u32 samples) {
        const TextureHandle source = current;
        const TextureHandle target =
            graph.create_texture(name, {.extent = extent, .format = hdr_format});
        detail::CameraPush push = base;
        push.samples = std::max(samples, 1u);
        graph.add_pass(
            name,
            [&](PassBuilder& pass) {
                pass.read(source, ResourceState::ShaderRead);
                pass.read(forward.depth, ResourceState::ShaderRead);
                pass.read(forward.motion, ResourceState::ShaderRead);
                pass.write(target, ResourceState::ShaderWrite);
            },
            [pipeline, push, source, target, forward, extent](PassContext& context) {
                detail::CameraPush values = push;
                values.color = context.texture(source).sampled_index();
                values.depth = context.texture(forward.depth).sampled_index();
                values.motion = context.texture(forward.motion).sampled_index();
                values.target = context.texture(target).storage_index();
                context.commands.bind_pipeline(*pipeline);
                context.commands.push_constants(std::as_bytes(std::span{&values, 1}));
                context.commands.dispatch(groups_for(extent.width, 8),
                                          groups_for(extent.height, 8));
            });
        current = target;
    };
    if (post.depth_of_field && depth_of_field) {
        add(depth_of_field_pass_name, depth_of_field.get(), post.dof_samples);
        stats.depth_of_field = true;
    }
    if (post.motion_blur && motion_blur) {
        add(motion_blur_pass_name, motion_blur.get(), post.motion_blur_samples);
        stats.motion_blur = true;
    }
    return current;
}

} // namespace ngine::render
