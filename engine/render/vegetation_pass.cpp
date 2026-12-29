module;

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
// MSVC: Der Vergleich der Tabellen (VegetationKind::name) braucht operator== von std::string hier.
#include <string>
#include <vector>

// Vegetation im Renderer (R6.5, ADR 0060): Bäume und Büsche der gezeichneten Chunks als
// Instanzen mit Meshlets (gleicher Weg wie MeshRenderer, mit Wind und Ausblenden), Gras als ein
// Draw je Chunk in der Nähe, dessen Halme der Vertex-Shader erzeugt (grass.slang).
module ngine.render;

import ngine.core;
import ngine.math;
import ngine.rhi;
import ngine.asset;
import ngine.voxel;
import ngine.world;
import ngine.terrain;
import :renderer_detail;

namespace ngine::render {

using math::DVec3;
using math::Vec3;
using math::Vec4;

namespace {

// Netze von Tabellen, die so viele Frames niemand braucht, gibt der Renderer frei.
constexpr u64 plant_set_lifetime = 120;

// Schlüssel einer Pflanze: Terrain, Chunk, Teilnetz und Nummer der Pflanze. Bit 62 trennt
// Pflanzen von Chunks (Bit 63) und Teilnetzen der MeshRenderer derselben Entity.
InstanceKey plant_key(u64 owner, voxel::ChunkCoord coord, u32 part, u32 index) {
    return {.owner = owner,
            .part = (u64{static_cast<u32>(coord.x)} << 32U) | static_cast<u32>(coord.z),
            .detail = (u64{1} << 62U) | (u64{static_cast<u32>(coord.y) & 0xFFFFu} << 40U) |
                      (u64{coord.level & 0xFu} << 36U) | (u64{part & 0xFu} << 32U) | index};
}

// Mischt einen Wert in einen Hash (Fassung und Kennung der Blöcke, TD-70).
u64 mix(u64 h, u64 value) {
    return voxel::mix_seed(h, value);
}

// Startwert der Halme eines Chunks aus seiner Koordinate (gleich in jedem Frame).
u32 chunk_seed(voxel::ChunkCoord coord) {
    u64 h = voxel::mix_seed(voxel::mix_seed(static_cast<u64>(static_cast<i64>(coord.x)),
                                            static_cast<u64>(static_cast<i64>(coord.y))),
                            static_cast<u64>(static_cast<i64>(coord.z)) * 16 + coord.level);
    return static_cast<u32>(h ^ (h >> 32U));
}

// Kleinster Abstand von p zu einer achsenparallelen Box.
f64 box_distance(DVec3 p, DVec3 low, DVec3 high) {
    const f64 dx = std::max({low.x - p.x, 0.0, p.x - high.x});
    const f64 dy = std::max({low.y - p.y, 0.0, p.y - high.y});
    const f64 dz = std::max({low.z - p.z, 0.0, p.z - high.z});
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// Ob eine Box (kamerarelativ) ganz außerhalb des Stumpfs liegt.
bool outside(const std::array<Vec4, 6>& planes, Vec3 low, Vec3 high) {
    for (const Vec4& plane : planes) {
        const Vec3 positive{plane.x >= 0.0f ? high.x : low.x, plane.y >= 0.0f ? high.y : low.y,
                            plane.z >= 0.0f ? high.z : low.z};
        if (plane.x * positive.x + plane.y * positive.y + plane.z * positive.z + plane.w < 0.0f) {
            return true;
        }
    }
    return false;
}

// Ob die Palette eines Chunks ein Material aus der Maske enthält (sonst wächst dort kein Gras).
bool palette_has(const std::array<u32, 2>& palette, u32 mask) {
    for (u32 slot = 0; slot < 8; ++slot) {
        const u32 material = (palette[slot / 4] >> ((slot % 4) * 8U)) & 0xFFu;
        if (material < 32 && ((mask >> material) & 1u) != 0) {
            return true;
        }
    }
    return false;
}

} // namespace

std::optional<u32> RendererCore::plant_set(const terrain::VegetationTable& table) {
    for (u32 i = 0; i < plant_sets.size(); ++i) {
        if (plant_sets[i].table == table) {
            plant_sets[i].last_used = frame_number;
            return i;
        }
    }
    if (plant_sets.size() >= detail::max_plant_sets) {
        return std::nullopt;
    }
    detail::PlantSet set{.table = table, .kinds = {}, .materials = {}, .last_used = frame_number};
    for (const terrain::VegetationKind& kind : table.kinds) {
        const PlantModel model = build_plant_model(kind);
        const u32 trunk =
            materials.add({.base_color = math::extend(kind.trunk_color, 1.0f), .roughness = 0.9f});
        const u32 crown =
            materials.add({.base_color = math::extend(kind.color, 1.0f), .roughness = 0.8f});
        set.materials.push_back(trunk);
        set.materials.push_back(crown);
        std::vector<SubmeshData> parts;
        if (!model.trunk.indices.empty()) {
            parts.push_back({.vertices = model.trunk.vertices,
                             .indices = model.trunk.indices,
                             .material = trunk});
        }
        parts.push_back(
            {.vertices = model.crown.vertices, .indices = model.crown.indices, .material = crown});
        auto mesh = meshes.add(parts);
        if (!mesh) {
            log::error("Renderer, plant '{}': {}", kind.name, mesh.error());
            set.kinds.emplace_back();
            continue;
        }
        // Den Impostor der eingebauten Form backt update_impostors() im Hintergrund (R6.7).
        set.kinds.push_back({.mesh = *mesh, .height = model.height, .radius = model.radius});
    }
    plant_sets.push_back(std::move(set));
    return static_cast<u32>(plant_sets.size() - 1);
}

void RendererCore::collect_vegetation(const Renderer& renderer, DVec3 origin, DVec3 camera,
                                      const std::array<Vec4, 6>& planes, usize slot) {
    grass_draws.clear();
    // Netze von Tabellen, die niemand mehr zeigt, freigeben (der MeshStore wartet auf die Frames
    // im Flug). Vor allem anderen, damit die Nummern der Tabellen in diesem Frame gelten.
    for (usize i = plant_sets.size(); i-- > 0;) {
        if (plant_sets[i].last_used + plant_set_lifetime < frame_number) {
            for (const detail::PlantKindGpu& kind : plant_sets[i].kinds) {
                if (kind.mesh) {
                    meshes.remove(*kind.mesh);
                }
            }
            for (const u32 material : plant_sets[i].materials) {
                materials.remove(material);
            }
            release_impostors(plant_sets[i]);
            plant_sets.erase(plant_sets.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }
    std::array<detail::GpuGrass, detail::max_plant_sets> grass_values{};
    const f32 bend = wind ? wind_max_bend(*wind) : 0.0f;
    const bool swaying = bend > 0.0f;
    const f32 distance = std::max(renderer.vegetation_distance, 0.0f);
    const bool plants_on =
        renderer.vegetation && distance > 0.0f && renderer.vegetation_density > 0.0f;
    const f32 grass_end = std::max(renderer.grass_distance, 0.0f);
    const f32 grass_start = grass_end * 0.6f;
    const bool grass_on = renderer.grass && grass_end > 0.0f && renderer.grass_density > 0.0f;
    // Impostors (R6.7): ab impostor_distance statt des Netzes, wenn das vor dem Ende der Weite
    // liegt; davor blenden beide über.
    impostor_draws.clear();
    const f32 impostor_end = std::max(renderer.impostor_distance, 0.0f);
    const bool impostors_on = plants_on && renderer.impostors && impostor && impostor_end > 0.0f;
    const u64 kinds_address = impostor_kind_buffers[slot]->device_address();
    // Atlanten backen und hochladen; neue Tabellen dieses Frames sind im nächsten dran.
    update_impostors(impostors_on, impostor_end, distance);

    for (const detail::DrawnChunk& drawn : drawn_chunks) {
        const terrain::TerrainData& data = *drawn.data;
        if (!data.plant_source) {
            continue;
        }
        const terrain::VegetationTable& table = data.plant_source->table;
        const std::optional<u32> set_index = plant_set(table);
        if (!set_index) {
            continue;
        }
        const detail::PlantSet& set = plant_sets[*set_index];
        const voxel::ChunkCoord coord = drawn.coord;
        const auto scale = voxel::voxel_size * static_cast<f64>(1u << coord.level);
        const DVec3 low = drawn.base + voxel::chunk_position(coord);
        const DVec3 high =
            low + DVec3{1.0, 1.0, 1.0} * (static_cast<f64>(voxel::chunk_voxels) * scale);

        // Gras auf Chunks der Stufen 0 und 1 in der Nähe, wenn ihre Palette ein Gras-Material hat.
        const terrain::GrassDesc& lawn = table.grass;
        if (grass_on && lawn.enabled && data.plant_source->vegetation.grass && coord.level <= 1 &&
            drawn.gpu->index_count > 0 && palette_has(drawn.gpu->palette, lawn.materials) &&
            !outside(planes, math::to_f32(low - camera), math::to_f32(high - camera))) {
            const u32 slots =
                grass_slots(static_cast<f32>(box_distance(camera, low, high)), grass_start,
                            grass_end, lawn.density * renderer.grass_density);
            if (slots > 0) {
                const u32 triangles = drawn.gpu->index_count / 3;
                grass_draws.push_back(
                    {.push = {.vertices = drawn.gpu->vertex_address,
                              .indices = geometry.address(drawn.gpu->indices),
                              .corner =
                                  math::extend(math::to_f32(low - camera), static_cast<f32>(scale)),
                              .palette = {drawn.gpu->palette[0], drawn.gpu->palette[1]},
                              .triangles = triangles,
                              .seed = chunk_seed(coord),
                              .slots = slots},
                     .params = *set_index});
                ++stats.grass_chunks;
                stats.grass_blades += triangles * slots;
            }
        }

        if (!plants_on) {
            continue;
        }
        // Pflanzen eines Chunks als Block (R6.6, TD-70): Solange sich Netz, Pflanzen, Anker und
        // Einstellungen nicht ändern, behält die Tabelle alle Instanzen ohne Vergleich. Ob eine
        // Pflanze in der Weite liegt und Schatten wirft, prüft die GPU (cull.slang); die CPU nimmt
        // nur Chunks, die in die Weite reichen.
        const std::vector<voxel::Plant>& plants = drawn.gpu->plants;
        if (plants.empty()) {
            continue;
        }
        f32 reach_end = 0.0f;
        u64 meshes_hash = 0;
        std::array<const GpuMesh*, detail::max_plant_kinds> kind_meshes{};
        // Arten, die ab impostor_end als Impostor erscheinen (als Maske für die Fassung des Blocks:
        // Ein Atlas, der fertig wird, ändert, wo die Netze der Art enden).
        std::array<bool, detail::max_plant_kinds> kind_impostor{};
        bool any_impostor = false;
        u64 impostor_mask = 0;
        for (u32 k = 0; k < table.kinds.size() && k < set.kinds.size(); ++k) {
            const terrain::VegetationKind& kind = table.kinds[k];
            reach_end = std::max(reach_end, plant_distance(kind, distance));
            // Eigenes Modell der Art, sobald es geladen ist; bis dahin die eingebaute Form.
            const GpuMesh* gpu_mesh = kind.model != 0 ? mesh({.asset = kind.model}) : nullptr;
            if (gpu_mesh == nullptr && set.kinds[k].mesh) {
                gpu_mesh = meshes.get(*set.kinds[k].mesh);
            }
            if (k < kind_meshes.size()) {
                kind_meshes[k] = gpu_mesh;
                kind_impostor[k] = impostors_on && set.kinds[k].impostor_albedo.has_value() &&
                                   kind.model == 0 && impostor_end < plant_distance(kind, distance);
                any_impostor = any_impostor || kind_impostor[k];
                impostor_mask |= kind_impostor[k] ? u64{1} << k : u64{0};
            }
            meshes_hash = mix(meshes_hash, gpu_mesh != nullptr ? gpu_mesh->generation : 0);
        }
        const f64 chunk_distance = box_distance(camera, low, high);
        // Ein Rand von 16 m, damit Chunks nicht bei jedem Schritt an der Grenze wechseln.
        if (chunk_distance >= static_cast<f64>(reach_end) + 16.0) {
            continue;
        }
        const u64 block = mix(
            mix(drawn.entity, (u64{static_cast<u32>(coord.x)} << 32U) | static_cast<u32>(coord.z)),
            (u64{static_cast<u32>(coord.y)} << 8U) | coord.level);
        u64 version = mix(drawn.gpu->plants_version, reinterpret_cast<std::uintptr_t>(&plants));
        version = mix(version, meshes_hash);
        version = mix(version, *set_index);
        version = mix(version, std::bit_cast<u64>(origin.x));
        version = mix(version, std::bit_cast<u64>(origin.y));
        version = mix(version, std::bit_cast<u64>(origin.z));
        version = mix(version, std::bit_cast<u32>(distance));
        version = mix(version, std::bit_cast<u32>(renderer.vegetation_density));
        version = mix(version, std::bit_cast<u32>(bend));
        version = mix(version, plants.size());
        // Raytracing an oder aus ändert die Geometrie der Strahlen aller Pflanzen.
        version = mix(version, ray_reach > 0.0f ? 1u : 0u);
        // Impostors ändern, wo die Netze enden (R6.7).
        version = mix(version, any_impostor ? std::bit_cast<u32>(impostor_end) : 0u);
        version = mix(version, impostor_mask);
        ++stats.plant_blocks;
        // Impostors des Chunks, wenn er über den Anfang des Überblendens hinausreicht.
        if (any_impostor) {
            const f64 dx = std::max(std::abs(low.x - camera.x), std::abs(high.x - camera.x));
            const f64 dy = std::max(std::abs(low.y - camera.y), std::abs(high.y - camera.y));
            const f64 dz = std::max(std::abs(low.z - camera.z), std::abs(high.z - camera.z));
            const f64 farthest = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (farthest >= static_cast<f64>(impostor_end * impostor_blend)) {
                collect_impostor_chunk(block, version, drawn, set, origin,
                                       renderer.vegetation_density,
                                       kinds_address + u64{*set_index} * detail::max_plant_kinds *
                                                           sizeof(detail::GpuImpostorKind));
            }
        }

        // Zählen für die Statistik wie vor R6.6: Pflanzen in der Weite, davon mit Schatten.
        const auto count_plants = [&] {
            for (const voxel::Plant& plant : plants) {
                if (plant.kind >= table.kinds.size() || plant.kind >= kind_meshes.size() ||
                    kind_meshes[plant.kind] == nullptr ||
                    plant.rank >= renderer.vegetation_density) {
                    continue;
                }
                const DVec3 position =
                    drawn.base + DVec3{plant.x, plant.y, plant.z} * voxel::voxel_size;
                const auto to_camera = static_cast<f32>(math::length(position - camera));
                const f32 mesh_end = kind_impostor[plant.kind]
                                         ? impostor_end
                                         : plant_distance(table.kinds[plant.kind], distance);
                if (to_camera >= mesh_end) {
                    continue;
                }
                ++stats.plants;
                if (to_camera < renderer.vegetation_shadows) {
                    ++stats.plant_shadows;
                }
                const GpuMesh& gpu_mesh = *kind_meshes[plant.kind];
                for (const Submesh& submesh : gpu_mesh.submeshes) {
                    if (submesh.meshlet_count > 0) {
                        ++stats.draws;
                        stats.triangles += submesh.index_count / 3;
                    }
                }
            }
        };
        if (instance_table.keep_block(block, version)) {
            count_plants();
            continue;
        }
        ++stats.plant_blocks_rebuilt;
        instance_table.begin_block(block, version);
        for (u32 i = 0; i < plants.size(); ++i) {
            const voxel::Plant& plant = plants[i];
            if (plant.kind >= table.kinds.size() || plant.kind >= kind_meshes.size() ||
                plant.rank >= renderer.vegetation_density) {
                continue;
            }
            const terrain::VegetationKind& kind = table.kinds[plant.kind];
            const GpuMesh* gpu_mesh = kind_meshes[plant.kind];
            if (gpu_mesh == nullptr || gpu_mesh->index_buffer == nullptr) {
                continue;
            }
            const DVec3 position =
                drawn.base + DVec3{plant.x, plant.y, plant.z} * voxel::voxel_size;
            // Mit Impostor endet das Netz früher und blendet in den Impostor über (R6.7).
            const bool far_impostor = kind_impostor[plant.kind];
            const f32 end = far_impostor ? impostor_end : plant_distance(kind, distance);
            const f32 start = far_impostor ? impostor_end * impostor_blend : end * 0.8f;
            const f32 size = plant.scale;
            const f32 c = std::cos(plant.yaw) * size;
            const f32 s = std::sin(plant.yaw) * size;
            const Vec3 at = math::to_f32(position - origin);
            const Vec3 middle = (gpu_mesh->bounds_min + gpu_mesh->bounds_max) * 0.5f;
            const f32 height = std::max(gpu_mesh->bounds_max.y, 0.1f);
            const f32 sway = kind.sway * size;
            const f32 reach = bend * sway * 1.05f;
            const f32 radius =
                math::length(gpu_mesh->bounds_max - gpu_mesh->bounds_min) * 0.5f * size + reach;
            const auto to_camera = static_cast<f32>(math::length(position - camera));
            GpuInstance instance{
                .model = {Vec4{c, 0.0f, s, at.x}, Vec4{0.0f, size, 0.0f, at.y},
                          Vec4{-s, 0.0f, c, at.z}},
                .sphere = math::extend(at + Vec3{c * middle.x + s * middle.z, size * middle.y,
                                                 -s * middle.x + c * middle.z},
                                       radius),
                // Phase aus der Lage, damit Nachbarn nicht im Gleichtakt schwingen.
                .offset = {sway, height,
                           static_cast<f32>(std::fmod(plant.x * 0.137 + plant.z * 0.071, 1.0)),
                           reach},
                .vertices = gpu_mesh->vertex_address,
                .meshlets = gpu_mesh->meshlet_address,
                .words = gpu_mesh->meshlet_address,
                .id = static_cast<u32>(drawn.entity),
                .palette = {std::bit_cast<u32>(start), std::bit_cast<u32>(end)},
                // Schatten nur in der Nähe prüft die GPU (ray_params.w), seit R6.6.
                .flags = instance_fade | (swaying ? instance_wind : 0u),
            };
            instance.previous_vertices = instance.vertices;
            for (u32 part = 0; part < gpu_mesh->submeshes.size(); ++part) {
                const Submesh& submesh = gpu_mesh->submeshes[part];
                if (submesh.meshlet_count == 0) {
                    continue;
                }
                instance.first_meshlet = submesh.first_meshlet;
                instance.meshlet_count = submesh.meshlet_count;
                instance.material = submesh.material < materials.size() ? submesh.material : 0;
                instance.first_index = submesh.first_index;
                (void)set_instance(
                    plant_key(drawn.entity, coord, part, i), instance,
                    {.category = static_cast<u8>(detail::Category::Opaque),
                     .block = gpu_mesh->indices.block,
                     .index_buffer = gpu_mesh->index_buffer},
                    mesh_ray(*gpu_mesh, part, ray_mask_shadow | ray_mask_light, to_camera));
            }
        }
        instance_table.end_block();
        count_plants();
    }

    // Werte des Grases je Tabelle.
    for (u32 i = 0; i < plant_sets.size(); ++i) {
        const terrain::GrassDesc& lawn = plant_sets[i].table.grass;
        const f32 slope = std::clamp(lawn.max_slope, 0.0f, 90.0f) * 0.017453292f;
        grass_values[i] = {
            .color_base = math::extend(lawn.color_base, lawn.height),
            .color_tip = math::extend(lawn.color_tip, lawn.width),
            .params = {lawn.density * renderer.grass_density, std::cos(slope), lawn.sway,
                       grass_end},
            .fade = {grass_start, 0.0f, 0.0f, 0.0f},
            .materials = {lawn.materials, 0, 0, 0},
        };
    }
    rhi::Buffer& buffer = *grass_buffers[slot];
    buffer.write(0, std::as_bytes(std::span{grass_values}));
    grass_address = buffer.device_address();
    (void)write_impostor_kinds(renderer, slot);
}

void RendererCore::draw_grass(rhi::CommandList& commands, const detail::FrameInfo& frame) {
    if (grass_draws.empty() || !grass) {
        return;
    }
    commands.bind_pipeline(*grass);
    for (const detail::GrassDraw& draw : grass_draws) {
        detail::GrassPush push = draw.push;
        push.frame = frame.frame_address;
        push.params = grass_address + u64{draw.params} * sizeof(detail::GpuGrass);
        commands.push_constants(std::as_bytes(std::span{&push, 1}));
        commands.draw(push.triangles * 9, push.slots);
    }
}

} // namespace ngine::render
