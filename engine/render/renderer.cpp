module;

#include <ngine/profile.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <expected>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// Ablauf eines Frames im Renderer: Kamera, Lichter, Kaskaden, Draws sammeln, Passes anlegen. Die
// Passes selbst stehen in passes.cpp, Shader und Pipelines in pipelines.cpp, das Terrain in
// terrain_pass.cpp (TD-36).
module ngine.render;

import ngine.core;
import ngine.math;
import ngine.profile;
import ngine.rhi;
import ngine.asset;
import ngine.world;
import ngine.animation;
import ngine.voxel;
import :renderer_detail;
import :raytracing;

namespace ngine::render {

namespace {

using math::Mat4;
using math::Vec3;
using math::Vec4;
using rhi::ResourceState;

// Hüllkugel eines Meshes an seiner Lage, relativ zu origin.
std::pair<Vec3, f32> bounding_sphere(const GpuMesh& mesh, const math::Affine& transform,
                                     math::DVec3 origin) {
    const Vec3 local_center = (mesh.bounds_min + mesh.bounds_max) * 0.5f;
    const f32 local_radius = math::length(mesh.bounds_max - mesh.bounds_min) * 0.5f;
    const f32 scale =
        std::max({math::length(transform.linear[0]), math::length(transform.linear[1]),
                  math::length(transform.linear[2])});
    const Vec3 center =
        math::to_f32(transform.transform_point(math::to_f64(local_center)) - origin);
    return {center, local_radius * scale};
}

// Sekunden einer monotonen Uhr (Zeit der Welt ohne Vorgabe, R6.3).
f64 seconds_now() {
    return std::chrono::duration<f64>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

} // namespace

// --- Renderer::Impl -------------------------------------------------------------------------

// Der Zustand steht in RendererCore (Partition :renderer_detail), damit die Dateien des Renderers
// ihn teilen. Die verschachtelte Klasse selbst wird nur hier vervollständigt: Als Definition in
// einer Partition brach MSVC beim Lesen des Moduls mit einem internen Fehler ab (C1001).
struct Renderer::Impl : RendererCore {
    using RendererCore::RendererCore;
};

const GpuModel* RendererCore::model(asset::AssetId id) {
    if (id == 0 || resources == nullptr) {
        return nullptr;
    }
    auto [it, inserted] = models.try_emplace(id);
    if (inserted || !it->second.handle) {
        it->second.handle = resources->load<GpuModel>(id);
    }
    it->second.last_used = frame_number;
    const GpuModel* found = it->second.handle.get();
    // Uploads im Hintergrund noch nicht fertig (TD-17): wie nicht geladen behandeln.
    if (found != nullptr && !device->upload_done(found->ticket())) {
        return nullptr;
    }
    return found;
}

const GpuMesh* RendererCore::mesh(const asset::AssetRef& ref) {
    const GpuModel* found = model(ref.asset);
    if (found == nullptr || ref.index >= found->instance().meshes.size()) {
        return nullptr;
    }
    return meshes.get(found->instance().meshes[ref.index]);
}

std::optional<u32> RendererCore::material(const asset::AssetRef& ref) {
    if (!ref.valid()) {
        return std::nullopt;
    }
    const GpuModel* found = model(ref.asset);
    if (found == nullptr || ref.index >= found->instance().materials.size()) {
        return std::nullopt;
    }
    return found->instance().materials[ref.index];
}

rhi::Result<rhi::Buffer*> RendererCore::line_buffer(usize slot, usize count) {
    std::unique_ptr<rhi::Buffer>& buffer = lines[slot];
    const u64 needed = std::max<u64>(count, 1024) * sizeof(GpuDebugLine);
    if (!buffer || buffer->size() < needed) {
        // Der alte Puffer wird erst freigegeben, wenn die GPU fertig ist (Löschliste).
        auto created = device->create_buffer({.size = needed * 2,
                                              .usage = rhi::BufferUsage::Storage,
                                              .memory = rhi::MemoryUsage::CpuWrite});
        if (!created) {
            return std::unexpected(created.error());
        }
        buffer = *std::move(created);
    }
    return buffer.get();
}

RayGeometry RendererCore::mesh_ray(const GpuMesh& mesh, u32 part, u32 mask, f32 priority,
                                   u64 vertices, u64 skinned_key) const {
    // Ohne Raytracing in diesem Frame (ray_reach 0) keine Strahlen.
    if (ray_reach <= 0.0f || part >= mesh.submeshes.size() || mesh.index_buffer == nullptr ||
        mesh.vertex_count == 0) {
        return {};
    }
    const Submesh& submesh = mesh.submeshes[part];
    if (submesh.index_count < 3) {
        return {};
    }
    const bool skinned = vertices != 0 && skinned_key != 0;
    return {.key = skinned ? skinned_key : voxel::mix_seed(mesh.generation, part + 1),
            .triangles = {.vertex_address = skinned ? vertices : mesh.vertex_address,
                          .vertex_stride = sizeof(asset::Vertex),
                          .max_vertex = mesh.vertex_count - 1,
                          .index_address = mesh.index_buffer->device_address() +
                                           u64{submesh.first_index} * sizeof(u32),
                          .triangle_count = submesh.index_count / 3},
            .mask = mask,
            .kind = ray_kind_mesh,
            .every_frame = skinned,
            .priority = priority};
}

u32 RendererCore::set_instance(const InstanceKey& key, GpuInstance data,
                               const InstanceLayout& layout, const RayGeometry& ray) {
    if (const std::optional<u32> found = instance_table.find(key)) {
        const GpuInstance& before = instance_table.data()[*found];
        for (u32 row = 0; row < 3; ++row) {
            data.previous_model[row] = before.model[row];
        }
        data.previous_model[0].w += anchor_shift.x;
        data.previous_model[1].w += anchor_shift.y;
        data.previous_model[2].w += anchor_shift.z;
    } else {
        for (u32 row = 0; row < 3; ++row) {
            data.previous_model[row] = data.model[row];
        }
    }
    return instance_table.set(key, data, layout, ray);
}

void RendererCore::collect_meshes(world::World& world, math::DVec3 origin, math::DVec3 camera,
                                  usize slot) {
    world.each<const world::WorldTransform, const MeshRenderer>(
        [&](world::Entity entity, const world::WorldTransform& transform,
            const MeshRenderer& renderer) {
            const GpuMesh* found = mesh(renderer.mesh);
            if (found == nullptr) {
                ++stats.waiting;
                return;
            }
            if (found->index_buffer == nullptr) {
                return;
            }
            const std::optional<u32> override_material = material(renderer.material);
            const auto id = static_cast<u32>(entity.id());
            const Mat4 rows = math::transpose(transform.value.relative_to(origin));
            const auto [center, radius] = bounding_sphere(*found, transform.value, origin);
            const SkinnedVertices vertices =
                skinned_vertices(world, entity.id(), *found, renderer.mesh.asset, slot);
            for (u32 part = 0; part < found->submeshes.size(); ++part) {
                const Submesh& submesh = found->submeshes[part];
                if (submesh.meshlet_count == 0) {
                    continue;
                }
                u32 index = override_material.value_or(submesh.material);
                if (index >= materials.size()) {
                    index = 0;
                }
                const Material& properties = materials.get(index);
                const bool blend = properties.alpha_mode == AlphaMode::Blend;
                const bool masked = properties.alpha_mode == AlphaMode::Mask;
                const auto category =
                    blend ? (properties.double_sided ? detail::Category::BlendDoubleSided
                                                     : detail::Category::Blend)
                    : properties.double_sided
                        ? (masked ? detail::Category::MaskedDoubleSided
                                  : detail::Category::OpaqueDoubleSided)
                        : (masked ? detail::Category::Masked : detail::Category::Opaque);
                // Strahlen sehen Teilnetze bis zur Weite der TLAS (R6.6), Durchsichtiges nur für
                // Schatten; Masken und Durchsichtiges prüfen das Alpha des Materials. Verformte
                // bekommen jedes Bild eine neue BLAS.
                const f32 to_camera = math::length(center - math::to_f32(camera - origin));
                const u32 mask =
                    (renderer.cast_shadows ? ray_mask_shadow : 0u) | (blend ? 0u : ray_mask_light);
                RayGeometry ray =
                    mask == 0 || to_camera - radius > ray_reach ? RayGeometry{}
                    : vertices.current != found->vertex_address
                        ? mesh_ray(*found, part, mask, to_camera, vertices.current,
                                   voxel::mix_seed(voxel::mix_seed(entity.id(), found->generation),
                                                   part + 1) |
                                       1)
                        : mesh_ray(*found, part, mask, to_camera);
                ray.alpha_test = ray.key != 0 && (blend || masked);
                const u32 instance_index = set_instance(
                    {.owner = entity.id(), .part = part},
                    {.model = {rows[0], rows[1], rows[2]},
                     .sphere = math::extend(center, radius),
                     .vertices = vertices.current,
                     .meshlets = found->meshlet_address,
                     .words = found->meshlet_address,
                     .first_meshlet = submesh.first_meshlet,
                     .meshlet_count = submesh.meshlet_count,
                     .material = index,
                     .id = id,
                     .first_index = submesh.first_index,
                     .flags = (properties.double_sided ? instance_double_sided : 0u) |
                              (renderer.cast_shadows ? 0u : instance_no_shadow) |
                              (vertices.current != found->vertex_address ? instance_no_decals : 0u),
                     .previous_vertices = vertices.previous},
                    {.category = static_cast<u8>(category),
                     .block = found->indices.block,
                     .index_buffer = found->index_buffer},
                    ray);
                if (blend) {
                    // Je Teilnetz sortiert (TD-43): Mitte des Teilnetzes in der Welt.
                    const math::DVec3 middle =
                        transform.value.transform_point(math::to_f64(submesh.center));
                    blend_draws.push_back(
                        {.instance = instance_index,
                         .distance = static_cast<f32>(math::length(middle - camera))});
                }
                ++stats.draws;
                stats.triangles += submesh.index_count / 3;
            }
        });
}

// --- Renderer -------------------------------------------------------------------------------

rhi::Result<std::unique_ptr<Renderer>> Renderer::create(rhi::Device& device,
                                                        rhi::Format target_format) {
    auto impl = std::make_unique<Impl>(device);
    impl->target_format = target_format;

    if (auto result = impl->create_shaders(); !result) {
        return std::unexpected(result.error());
    }
    const ShadowSettings defaults;
    impl->shadow_bias_constant = defaults.depth_bias_constant;
    impl->shadow_bias_slope = defaults.depth_bias_slope;
    if (auto result = impl->create_pipelines(); !result) {
        return std::unexpected(result.error());
    }

    // Gather liest vier Texel ohne Filter; nur Klemmen am Rand zählt.
    auto sampler = device.create_sampler({.mag_filter = rhi::Filter::Nearest,
                                          .min_filter = rhi::Filter::Nearest,
                                          .mip_filter = rhi::Filter::Nearest,
                                          .address_u = rhi::AddressMode::ClampToEdge,
                                          .address_v = rhi::AddressMode::ClampToEdge});
    if (!sampler) {
        return std::unexpected("Renderer, Sampler der Schatten: " + sampler.error());
    }
    impl->shadow_sampler = *std::move(sampler);
    // Texturen des Terrains wiederholen sich und werden schräg betrachtet.
    auto terrain_sampler = impl->materials.sampler({.anisotropy = 8.0f});
    if (!terrain_sampler) {
        return std::unexpected("Renderer, Sampler des Terrains: " + terrain_sampler.error());
    }
    impl->terrain_sampler = *terrain_sampler;
    // Nachbearbeitung (R6.2): linear, ohne Wiederholung am Rand.
    auto linear_clamp = impl->materials.sampler(
        {.address_u = rhi::AddressMode::ClampToEdge, .address_v = rhi::AddressMode::ClampToEdge});
    if (!linear_clamp) {
        return std::unexpected("Renderer, Sampler der Nachbearbeitung: " + linear_clamp.error());
    }
    impl->linear_clamp = *linear_clamp;
    // Himmelsansicht (R6.4): im Azimut ringsum, in der Höhe geklemmt.
    auto linear_wrap_u = impl->materials.sampler(
        {.address_u = rhi::AddressMode::Repeat, .address_v = rhi::AddressMode::ClampToEdge});
    if (!linear_wrap_u) {
        return std::unexpected("Renderer, Sampler des Himmels: " + linear_wrap_u.error());
    }
    impl->linear_wrap_u = *linear_wrap_u;
    if (auto result = impl->create_sky_resources(); !result) {
        return std::unexpected(result.error());
    }

    const auto buffer = [&](u64 size) -> rhi::Result<std::unique_ptr<rhi::Buffer>> {
        return device.create_buffer({.size = size,
                                     .usage = rhi::BufferUsage::Storage,
                                     .memory = rhi::MemoryUsage::CpuWrite});
    };
    for (u32 i = 0; i < std::max(device.frames_in_flight(), 1u); ++i) {
        auto frame = buffer(sizeof(GpuFrame));
        auto lights = buffer(u64{max_lights} * sizeof(GpuLight));
        auto terrain_materials = buffer(u64{max_terrain_materials} * sizeof(GpuTerrainMaterial));
        if (!frame || !lights || !terrain_materials) {
            return std::unexpected("Renderer, Frame-Puffer: " + (!frame ? frame.error()
                                                                 : !lights
                                                                     ? lights.error()
                                                                     : terrain_materials.error()));
        }
        // Blicke der Schattenkarten und Bitmasken der Zellen (R6.3); die Zellen wachsen mit dem
        // Gitter, ein kleiner Puffer hält den Zeiger im Frame immer gültig.
        auto shadow_views = buffer(u64{detail::max_shadow_views} * sizeof(GpuShadowView));
        auto clusters = device.create_buffer({.size = u64{cluster_words} * sizeof(u32) * 64,
                                              .usage = rhi::BufferUsage::Storage,
                                              .memory = rhi::MemoryUsage::Gpu});
        if (!shadow_views || !clusters) {
            return std::unexpected("Renderer, Puffer der Lichter: " +
                                   (!shadow_views ? shadow_views.error() : clusters.error()));
        }
        // Himmel und Nebel (R6.4): immer gültig, auch ohne Atmosphäre in der Welt.
        auto sky = buffer(sizeof(detail::GpuSky));
        if (!sky) {
            return std::unexpected("Renderer, Puffer des Himmels: " + sky.error());
        }
        impl->sky_buffers.push_back(*std::move(sky));
        // Werte des Grases je Tabelle der Vegetation (R6.5).
        auto grass = buffer(u64{detail::max_plant_sets} * sizeof(detail::GpuGrass));
        if (!grass) {
            return std::unexpected("Renderer, Puffer des Grases: " + grass.error());
        }
        impl->grass_buffers.push_back(*std::move(grass));
        // Arten der Impostors je Tabelle (R6.7).
        auto impostor_kinds = buffer(u64{detail::max_plant_sets} * detail::max_plant_kinds *
                                     sizeof(detail::GpuImpostorKind));
        if (!impostor_kinds) {
            return std::unexpected("Renderer, Puffer der Impostors: " + impostor_kinds.error());
        }
        impl->impostor_kind_buffers.push_back(*std::move(impostor_kinds));
        // Raytracing (R6.6): Werte der Probes je Platz; Einträge der Strahlen entstehen mit der
        // ersten TLAS.
        auto probes = buffer(sizeof(detail::GpuProbes));
        if (!probes) {
            return std::unexpected("Renderer, Puffer der Probes: " + probes.error());
        }
        impl->probe_buffers.push_back(*std::move(probes));
        // Decals (R6.8): immer gültig, auch ohne Decals in der Welt.
        auto decals = buffer(u64{max_decals} * sizeof(GpuDecal));
        if (!decals) {
            return std::unexpected("Renderer, Puffer der Decals: " + decals.error());
        }
        impl->decal_buffers.push_back(*std::move(decals));
        impl->ray_record_buffers.emplace_back();
        impl->ray_record_pending.emplace_back();
        impl->ray_record_all.push_back(1);
        impl->shadow_view_buffers.push_back(*std::move(shadow_views));
        impl->cluster_buffers.push_back(*std::move(clusters));
        impl->frames.push_back(*std::move(frame));
        impl->lights.push_back(*std::move(lights));
        impl->terrain_material_buffers.push_back(*std::move(terrain_materials));
        impl->lines.emplace_back();
        auto pick = device.create_buffer({.size = sizeof(u32),
                                          .usage = rhi::BufferUsage::Storage,
                                          .memory = rhi::MemoryUsage::CpuRead});
        if (!pick) {
            return std::unexpected("Renderer, Puffer der Auswahl: " + pick.error());
        }
        impl->pick_buffers.push_back(*std::move(pick));
        impl->pick_pending.emplace_back();
        impl->driven.emplace_back();
        impl->palette_buffers.emplace_back();
    }
    // Jeder Platz merkt sich, was sich seit seiner letzten Nutzung geändert hat (TD-46).
    impl->instance_table.set_slots(static_cast<u32>(impl->driven.size()));
    return std::unique_ptr<Renderer>{new Renderer{std::move(impl)}};
}

Renderer::Renderer(std::unique_ptr<Impl> impl) : impl_{std::move(impl)} {}
Renderer::~Renderer() {
    // Handles zuerst: Ein letztes GpuModel gibt seinen Speicher in Meshes und Materialien frei,
    // ebenso die Texturen des Terrains.
    impl_->models.clear();
    impl_->color_textures.clear();
    impl_->data_textures.clear();
}

MeshStore& Renderer::meshes() noexcept {
    return impl_->meshes;
}
GeometryBuffer& Renderer::geometry() noexcept {
    return impl_->geometry;
}
MaterialStore& Renderer::materials() noexcept {
    return impl_->materials;
}
rhi::Device& Renderer::device() noexcept {
    return *impl_->device;
}

void Renderer::set_animation(const animation::AnimationSystem* animation) noexcept {
    impl_->animation = animation;
}

void Renderer::set_resources(asset::ResourceManager* resources) noexcept {
    impl_->resources = resources;
    impl_->models.clear();
    impl_->color_textures.clear();
    impl_->data_textures.clear();
}
asset::ResourceManager* Renderer::resources() noexcept {
    return impl_->resources;
}
const GpuMesh* Renderer::find_mesh(const asset::AssetRef& ref) {
    return impl_->mesh(ref);
}
const GpuModel* Renderer::find_model(asset::AssetId id) {
    return impl_->model(id);
}

void Renderer::set_terrain_materials(std::vector<TerrainMaterial> materials) {
    if (materials.size() > max_terrain_materials) {
        log::warn("Renderer: {} Materialien des Terrains, höchstens {} gelten", materials.size(),
                  max_terrain_materials);
        materials.resize(max_terrain_materials);
    }
    impl_->terrain_materials = std::move(materials);
}
const std::vector<TerrainMaterial>& Renderer::terrain_materials() const noexcept {
    return impl_->terrain_materials;
}

rhi::Result<void> Renderer::reload_shaders(const ShaderSource& source) {
    return impl_->reload_shaders(source);
}
DebugDraw& Renderer::debug() noexcept {
    return impl_->debug;
}
const RenderStats& Renderer::stats() const noexcept {
    return impl_->stats;
}

void Renderer::request_pick(u32 x, u32 y) {
    impl_->pick_requested = detail::PickRequest{.x = x, .y = y};
}

std::optional<PickResult> Renderer::take_pick(const world::World& world) {
    if (!impl_->pick_answered) {
        return std::nullopt;
    }
    const PickResult result{.x = impl_->pick_answered->x,
                            .y = impl_->pick_answered->y,
                            .entity = world.entity_from_index(impl_->pick_answer)};
    impl_->pick_answered.reset();
    return result;
}

void Renderer::apply_settings(const RenderSettings& settings) {
    impl_->settings = settings;
    shadows.enabled = settings.shadows;
    shadows.resolution = settings.shadow_resolution;
    occlusion_culling = settings.occlusion_culling;
    temporal_aa = settings.temporal_aa;
    sharpen = settings.sharpen;
    bloom = settings.bloom;
    bloom_levels = settings.bloom_levels;
    auto_exposure = settings.auto_exposure;
    clusters.x = settings.cluster_x;
    clusters.y = settings.cluster_y;
    clusters.z = settings.cluster_z;
    local_shadows.enabled = settings.local_shadows;
    local_shadows.atlas_resolution = settings.shadow_atlas;
    local_shadows.max_spot = settings.spot_shadows;
    local_shadows.max_point = settings.point_shadows;
    sky = settings.sky;
    fog = settings.fog;
    fog_cells = {settings.fog_x, settings.fog_y, settings.fog_z};
    fog_temporal = settings.fog_temporal;
    fog_local_lights = settings.fog_local_lights;
    vegetation = settings.vegetation;
    vegetation_distance = settings.vegetation_distance;
    vegetation_shadows = settings.vegetation_shadows;
    vegetation_density = settings.vegetation_density;
    grass = settings.grass;
    grass_distance = settings.grass_distance;
    grass_density = settings.grass_density;
    ray_tracing = settings.ray_tracing;
    ray_distance = settings.ray_distance;
    blas_budget = settings.blas_budget;
    soft_shadows = settings.soft_shadows;
    soft_shadow_distance = settings.soft_shadow_distance;
    soft_shadow_rays = settings.soft_shadow_rays;
    sun_angle = settings.sun_angle;
    ambient_occlusion = settings.ambient_occlusion;
    ao_radius = settings.ao_radius;
    ao_strength = settings.ao_strength;
    ao_samples = settings.ao_samples;
    ao_rays = settings.ao_rays;
    global_illumination = settings.global_illumination;
    gi_probes = {settings.gi_probes_x, settings.gi_probes_y, settings.gi_probes_z};
    gi_spacing = settings.gi_spacing;
    gi_cascades = settings.gi_cascades;
    gi_rays = settings.gi_rays;
    gi_update_period = settings.gi_update_period;
    denoise = settings.denoise;
    denoise_passes = settings.denoise_passes;
    denoise_history = settings.denoise_history;
    resolution_scale = settings.resolution_scale;
    dynamic_resolution = settings.dynamic_resolution;
    gpu_target_ms = settings.gpu_target_ms;
    min_resolution_scale = settings.min_resolution_scale;
    impostors = settings.impostors;
    impostor_distance = settings.impostor_distance;
    particles = settings.particles;
    particle_budget = settings.particle_budget;
    soft_particles = settings.soft_particles;
    decals = settings.decals;
    light_masks = settings.light_masks;
    camera_effects = settings.camera_effects;
    dof_samples = settings.dof_samples;
    motion_blur_samples = settings.motion_blur_samples;
}

const RenderSettings& Renderer::settings() const noexcept {
    return impl_->settings;
}

void Renderer::add_passes(RenderGraph& graph, world::World& world, TextureHandle target) {
    NGINE_PROFILE_SYSTEM("Renderer::add_passes");
    Impl& r = *impl_;
    const rhi::Extent2D output_extent = graph.texture_desc(target).extent;
    verify(graph.texture_desc(target).format == r.target_format,
           "Renderer::add_passes: Ziel hat nicht das Format aus create()");
    const f32 aspect = static_cast<f32>(output_extent.width) /
                       static_cast<f32>(std::max(output_extent.height, 1u));

    // Puffer dieses Frames: frei, weil reihum so viele benutzt werden wie Frames im Flug.
    const usize slot = r.next_frame;
    r.next_frame = (r.next_frame + 1) % r.frames.size();
    rhi::Buffer& frame_buffer = *r.frames[slot];
    rhi::Buffer& light_buffer = *r.lights[slot];
    r.stats = {};
    // Modelle, die zwei Frames lang niemand brauchte, loslassen.
    ++r.frame_number;
    r.geometry.end_frame();
    std::erase_if(r.models,
                  [&](const auto& entry) { return entry.second.last_used + 2 < r.frame_number; });

    // Antwort einer Auswahl, die dieser Platz vor frames_in_flight Frames angefragt hat; die GPU
    // ist damit fertig.
    if (r.pick_pending[slot]) {
        u32 id = 0;
        r.pick_buffers[slot]->read(0, std::as_writable_bytes(std::span{&id, 1}));
        r.pick_answered = r.pick_pending[slot];
        r.pick_answer = id;
        r.pick_pending[slot].reset();
    }
    // Statistik der GPU aus demselben Platz.
    r.read_driven_stats(slot);
    r.stats.meshlets_drawn = r.gpu_stats[4];
    r.stats.triangles_drawn = r.gpu_stats[5];
    r.stats.culled_frustum = r.gpu_stats[1];
    r.stats.culled_backface = r.gpu_stats[2];
    r.stats.culled_occluded = r.gpu_stats[3];

    const std::optional<CameraView> camera = camera_override ? camera_override : find_camera(world);
    const math::DVec3 origin = camera ? camera->position : math::DVec3{};
    const Vec3 forward = camera ? -camera->rotation[2] : Vec3{0.0f, 0.0f, -1.0f};
    // Anker der Instanzen (TD-46): folgt der Kamera nur in Sprüngen, dann ändern sich alle.
    const std::optional<math::DVec3> previous_anchor = r.anchor;
    if (camera) {
        r.anchor = next_anchor(r.anchor, origin);
    }
    const math::DVec3 anchor = r.anchor.value_or(math::DVec3{});
    r.anchor_shift = previous_anchor ? math::to_f32(*previous_anchor - anchor) : Vec3{};

    // Bildaufbau (R6.2): Was die Nachbearbeitung tut, Jitter der TAA in der Matrix dieses Frames.
    // Ohne Kamera gibt es nichts zu glätten.
    const detail::PostFrame post = r.post_frame(camera, *this);
    // Auflösung der Szene (R6.7): kleiner als das Ziel nur mit TAA, das hochskaliert; mit
    // dynamischer Auflösung nach der GPU-Zeit.
    f32 scale = 1.0f;
    if (post.taa) {
        const f32 highest = std::clamp(resolution_scale, 0.25f, 1.0f);
        if (dynamic_resolution) {
            if (!r.dynamic_resolution_on) {
                r.dynamic_resolution.reset(highest);
                r.dynamic_resolution_on = true;
            }
            scale = gpu_time
                        ? r.dynamic_resolution.update(*gpu_time, gpu_target_ms,
                                                      min_resolution_scale, highest)
                        : std::clamp(r.dynamic_resolution.scale(),
                                     std::clamp(min_resolution_scale, 0.25f, highest), highest);
        } else {
            scale = highest;
        }
    }
    if (!post.taa || !dynamic_resolution) {
        r.dynamic_resolution_on = false;
    }
    const rhi::Extent2D extent = scene_extent(output_extent, scale);
    const bool upscaled =
        extent.width != output_extent.width || extent.height != output_extent.height;
    r.stats.scene_width = extent.width;
    r.stats.scene_height = extent.height;
    r.stats.resolution_scale = upscaled ? scale : 1.0f;
    const Mat4 unjittered = camera ? view_projection(*camera, aspect) : Mat4{};
    const math::Vec2 jitter =
        post.taa ? taa_jitter(r.frame_number, extent.width, extent.height,
                              upscaled ? upscale_jitter_phases(scale) : jitter_phases)
                 : math::Vec2{};
    Mat4 jittered = unjittered;
    // clip.xy += jitter * clip.w: Zeilen x und y bekommen das Vielfache der Zeile w.
    for (u32 column = 0; column < 4; ++column) {
        jittered[column].x += jitter.x * unjittered[column].w;
        jittered[column].y += jitter.y * unjittered[column].w;
    }
    if (!r.motion_valid || !camera) {
        r.motion_view_projection = unjittered;
        r.motion_origin = origin;
        r.motion_jitter = jitter;
    }

    // Zeit der Welt für flackernde Lichter (R6.3): vorgegeben (Clients: Zeit des Servers) oder
    // aus den eigenen Frames.
    {
        const f64 now = seconds_now();
        if (r.last_world_clock && !world_time) {
            r.own_world_time += frame_time ? static_cast<f64>(*frame_time)
                                           : std::clamp(now - *r.last_world_clock, 0.0, 0.25);
        }
        r.last_world_clock = now;
    }
    const f64 time = world_time.value_or(r.own_world_time);
    // Wind (R6.5): Feld dieses und des letzten Frames; ohne Wind in der Welt oder mit
    // Renderer::wind aus steht alles still.
    r.wind = wind && camera ? find_wind(world) : std::nullopt;
    r.wind_values =
        r.wind ? wind_frame(*r.wind, origin, time, r.wind_time.value_or(time)) : WindFrame{};
    r.wind_time = time;
    // Himmel und Nebel (R6.4): Tageszeit und Atmosphäre der Welt in den Puffer dieses Platzes.
    const detail::SkyFrame sky_frame = r.prepare_sky(world, camera, *this, extent, slot, time);

    // Lichter und Sonne.
    LightList lights = collect_lights(world, origin, time);
    r.stats.lights = static_cast<u32>(lights.lights.size()) + (lights.sun ? 1u : 0u);
    // Lichtmasken und Lichtprofile (R6.8): Texturen der Lichter, sobald sie geladen sind.
    if (light_masks) {
        r.stats.masked_lights = r.resolve_light_masks(lights);
    }
    const bool shadows_on = camera && shadows.enabled && lights.sun && lights.sun->cast_shadows;
    const u32 resolution = std::clamp(shadows.resolution, 16u, 8192u);
    std::array<Cascade, cascade_count> cascades{};
    if (shadows_on) {
        ShadowSettings settings = shadows;
        settings.resolution = resolution;
        cascades = fit_cascades({.position = camera->position,
                                 .rotation = camera->rotation,
                                 .fov_y = camera->camera.fov_y,
                                 .aspect = aspect,
                                 .near_plane = camera->camera.near_plane},
                                lights.sun->to_sun, settings);
        if (shadows.depth_bias_constant != r.shadow_bias_constant ||
            shadows.depth_bias_slope != r.shadow_bias_slope) {
            if (auto result = r.create_shadow_pipelines(shadows.depth_bias_constant,
                                                        shadows.depth_bias_slope);
                !result) {
                log::error("{}", result.error());
            }
        }
    }

    // Schatten der Spot- und Punktlichter (R6.3): Auswahl nach Budget, Kacheln im Atlas, Blicke
    // für Zeichnen und Lesen. Die Lichter erfahren ihren ersten Blick in spot.z.
    const u32 atlas_resolution = std::clamp(local_shadows.atlas_resolution, 256u, 8192u);
    std::vector<GpuShadowView> shadow_views(cascade_count);
    std::vector<Mat4> local_matrices;
    r.local_tiles.clear();
    if (camera && local_shadows.enabled && !lights.shadows.empty()) {
        const std::array<Vec4, 6> planes = frustum_planes(unjittered);
        const std::vector<ShadowAssignment> chosen =
            select_shadow_lights(lights.shadows, planes, local_shadows);
        for (const ShadowAssignment& assignment : chosen) {
            const auto request =
                std::ranges::find(lights.shadows, assignment.light, &ShadowRequest::light);
            const auto first = static_cast<u32>(shadow_views.size());
            const u32 faces = assignment.type == LightType::Spot ? 1u : 6u;
            for (u32 face = 0; face < faces; ++face) {
                const AtlasTile tile = assignment.type == LightType::Spot
                                           ? spot_tile(atlas_resolution, assignment.slot)
                                           : point_tile(atlas_resolution, assignment.slot, face);
                const Mat4 matrix = assignment.type == LightType::Spot
                                        ? spot_shadow_matrix(*request)
                                        : point_shadow_matrix(*request, face, tile.size);
                const f32 fov = assignment.type == LightType::Spot ? spot_shadow_fov(*request)
                                                                   : point_shadow_fov(tile.size);
                r.local_tiles.push_back(
                    {.job = detail::first_local_job + static_cast<u32>(r.local_tiles.size()),
                     .view = static_cast<u32>(shadow_views.size()),
                     .tile = tile});
                shadow_views.push_back(
                    shadow_view(matrix, tile, atlas_resolution, fov, shadow_near(*request)));
                local_matrices.push_back(matrix);
            }
            lights.lights[assignment.light].spot.z = static_cast<f32>(first);
            if (assignment.type == LightType::Spot) {
                ++r.stats.shadow_spots;
            } else {
                ++r.stats.shadow_points;
            }
        }
    }
    r.job_total = detail::first_local_job + static_cast<u32>(r.local_tiles.size());
    if (!lights.lights.empty()) {
        light_buffer.write(0, std::as_bytes(std::span{lights.lights}));
    }

    // Decals (R6.8): die nächsten im Blick, in den Zellen hinter den Lichtern.
    const u32 decal_count =
        camera && decals ? r.collect_decals(world, origin, frustum_planes(unjittered), slot) : 0u;
    r.stats.decals = decal_count;

    // Zellen der Lichter (R6.3): Gitter in Größe des Bilds, Bitmasken auf der GPU; seit R6.8
    // dahinter die Bitmasken der Decals.
    ClusterGrid grid = clusters;
    grid.x = std::clamp(grid.x, 1u, 128u);
    grid.y = std::clamp(grid.y, 1u, 128u);
    grid.z = std::clamp(grid.z, 1u, 128u);
    grid.near = std::max(grid.near, 0.01f);
    grid.far = std::max(grid.far, grid.near * 2.0f);
    const bool clustered =
        camera && clustered_lights && (!lights.lights.empty() || decal_count > 0);
    const u64 mask_bytes = u64{grid.count()} * (cluster_words + decal_words) * sizeof(u32);
    if (clustered && r.cluster_buffers[slot]->size() < mask_bytes) {
        // Der alte Puffer wird erst freigegeben, wenn die GPU fertig ist (Löschliste).
        auto created = r.device->create_buffer({.size = mask_bytes,
                                                .usage = rhi::BufferUsage::Storage,
                                                .memory = rhi::MemoryUsage::Gpu});
        if (created) {
            r.cluster_buffers[slot] = *std::move(created);
        } else {
            log::error("Renderer, Zellen der Lichter: {}", created.error());
        }
    }
    const bool clusters_ready = clustered && r.cluster_buffers[slot]->size() >= mask_bytes;
    const f32 log_ratio = std::log(grid.far / grid.near);
    const f32 tan_y = camera ? std::tan(camera->camera.fov_y * 0.5f) : 1.0f;
    detail::ClusterPush cluster_push{
        .frame = frame_buffer.device_address(),
        .masks = r.cluster_buffers[slot]->device_address(),
        .right = math::extend(camera ? camera->rotation[0] : Vec3{1.0f, 0.0f, 0.0f}, 0.0f),
        .up = math::extend(camera ? camera->rotation[1] : Vec3{0.0f, 1.0f, 0.0f}, 0.0f),
        .forward = math::extend(forward, 0.0f),
        .params = {tan_y * aspect, tan_y, grid.near, log_ratio},
        .grid = {grid.x, grid.y, grid.z, static_cast<u32>(lights.lights.size())},
        .decals = {decal_count, 0, 0, 0},
    };
    r.stats.clusters = clusters_ready ? grid.count() : 0;

    // Frame-Daten: Kamera, Licht, Kaskaden. Die Indizes der Schattenkarten kennt erst der Pass.
    {
        const Mat4 rows = math::transpose(jittered);
        GpuFrame frame{
            .view_projection = {rows[0], rows[1], rows[2], rows[3]},
            .sun_direction =
                math::extend(lights.sun ? lights.sun->to_sun : Vec3{0.0f, 1.0f, 0.0f}, 0.0f),
            .sun_color = math::extend(lights.sun ? lights.sun->radiance : Vec3{}, 0.0f),
            .sky_color = math::extend(lighting.sky_color, 1.0f),
            .ground_color = math::extend(lighting.ground_color, 1.0f),
            .camera_forward = math::extend(forward, 0.0f),
            .anchor_offset = math::extend(math::to_f32(anchor - origin), 0.0f),
            .previous_offset = math::extend(math::to_f32(origin - r.motion_origin), 0.0f),
            .jitter = {jitter.x, jitter.y, r.motion_jitter.x, r.motion_jitter.y},
        };
        const Mat4 previous_rows = math::transpose(r.motion_view_projection);
        const Mat4 inverse_rows = math::transpose(camera ? math::inverse(unjittered) : Mat4{});
        for (u32 i = 0; i < 4; ++i) {
            frame.previous_view_projection[i] = previous_rows[i];
            frame.inverse_view_projection[i] = inverse_rows[i];
        }
        for (u32 i = 0; i < cascade_count; ++i) {
            frame.cascade_far[i] = cascades[i].split_far;
            frame.cascade_blend[i] = cascades[i].blend_start;
            frame.cascade_texel[i] = cascades[i].texel_size;
            const Mat4 cascade_rows = math::transpose(cascades[i].view_projection);
            for (u32 row = 0; row < 3; ++row) {
                frame.cascade_rows[i * 3 + row] = cascade_rows[row];
            }
            // Dieselbe Matrix als Blick für das Zeichnen der Kaskade (R6.3).
            for (u32 row = 0; row < 4; ++row) {
                shadow_views[i].rows[row] = cascade_rows[row];
            }
            frame.shadow_maps[i] = rhi::invalid_index;
        }
        r.shadow_view_buffers[slot]->write(0, std::as_bytes(std::span{shadow_views}));
        frame.shadow_views = r.shadow_view_buffers[slot]->device_address();
        frame.cluster_grid[0] = grid.x;
        frame.cluster_grid[1] = grid.y;
        frame.cluster_grid[2] = grid.z;
        frame.cluster_grid[3] = (clusters_ready ? 1u : 0u) | (show_light_count ? 2u : 0u);
        frame.cluster_params = {grid.near, static_cast<f32>(grid.z) / log_ratio,
                                static_cast<f32>(grid.x) / static_cast<f32>(extent.width),
                                static_cast<f32>(grid.y) / static_cast<f32>(extent.height)};
        frame.cluster_masks = r.cluster_buffers[slot]->device_address();
        frame.sky = r.sky_buffers[slot]->device_address();
        frame.wind = r.wind_values.wind;
        frame.wind_noise = r.wind_values.noise;
        frame.wind_previous = r.wind_values.previous;
        frame.local_shadows[0] = rhi::invalid_index;
        frame.local_shadows[1] = atlas_resolution;
        frame.local_shadows[2] = std::bit_cast<u32>(local_shadows.normal_offset);
        frame.local_shadows[3] = static_cast<u32>(shadow_views.size());
        frame.options[0] = static_cast<u32>(lights.lights.size());
        frame.options[1] = shadows_on ? 1u : 0u;
        frame.options[2] = show_cascades ? 1u : 0u;
        frame.options[3] = r.shadow_sampler->index();
        frame.shadow_params = {shadows.normal_offset, 1.0f / static_cast<f32>(resolution),
                               static_cast<f32>(resolution), 0.0f};
        frame.lights = light_buffer.device_address();
        // Decals (R6.8), Sampler der Decals und Lichtmasken.
        frame.decals = r.decal_buffers[slot]->device_address();
        frame.decal_flags = clusters_ready && decal_count > 0 ? frame_decal_cells : 0u;
        frame.effects[0] = decal_count;
        frame.effects[1] = decal_count > 0 ? r.decal_atlas : rhi::invalid_index;
        frame.effects[2] = r.linear_clamp;
        frame.effects[3] = r.linear_wrap_u;
        frame_buffer.write(0, std::as_bytes(std::span{&frame, 1}));
    }

    // Instanzen setzen und zu Gruppen von Meshlets ordnen (R3.5). Seit R6.1 bleiben sie auf der
    // GPU (TD-46): Die Tabelle merkt sich Änderungen, die Gruppen entstehen nur bei neuer Struktur.
    r.blend_draws.clear();
    r.skin_jobs.clear();
    r.palette_data.clear();
    r.instance_table.begin_frame();
    // Raytracing (R6.6): Nur mit Weite bekommen Instanzen Geometrie für Strahlen.
    const bool rays_wanted =
        camera.has_value() && ray_tracing && r.ray_capable() && r.tlas_fill != nullptr;
    r.ray_reach = rays_wanted ? std::max(ray_distance, 1.0f) : 0.0f;
    if (camera) {
        r.collect_terrain(world, anchor, origin);
        // Bäume, Büsche und Gras der gezeichneten Chunks (R6.5).
        r.collect_vegetation(*this, anchor, origin, frustum_planes(unjittered), slot);
        r.collect_meshes(world, anchor, origin, slot);
    } else {
        r.drawn_chunks.clear();
        r.grass_draws.clear();
        r.impostor_draws.clear();
    }
    r.instance_table.end_frame();
    // Erst nach dem Sammeln: Eine neue Tabelle der Vegetation legt dort ihre Materialien an, und
    // die Instanzen dieses Frames zeigen schon darauf (R7.2).
    r.materials.flush();
    r.finish_skinning(slot);
    r.build_groups();
    r.stats.instances = r.instance_table.size();
    r.stats.instances_changed = r.instance_table.changed_last_frame();
    const u64 terrain_materials = r.write_terrain_materials(slot, r.stats.terrain_chunks > 0);

    // Debug-Linien relativ zur Kamera; die Liste gilt nur für diesen Frame.
    // Zuerst die Linien mit Tiefentest, dahinter die über allem.
    r.line_count = 0;
    r.top_line_count = 0;
    u64 lines_address = 0;
    if (camera && (!r.debug.lines().empty() || !r.debug.top_lines().empty())) {
        std::vector<GpuDebugLine> prepared =
            prepare_lines(r.debug.lines(), origin, forward, camera->camera.near_plane);
        const usize depth_tested = prepared.size();
        const std::vector<GpuDebugLine> top =
            prepare_lines(r.debug.top_lines(), origin, forward, camera->camera.near_plane);
        prepared.insert(prepared.end(), top.begin(), top.end());
        if (!prepared.empty()) {
            if (auto buffer = r.line_buffer(slot, prepared.size())) {
                (*buffer)->write(0, std::as_bytes(std::span{prepared}));
                lines_address = (*buffer)->device_address();
                r.line_count = static_cast<u32>(depth_tested);
                r.top_line_count = static_cast<u32>(top.size());
            } else {
                log::error("Renderer, Puffer der Debug-Linien: {}", buffer.error());
            }
        }
    }
    r.stats.debug_lines = r.line_count + r.top_line_count;
    r.debug.clear();

    // Pfad und Hi-Z dieses Frames.
    const bool mesh_shaders = use_mesh_shaders && r.mesh_capable();
    r.stats.mesh_shaders = mesh_shaders;
    const bool occlusion = camera.has_value() && occlusion_culling && r.ensure_hiz(extent);
    // Prüfen mit derselben Matrix, mit der gezeichnet wird (mit Jitter).
    const Mat4 camera_matrix = jittered;
    const bool previous_hiz = occlusion && r.previous_valid;
    const u32 hiz_current = r.hiz_next;
    const u32 hiz_previous = 1 - hiz_current;
    const u32 hiz_levels = occlusion ? static_cast<u32>(r.hiz_sets[hiz_current].levels.size()) : 0;

    // Sichten: Kamera (zwei Phasen), Kaskaden, ID-Puffer, Kacheln der lokalen Schatten (R6.3).
    std::vector<GpuView> views(r.job_total);
    const auto fill_view = [&](GpuView& view, const Mat4& matrix, u32 flags) {
        const std::array<Vec4, 6> planes = frustum_planes(matrix);
        std::ranges::copy(planes, std::begin(view.planes));
        const Mat4 rows = math::transpose(matrix);
        for (u32 i = 0; i < 4; ++i) {
            view.view_projection[i] = rows[i];
        }
        view.params[0] = flags;
    };
    fill_view(views[0], camera_matrix, view_cone | (previous_hiz ? view_previous_hiz : 0u));
    if (occlusion) {
        const Mat4 previous_rows = math::transpose(r.previous_view_projection);
        for (u32 i = 0; i < 4; ++i) {
            views[0].previous_view_projection[i] = previous_rows[i];
        }
        views[0].previous_offset = math::extend(math::to_f32(origin - r.previous_origin), 0.0f);
        for (u32 level = 0; level < hiz_levels; ++level) {
            views[0].hiz_current[level] = r.hiz_sets[hiz_current].levels[level]->sampled_index();
            views[0].hiz_previous[level] = r.hiz_sets[hiz_previous].levels[level]->sampled_index();
        }
        views[0].params[1] = hiz_levels;
        views[0].params[2] = r.hiz_size.width;
        views[0].params[3] = r.hiz_size.height;
    }
    views[1] = views[0];
    views[1].params[0] |= view_phase_two;
    for (u32 i = 0; i < cascade_count; ++i) {
        fill_view(views[2 + i], cascades[i].view_projection, view_shadow);
    }
    fill_view(views[6], camera_matrix, view_cone);
    for (usize i = 0; i < local_matrices.size(); ++i) {
        fill_view(views[detail::first_local_job + i], local_matrices[i], view_shadow);
    }
    const bool driven_ok = r.write_driven(slot, views, mesh_shaders);
    // BLAS, TLAS und Probes dieses Frames; trägt TLAS, Probes und Schalter in den Frame-Puffer.
    const detail::RayFrame rays =
        r.prepare_rays(*this, rays_wanted && driven_ok, camera.has_value(), shadows_on, slot,
                       origin, anchor, frame_buffer);

    // Partikel (R6.8): Emitter mit Bereichen und Werten dieses Bilds.
    const detail::ParticleFrame particle_frame =
        r.prepare_particles(world, *this, camera.has_value() && driven_ok, origin, anchor, time,
                            camera ? camera->camera.near_plane : 0.1f, slot);

    const detail::FrameInfo frame{.frame_buffer = &frame_buffer,
                                  .frame_address = frame_buffer.device_address(),
                                  .shadows_on = shadows_on,
                                  .shadow_resolution = resolution,
                                  .extent = extent,
                                  .output_extent = output_extent,
                                  .lines_address = lines_address,
                                  .sky_color = lighting.sky_color,
                                  .exposure = camera ? camera->camera.exposure : 1.0f,
                                  .terrain_materials = terrain_materials,
                                  .driven = &r.driven[slot],
                                  .mesh_shaders = mesh_shaders,
                                  .occlusion = occlusion && driven_ok,
                                  .hiz_current = hiz_current,
                                  .hiz_extent = r.hiz_size,
                                  .hiz_levels = hiz_levels,
                                  .atlas_resolution = atlas_resolution,
                                  .cluster_count = clusters_ready ? grid.count() : 0,
                                  .clusters = cluster_push,
                                  .sky = sky_frame,
                                  .rays = rays,
                                  .particles = particle_frame};
    if (!driven_ok) {
        // Ohne Puffer nichts zeichnen; Himmel und Linien bleiben. Die Gruppen entstehen im
        // nächsten Frame neu. Ohne Kacheln liest auch niemand den Atlas.
        r.local_tiles.clear();
        r.groups.clear();
        r.regions.clear();
        r.category_groups = {};
        r.blend_draws.clear();
        r.groups_structure.reset();
    }

    // Puffer und Hi-Z im Graph. Die Stufen des Hi-Z leben über Frames; nach dem ersten Bau sind
    // sie im Zustand ShaderRead.
    RendererCore::DrivenHandles handles;
    detail::DrivenBuffers& buffers = r.driven[slot];
    const bool have_buffers = buffers.counters != nullptr;
    if (have_buffers) {
        handles.counters = graph.import_buffer("Counters", *buffers.counters,
                                               ResourceState::Undefined, ResourceState::Undefined);
        if (!mesh_shaders) {
            handles.commands = graph.import_buffer(
                "Commands", *buffers.commands, ResourceState::Undefined, ResourceState::Undefined);
        }
    }
    if (frame.occlusion) {
        const auto import_set = [&](detail::HizSet& set, std::vector<TextureHandle>& handles_out) {
            const ResourceState initial =
                set.valid ? ResourceState::ShaderRead : ResourceState::Undefined;
            for (const auto& level : set.levels) {
                handles_out.push_back(
                    graph.import_texture("Hi-Z", *level, initial, ResourceState::ShaderRead));
            }
        };
        import_set(r.hiz_sets[hiz_current], handles.hiz_current);
        if (previous_hiz) {
            import_set(r.hiz_sets[hiz_previous], handles.hiz_previous);
        }
    }

    std::array<TextureHandle, cascade_count> shadow_maps{};
    RendererCore::ForwardTargets drawn;
    // Verformte Eckpunkte vor allem, was sie liest (R4.6).
    r.add_skinning_pass(graph);
    if (have_buffers && driven_ok) {
        // Strukturen für Strahlen nach dem Skinning, vor allem, was Strahlen schießt (R6.6).
        r.add_ray_pass(graph, frame, slot);
        r.add_clear_pass(graph, frame, handles.counters);
        if (!mesh_shaders) {
            std::vector<detail::Job> jobs{detail::Job::Forward};
            if (shadows_on) {
                jobs.insert(jobs.end(), {detail::Job::Shadow0, detail::Job::Shadow1,
                                         detail::Job::Shadow2, detail::Job::Shadow3});
            }
            for (const detail::LocalShadowTile& tile : r.local_tiles) {
                jobs.push_back(static_cast<detail::Job>(tile.job));
            }
            if (r.pick_requested) {
                jobs.push_back(detail::Job::Pick);
            }
            r.add_cull_pass(graph, "Cull", frame, jobs, handles.commands, handles.counters,
                            handles.hiz_previous);
        }
        shadow_maps = r.add_shadow_passes(graph, frame, handles);
        const TextureHandle atlas = r.add_local_shadow_pass(graph, frame, handles);
        const BufferHandle cluster_masks = r.add_cluster_pass(graph, frame, slot);
        const RendererCore::SkyHandles sky_handles =
            r.add_sky_passes(graph, frame, shadow_maps, atlas, cluster_masks);
        // Indirektes Licht (R6.6): Probes nach dem Umgebungslicht des Himmels.
        const RendererCore::ProbeHandles probe_handles =
            r.add_probe_passes(graph, frame, sky_handles.sh);
        const RendererCore::LightInputs inputs{.shadow_maps = shadow_maps,
                                               .atlas = atlas,
                                               .clusters = cluster_masks,
                                               .sky = sky_handles,
                                               .probes = probe_handles};
        drawn = r.add_forward_passes(graph, frame, inputs, handles);
        // Partikel nach allem Undurchsichtigen und Durchsichtigen (R6.8).
        r.add_particle_passes(graph, frame, inputs, drawn, slot);
    } else {
        const detail::FrameInfo empty_frame = [&] {
            detail::FrameInfo copy = frame;
            copy.shadows_on = false;
            copy.occlusion = false;
            return copy;
        }();
        const BufferHandle cluster_masks = r.add_cluster_pass(graph, empty_frame, slot);
        const RendererCore::SkyHandles sky_handles =
            r.add_sky_passes(graph, empty_frame, shadow_maps, {}, cluster_masks);
        drawn = r.add_forward_passes(graph, empty_frame,
                                     {.shadow_maps = shadow_maps,
                                      .atlas = {},
                                      .clusters = cluster_masks,
                                      .sky = sky_handles},
                                     handles);
    }
    // TAA, Bloom und Belichtung (R6.2), dann Tone Mapping mit Farbkorrektur.
    const RendererCore::PostTargets image = r.add_post_passes(graph, frame, post, drawn);
    r.add_tonemap_pass(graph, frame, post, image, target);

    // Auswahl per Klick: ID-Puffer in Größe des Ziels und ein Pixel davon in den Puffer dieses
    // Platzes. Ohne Kamera oder außerhalb des Ziels ist die Antwort sofort „nichts“.
    if (r.pick_requested) {
        const detail::PickRequest request = *r.pick_requested;
        r.pick_requested.reset();
        if (!camera || request.x >= output_extent.width || request.y >= output_extent.height ||
            !have_buffers || !driven_ok) {
            r.pick_answered = request;
            r.pick_answer = 0;
        } else {
            // Der ID-Puffer hat die Größe der Szene (R6.7): Pixel des Ziels umrechnen, die Antwort
            // nennt weiter das angefragte Pixel.
            const detail::PickRequest scene_pixel{
                .x = std::min(static_cast<u32>(static_cast<u64>(request.x) * extent.width /
                                               output_extent.width),
                              extent.width - 1),
                .y = std::min(static_cast<u32>(static_cast<u64>(request.y) * extent.height /
                                               output_extent.height),
                              extent.height - 1)};
            r.add_pick_passes(graph, slot, request, scene_pixel, frame, handles);
        }
    }
    if (have_buffers && driven_ok) {
        r.add_stats_pass(graph, frame, handles.counters);
    }

    // Matrix, Kamera und Jitter dieses Frames gelten im nächsten als die des letzten.
    r.motion_valid = camera.has_value();
    r.motion_view_projection = unjittered;
    r.motion_origin = origin;
    r.motion_jitter = jitter;

    // Hi-Z dieses Frames gilt im nächsten als das des letzten.
    if (frame.occlusion) {
        r.hiz_sets[hiz_current].valid = true;
        r.hiz_next = hiz_previous;
        r.previous_view_projection = camera_matrix;
        r.previous_origin = origin;
        r.previous_valid = true;
    } else {
        r.previous_valid = false;
    }
}

} // namespace ngine::render
