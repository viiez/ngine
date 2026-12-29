module;

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>

// Himmel, Tag-Nacht und Nebel (R6.4, ADR 0059): Tabellen der Atmosphäre nach Hillaire (nur neu,
// wenn sich die Luft ändert), Himmelsansicht, Luftperspektive und Umgebungslicht je Frame, Nebel
// im Froxel-Gitter mit Glätten über Bilder und der Himmel als Vollbild vor dem Vorwärts-Pass.
// Shader: atmosphere.slang und fog.slang.
module ngine.render;

import ngine.core;
import ngine.math;
import ngine.scene;
import ngine.rhi;
import ngine.world;
import :renderer_detail;

namespace ngine::render {

using detail::FrameInfo;
using detail::SkyFrame;
using rhi::ResourceState;

namespace {

u32 groups_for(u32 size, u32 group) {
    return (size + group - 1) / group;
}

math::Vec4 vec4(math::Vec3 v, f32 w) {
    return {v.x, v.y, v.z, w};
}

// Werte der Luft, aus denen die Tabellen entstehen: Ändern sie sich, rechnet der Renderer die
// Tabellen neu.
std::array<f32, 16> table_values(const scene::Atmosphere& a) {
    return {a.planet_radius,
            a.atmosphere_height,
            a.rayleigh_scattering.x,
            a.rayleigh_scattering.y,
            a.rayleigh_scattering.z,
            a.rayleigh_height,
            a.mie_scattering,
            a.mie_absorption,
            a.mie_height,
            a.ozone_absorption.x,
            a.ozone_absorption.y,
            a.ozone_absorption.z,
            a.ground_albedo.x,
            a.ground_albedo.y,
            a.ground_albedo.z,
            0.0f};
}

} // namespace

Result<void> RendererCore::create_sky_resources() {
    const auto texture = [&](rhi::Extent2D extent, u32 depth,
                             std::unique_ptr<rhi::Texture>& out) -> Result<void> {
        auto created = device->create_texture(
            {.extent = extent,
             .format = rhi::Format::RGBA16Float,
             .usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::Storage,
             .depth = depth});
        if (!created) {
            return std::unexpected(std::string{"Renderer, sky textures: "} + created.error());
        }
        out = *std::move(created);
        return {};
    };
    for (auto result : {texture(detail::transmittance_size, 0, transmittance_lut),
                        texture(detail::multiscatter_size, 0, multiscatter_lut),
                        texture(detail::sky_view_size, 0, sky_view_lut),
                        texture({detail::aerial_cells, detail::aerial_cells}, detail::aerial_cells,
                                aerial_volume)}) {
        if (!result) {
            return result;
        }
    }
    auto sh = device->create_buffer({.size = 16 * sizeof(math::Vec4),
                                     .usage = rhi::BufferUsage::Storage,
                                     .memory = rhi::MemoryUsage::Gpu});
    if (!sh) {
        return std::unexpected(std::string{"Renderer, ambient light: "} + sh.error());
    }
    sky_sh_buffer = *std::move(sh);
    // Kleine Gitter, damit die Indizes in GpuSky immer gelten; das richtige entsteht mit dem
    // ersten Nebel.
    if (!ensure_fog_volumes({4, 4, 4})) {
        return std::unexpected("Renderer, cannot create fog grids");
    }
    return {};
}

bool RendererCore::ensure_fog_volumes(const std::array<u32, 3>& cells) {
    if (fog_volume && fog_volume_cells == cells) {
        return true;
    }
    const rhi::TextureDesc desc{.extent = {cells[0], cells[1]},
                                .format = rhi::Format::RGBA16Float,
                                .usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::Storage,
                                .depth = cells[2]};
    // Alte Gitter gibt das Device frei, wenn die GPU fertig ist.
    auto volume = device->create_texture(desc);
    auto fresh = device->create_texture(desc);
    auto first = device->create_texture(desc);
    auto second = device->create_texture(desc);
    for (const auto* created : {&volume, &fresh, &first, &second}) {
        if (!*created) {
            log::error("Renderer, fog grids: {}", created->error());
            return false;
        }
    }
    fog_volume = *std::move(volume);
    fog_fresh = *std::move(fresh);
    fog_scatter[0] = *std::move(first);
    fog_scatter[1] = *std::move(second);
    fog_volume_cells = cells;
    fog_valid = false;
    return true;
}

SkyFrame RendererCore::prepare_sky(world::World& world, const std::optional<CameraView>& camera,
                                   const Renderer& renderer, rhi::Extent2D extent, usize slot,
                                   f64 time) {
    SkyFrame result;
    detail::GpuSky gpu;
    gpu.sh = sky_sh_buffer->device_address();
    gpu.textures[0] = transmittance_lut->sampled_index();
    gpu.textures[1] = multiscatter_lut->sampled_index();
    gpu.textures[2] = sky_view_lut->sampled_index();
    gpu.textures[3] = linear_clamp;
    gpu.volumes[3] = linear_wrap_u;
    gpu.aerial = {detail::aerial_distance, 1.0f / static_cast<f32>(std::max(extent.width, 1u)),
                  1.0f / static_cast<f32>(std::max(extent.height, 1u)), 0.0f};
    gpu.screen = {static_cast<f32>(extent.width), static_cast<f32>(extent.height),
                  static_cast<f32>(frame_number % 4096), 0.0f};

    const std::optional<scene::SkySetup> setup =
        renderer.sky ? scene::find_sky(world) : std::nullopt;
    if (camera && setup) {
        const scene::Atmosphere& a = setup->atmosphere;
        const scene::TimeOfDay& t = setup->time;
        result.active = true;
        const std::array<f32, 16> values = table_values(a);
        result.tables = !tables_valid || !table_source || *table_source != values;
        table_source = values;

        const f32 bottom = std::max(a.planet_radius, 100.0f);
        const f32 top = bottom + std::max(a.atmosphere_height, 1.0f);
        const auto altitude = static_cast<f32>((camera->position.y - a.sea_level) * 0.001);
        gpu.planet = {bottom, top, std::max(a.rayleigh_height, 0.01f),
                      std::max(a.mie_height, 0.01f)};
        gpu.rayleigh =
            vec4(a.rayleigh_scattering * 1.0e-3f, std::clamp(a.mie_anisotropy, -0.99f, 0.99f));
        gpu.mie = {a.mie_scattering * 1.0e-3f, a.mie_absorption * 1.0e-3f,
                   std::clamp(altitude, 0.0f, top - bottom - 0.01f), 0.0f};
        gpu.ozone = vec4(a.ozone_absorption * 1.0e-3f, 0.0f);
        gpu.ground = vec4(a.ground_albedo, std::max(a.min_ambient, 0.0f));
        gpu.sun = vec4(scene::sun_direction(t), 1.0f);
        gpu.sun_illuminance =
            vec4(a.sun_color * std::max(a.sun_intensity, 0.0f), std::max(a.star_brightness, 0.0f));
        gpu.moon = vec4(scene::moon_direction(t), 1.0f);
        gpu.moon_illuminance = vec4(a.moon_color * std::max(a.moon_intensity, 0.0f), 0.0f);
        // Welt in den Raum der Sterne: die Umkehrung der Drehung, also ihre Zeilen.
        const math::Mat3 stars = scene::star_rotation(t);
        for (u32 row = 0; row < 3; ++row) {
            gpu.star_rows[row] = {stars[0][row], stars[1][row], stars[2][row], 0.0f};
        }

        result.aerial = a.aerial_perspective;
        result.fog = renderer.fog && a.fog && a.fog_density > 0.0f;
        const ClusterGrid grid = fog_grid(renderer.fog_cells[0], renderer.fog_cells[1],
                                          renderer.fog_cells[2], a.fog_distance);
        result.fog_cells[0] = grid.x;
        result.fog_cells[1] = grid.y;
        result.fog_cells[2] = grid.z;
        if (result.fog && !ensure_fog_volumes({grid.x, grid.y, grid.z})) {
            result.fog = false;
        }
        const auto camera_height = static_cast<f32>(camera->position.y);
        gpu.fog = {fog_density(a, t.hours, a.fog_height), a.fog_height - camera_height,
                   std::max(a.fog_falloff, 0.0f), std::clamp(a.fog_noise, 0.0f, 1.0f)};
        // Rauschen in der Welt verankert und vom Wind geschoben; seit R6.5 vom Wind der Welt,
        // wenn es einen gibt (sonst Atmosphere::fog_wind).
        scene::Atmosphere drift = a;
        if (const std::optional<scene::Wind> world_wind = find_wind(world)) {
            drift.fog_wind = wind_velocity(*world_wind);
        }
        gpu.fog_noise = vec4(fog_noise_offset(drift, camera->position, time),
                             1.0f / std::max(a.fog_noise_size, 0.1f));
        gpu.fog_albedo = vec4(a.fog_albedo, std::clamp(a.fog_anisotropy, -0.95f, 0.95f));
        result.fog_temporal = result.fog && renderer.fog_temporal;
        result.fog_history = result.fog_temporal && fog_valid;
        gpu.fog_grid = {grid.near, static_cast<f32>(grid.z) / std::log(grid.far / grid.near),
                        grid.far, result.fog_history ? 0.1f : 1.0f};
        gpu.fog_cells[0] = grid.x;
        gpu.fog_cells[1] = grid.y;
        gpu.fog_cells[2] = grid.z;
        gpu.fog_cells[3] = detail::sky_ambient_sh | (result.fog ? detail::sky_fog : 0u) |
                           (result.aerial ? detail::sky_aerial : 0u) |
                           (result.fog && renderer.fog_local_lights ? detail::sky_fog_lights : 0u) |
                           (result.fog_history ? detail::sky_fog_history : 0u);
        result.fog_current = fog_next;
    } else {
        // Ohne Atmosphäre gilt der Nebel des letzten Bilds nicht mehr.
        fog_valid = false;
    }
    gpu.volumes[0] = fog_volume->sampled_index();
    gpu.volumes[1] = aerial_volume->sampled_index();
    gpu.volumes[2] = fog_scatter[1 - fog_next]->sampled_index();
    sky_buffers[slot]->write(0, std::as_bytes(std::span{&gpu, 1}));
    stats.sky = result.active;
    stats.sky_tables = result.tables;
    stats.fog_cells =
        result.fog ? result.fog_cells[0] * result.fog_cells[1] * result.fog_cells[2] : 0u;
    return result;
}

RendererCore::SkyHandles
RendererCore::add_sky_passes(RenderGraph& graph, const FrameInfo& frame,
                             const std::array<TextureHandle, cascade_count>& shadow_maps,
                             TextureHandle atlas, BufferHandle clusters) {
    const SkyFrame& sky = frame.sky;
    SkyHandles handles;
    if (!sky.active) {
        return handles;
    }
    const u64 frame_address = frame.frame_address;
    const auto read_state = [](bool valid) {
        return valid ? ResourceState::ShaderRead : ResourceState::Undefined;
    };
    handles.transmittance = graph.import_texture(
        "Transmittance", *transmittance_lut, read_state(tables_valid), ResourceState::ShaderRead);
    const TextureHandle multiscatter_lut_handle =
        graph.import_texture("Multiple Scattering", *multiscatter_lut, read_state(tables_valid),
                             ResourceState::ShaderRead);
    handles.sky_view = graph.import_texture("Sky View", *sky_view_lut, ResourceState::Undefined,
                                            ResourceState::ShaderRead);
    handles.sh = graph.import_buffer("Ambient Light", *sky_sh_buffer, ResourceState::Undefined,
                                     ResourceState::ShaderRead);

    const auto dispatch = [frame_address](rhi::CommandList& commands, const rhi::Pipeline& pipeline,
                                          u32 target, u32 source, rhi::Extent2D size, u32 groups_x,
                                          u32 groups_y, u32 groups_z, u32 history = 0) {
        const detail::SkyPush push{.frame = frame_address,
                                   .target = target,
                                   .source = source,
                                   .size = {size.width, size.height},
                                   .history = history};
        commands.bind_pipeline(pipeline);
        commands.push_constants(std::as_bytes(std::span{&push, 1}));
        commands.dispatch(groups_x, groups_y, groups_z);
    };

    // Tabellen: Durchlässigkeit, dann Mehrfachstreuung (liest die Durchlässigkeit).
    if (sky.tables) {
        const TextureHandle transmittance_target = handles.transmittance;
        graph.add_pass(
            "Atmosphere (Tables)",
            [&](PassBuilder& pass) {
                pass.write(transmittance_target, ResourceState::ShaderWrite);
            },
            [this, dispatch, transmittance_target](PassContext& context) {
                const rhi::Extent2D size = detail::transmittance_size;
                dispatch(context.commands, *transmittance,
                         context.texture(transmittance_target).storage_index(), 0, size,
                         groups_for(size.width, 8), groups_for(size.height, 8), 1);
            });
        graph.add_pass(
            "Atmosphere (Tables)",
            [&](PassBuilder& pass) {
                pass.read(transmittance_target, ResourceState::ShaderRead);
                pass.write(multiscatter_lut_handle, ResourceState::ShaderWrite);
            },
            [this, dispatch, multiscatter_lut_handle](PassContext& context) {
                const rhi::Extent2D size = detail::multiscatter_size;
                dispatch(context.commands, *this->multiscatter,
                         context.texture(multiscatter_lut_handle).storage_index(), 0, size,
                         groups_for(size.width, 8), groups_for(size.height, 8), 1);
            });
        tables_valid = true;
    }

    // Himmelsansicht je Bild.
    {
        const TextureHandle transmittance_lut_handle = handles.transmittance;
        const TextureHandle view = handles.sky_view;
        graph.add_pass(
            "Sky (View)",
            [&](PassBuilder& pass) {
                pass.read(transmittance_lut_handle, ResourceState::ShaderRead);
                pass.read(multiscatter_lut_handle, ResourceState::ShaderRead);
                pass.write(view, ResourceState::ShaderWrite);
            },
            [this, dispatch, view](PassContext& context) {
                const rhi::Extent2D size = detail::sky_view_size;
                dispatch(context.commands, *sky_view, context.texture(view).storage_index(), 0,
                         size, groups_for(size.width, 8), groups_for(size.height, 8), 1);
            });
    }

    // Luftperspektive: ein Thread je Spalte des Gitters, 32 Schichten.
    if (sky.aerial) {
        handles.aerial = graph.import_texture("Aerial Perspective", *aerial_volume,
                                              ResourceState::Undefined, ResourceState::ShaderRead);
        const TextureHandle transmittance_lut_handle = handles.transmittance;
        const TextureHandle target = handles.aerial;
        graph.add_pass(
            "Aerial Perspective",
            [&](PassBuilder& pass) {
                pass.read(transmittance_lut_handle, ResourceState::ShaderRead);
                pass.read(multiscatter_lut_handle, ResourceState::ShaderRead);
                pass.write(target, ResourceState::ShaderWrite);
            },
            [this, dispatch, target](PassContext& context) {
                const u32 cells = detail::aerial_cells;
                dispatch(context.commands, *aerial, context.texture(target).storage_index(), 0,
                         {cells, cells}, groups_for(cells, 8), groups_for(cells, 8), 1);
            });
    }

    // Umgebungslicht aus der Himmelsansicht.
    {
        const TextureHandle transmittance_lut_handle = handles.transmittance;
        const TextureHandle view = handles.sky_view;
        const BufferHandle sh = handles.sh;
        graph.add_pass(
            "Ambient Light",
            [&](PassBuilder& pass) {
                pass.read(transmittance_lut_handle, ResourceState::ShaderRead);
                pass.read(view, ResourceState::ShaderRead);
                pass.write(sh, ResourceState::ShaderWrite);
            },
            [this, dispatch](PassContext& context) {
                dispatch(context.commands, *sky_sh, 0, 0, {64, 1}, 1, 1, 1);
            });
    }

    // Nebel: streuen, mit dem letzten Bild mischen, dann entlang der Strahlen summieren.
    if (sky.fog) {
        const TextureHandle fresh = graph.import_texture(
            "Fog (Scattering)", *fog_fresh, ResourceState::Undefined, ResourceState::ShaderRead);
        const u32 current = sky.fog_current;
        const TextureHandle scatter =
            sky.fog_temporal
                ? graph.import_texture("Fog (Filtered)", *fog_scatter[current],
                                       ResourceState::Undefined, ResourceState::ShaderRead)
                : fresh;
        const bool use_history = sky.fog_history;
        const TextureHandle previous =
            use_history ? graph.import_texture("Fog (Previous)", *fog_scatter[1 - current],
                                               ResourceState::ShaderRead, ResourceState::ShaderRead)
                        : TextureHandle{};
        handles.fog = graph.import_texture("Fog", *fog_volume, ResourceState::Undefined,
                                           ResourceState::ShaderRead);
        const BufferHandle sh = handles.sh;
        const std::array<u32, 3> cells{sky.fog_cells[0], sky.fog_cells[1], sky.fog_cells[2]};
        graph.add_pass(
            "Fog Scatter",
            [&](PassBuilder& pass) {
                pass.read(sh, ResourceState::ShaderRead);
                if (frame.shadows_on) {
                    for (const TextureHandle map : shadow_maps) {
                        pass.read(map, ResourceState::ShaderRead);
                    }
                }
                if (atlas.valid()) {
                    pass.read(atlas, ResourceState::ShaderRead);
                }
                if (clusters.valid() && frame.cluster_count > 0) {
                    pass.read(clusters, ResourceState::ShaderRead);
                }
                pass.write(fresh, ResourceState::ShaderWrite);
            },
            [this, dispatch, frame, shadow_maps, atlas, fresh, cells](PassContext& context) {
                // Dieselben Indizes, die der Vorwärts-Pass einträgt; die GPU liest den Puffer erst
                // nach der Aufnahme.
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
                dispatch(context.commands, *fog_inject, context.texture(fresh).storage_index(), 0,
                         {cells[0], cells[1]}, groups_for(cells[0], 4), groups_for(cells[1], 4),
                         groups_for(cells[2], 4));
            });
        // Auch ohne gültiges letztes Bild, damit das nächste eines hat.
        if (sky.fog_temporal) {
            graph.add_pass(
                "Fog Filter",
                [&](PassBuilder& pass) {
                    pass.read(fresh, ResourceState::ShaderRead);
                    if (use_history) {
                        pass.read(previous, ResourceState::ShaderRead);
                    }
                    pass.write(scatter, ResourceState::ShaderWrite);
                },
                [this, dispatch, fresh, scatter, previous, use_history,
                 cells](PassContext& context) {
                    dispatch(
                        context.commands, *fog_resolve, context.texture(scatter).storage_index(),
                        context.texture(fresh).sampled_index(), {cells[0], cells[1]},
                        groups_for(cells[0], 4), groups_for(cells[1], 4), groups_for(cells[2], 4),
                        use_history ? context.texture(previous).sampled_index() : 0u);
                });
        }
        const TextureHandle volume = handles.fog;
        graph.add_pass(
            "Fog Integrate",
            [&](PassBuilder& pass) {
                pass.read(scatter, ResourceState::ShaderRead);
                pass.write(volume, ResourceState::ShaderWrite);
            },
            [this, dispatch, scatter, volume, cells](PassContext& context) {
                dispatch(context.commands, *fog_integrate, context.texture(volume).storage_index(),
                         context.texture(scatter).sampled_index(), {cells[0], cells[1]},
                         groups_for(cells[0], 8), groups_for(cells[1], 8), 1);
            });
        fog_next = sky.fog_temporal ? 1 - current : current;
        fog_valid = sky.fog_temporal;
    } else {
        fog_valid = false;
    }
    return handles;
}

void RendererCore::add_sky_draw(RenderGraph& graph, const FrameInfo& frame, const SkyHandles& sky,
                                TextureHandle hdr) {
    graph.add_pass(
        "Sky",
        [&](PassBuilder& pass) {
            pass.read(sky.transmittance, ResourceState::ShaderRead);
            pass.read(sky.sky_view, ResourceState::ShaderRead);
            pass.read(sky.sh, ResourceState::ShaderRead);
            if (sky.fog.valid()) {
                pass.read(sky.fog, ResourceState::ShaderRead);
            }
            pass.write(hdr, ResourceState::ColorTarget);
        },
        [this, frame, hdr](PassContext& context) {
            const detail::SkyPush push{.frame = frame.frame_address,
                                       .size = {frame.extent.width, frame.extent.height}};
            context.commands.begin_rendering(context.texture(hdr), std::nullopt);
            context.commands.bind_pipeline(*sky_draw);
            context.commands.push_constants(std::as_bytes(std::span{&push, 1}));
            context.commands.draw(3);
            context.commands.end_rendering();
        });
}

} // namespace ngine::render
