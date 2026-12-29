module;

#include <array>
#include <memory>
#include <span>
#include <unordered_map>
#include <vector>

// Terrain im Renderer (TD-36): Chunks der Terrains als Instanzen (R3.5) und ihre Materialtabelle
// mit Texturen aus dem Ressourcen-Manager (R3.2).
module ngine.render;

import ngine.core;
import ngine.math;
import ngine.rhi;
import ngine.asset;
import ngine.voxel;
import ngine.world;
import ngine.terrain;
import :renderer_detail;
import :raytracing;

namespace ngine::render {

using math::Vec3;
using math::Vec4;

std::vector<TerrainMaterial> terrain_materials_from(const terrain::TerrainMaterials& table) {
    std::vector<TerrainMaterial> result;
    result.reserve(table.materials.size());
    for (const terrain::TerrainMaterial& material : table.materials) {
        result.push_back({.name = material.name,
                          .color = material.color,
                          .roughness = material.roughness,
                          .scale = material.scale,
                          .normal_scale = material.normal_scale,
                          .albedo = material.albedo,
                          .normal = material.normal});
    }
    return result;
}

std::vector<TerrainMaterial> default_terrain_materials() {
    // Seit R4.3 aus der eingebauten Tabelle der Welt (eine Quelle für Renderer und Physik).
    return terrain_materials_from(terrain::standard_terrain_materials());
}

const TerrainMaterial& terrain_material_or_missing(const std::vector<TerrainMaterial>& materials,
                                                   usize index) {
    static const TerrainMaterial missing{.name = "Missing", .color = {0.8f, 0.1f, 0.8f}};
    return index < materials.size() ? materials[index] : missing;
}

void RendererCore::collect_terrain(world::World& world, math::DVec3 origin, math::DVec3 camera) {
    drawn_chunks.clear();
    world.each<const world::WorldTransform, const terrain::TerrainState>(
        [&](world::Entity entity, const world::WorldTransform& transform,
            const terrain::TerrainState& state) {
            if (!state.data) {
                return;
            }
            const auto& chunks =
                terrain_meshes.sync(*state.data, frame_number, stats.terrain_uploads);
            // Chunks liegen achsenparallel an der Position der Entity (ADR 0038).
            const math::DVec3 base = transform.position();
            const auto id = static_cast<u32>(entity.id());
            for (const auto& [coord, chunk] : chunks) {
                if (!chunk.vertices.valid() || chunk.meshlet_count == 0) {
                    continue;
                }
                const auto scale =
                    static_cast<f32>(voxel::voxel_size * static_cast<f64>(1u << coord.level));
                const math::DVec3 local = voxel::chunk_position(coord);
                const Vec3 corner = math::to_f32(base + local - origin);
                // Hüllkugel des Chunks samt Randzellen.
                const f32 half = static_cast<f32>(voxel::chunk_voxels) * 0.5f * scale;
                GpuInstance instance{
                    .model = {Vec4{scale, 0.0f, 0.0f, corner.x}, Vec4{0.0f, scale, 0.0f, corner.y},
                              Vec4{0.0f, 0.0f, scale, corner.z}},
                    .sphere =
                        math::extend(corner + Vec3{half, half, half}, (half + scale) * 1.7321f),
                    .offset = math::extend(math::to_f32(local), scale),
                    .vertices = chunk.vertex_address,
                    .meshlets = chunk.meshlet_address,
                    .words = chunk.meshlet_address,
                    .meshlet_count = chunk.meshlet_count,
                    .id = id,
                    .palette = {chunk.palette[0], chunk.palette[1]},
                    .first_index = chunk.first_index,
                };
                // Schlüssel: Terrain, Koordinate und Stufe des Chunks; das hohe Bit trennt Chunks
                // von Teilnetzen derselben Entity.
                const InstanceKey key{
                    .owner = entity.id(),
                    .part = (u64{static_cast<u32>(coord.x)} << 32) | static_cast<u32>(coord.z),
                    .detail = (u64{1} << 63) | (u64{static_cast<u32>(coord.y)} << 8) | coord.level};
                instance.previous_vertices = instance.vertices;
                // Strahlen (R6.6): Chunks der Stufen 0 und 1 in der Weite der TLAS, mit einem Rand,
                // damit die BLAS nicht bei jedem Schritt an der Grenze wechselt.
                RayGeometry ray;
                const f32 to_camera =
                    math::length(math::to_f32(base + local - camera) + Vec3{half, half, half});
                if (coord.level <= 1 && ray_reach > 0.0f &&
                    to_camera - half * 1.7321f < ray_reach && chunk.index_count >= 3 &&
                    chunk.index_buffer != nullptr) {
                    ray = {.key = voxel::mix_seed(chunk.vertex_address, chunk.version),
                           .triangles = {.vertex_address = chunk.vertex_address,
                                         .vertex_stride = static_cast<u32>(sizeof(voxel::Vertex)),
                                         .max_vertex = static_cast<u32>(chunk.vertices.size /
                                                                        static_cast<u32>(sizeof(
                                                                            voxel::Vertex))) -
                                                       1,
                                         .index_address = chunk.index_buffer->device_address() +
                                                          u64{chunk.first_index} * sizeof(u32),
                                         .triangle_count = chunk.index_count / 3},
                           .mask = ray_mask_shadow | ray_mask_light,
                           .kind = ray_kind_terrain,
                           .priority = to_camera};
                }
                (void)set_instance(key, instance,
                                   {.category = static_cast<u8>(detail::Category::Terrain),
                                    .block = chunk.indices.block,
                                    .index_buffer = chunk.index_buffer},
                                   ray);
                // Pflanzen und Gras folgen den Chunks, die gezeichnet werden (R6.5).
                drawn_chunks.push_back({.data = state.data.get(),
                                        .entity = entity.id(),
                                        .base = base,
                                        .coord = coord,
                                        .gpu = &chunk});
                ++stats.terrain_chunks;
                ++stats.draws;
                stats.triangles += chunk.index_count / 3;
            }
        });
    terrain_meshes.collect(frame_number);
}

u64 RendererCore::write_terrain_materials(usize slot, bool any_terrain) {
    rhi::Buffer& buffer = *terrain_material_buffers[slot];
    if (!any_terrain) {
        return buffer.device_address();
    }
    // Index einer Textur, sobald sie geladen und hochgeladen ist; beginnt sonst das Laden.
    const auto resolve = [&]<typename T>(std::unordered_map<asset::AssetId, asset::Handle<T>>& map,
                                         asset::AssetId id) -> u32 {
        if (id == 0 || resources == nullptr) {
            return rhi::invalid_index;
        }
        auto [it, inserted] = map.try_emplace(id);
        if (inserted || !it->second) {
            it->second = resources->load<T>(id);
        }
        const T* texture = it->second.get();
        if (texture == nullptr || !device->upload_done(texture->ticket())) {
            return rhi::invalid_index;
        }
        return texture->index();
    };
    // Immer die ganze Tabelle schreiben: Voxel können Nummern tragen, die die Tabelle nicht kennt,
    // und der Shader darf dann keine alten oder leeren Einträge mit fremden Texturindizes lesen.
    std::vector<GpuTerrainMaterial> table(max_terrain_materials);
    for (usize i = 0; i < table.size(); ++i) {
        const TerrainMaterial& material = terrain_material_or_missing(terrain_materials, i);
        table[i] = {.color = math::extend(material.color, material.roughness),
                    .params = {material.scale > 0.0f ? material.scale : 1.0f, material.normal_scale,
                               0.0f, 0.0f},
                    .textures = {resolve(color_textures, material.albedo),
                                 resolve(data_textures, material.normal), terrain_sampler, 0}};
    }
    buffer.write(0, std::as_bytes(std::span{table}));
    return buffer.device_address();
}

} // namespace ngine::render
