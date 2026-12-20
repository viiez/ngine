module;

#include <ngine/profile.hpp>

#include <array>
#include <expected>
#include <format>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Shader und Pipelines des Renderers (TD-36): eingebettetes SPIR-V beim Start, neu übersetzt beim
// Hot Reload. Seit R3.5 auch Compute-Pipelines (Prüfen, Hi-Z) und, wenn die GPU Mesh Shader kann,
// Varianten mit Task- und Mesh-Shader.
module ngine.render;

import ngine.core;
import ngine.profile;
import ngine.rhi;
import ngine.shaders;
import :renderer_detail;

namespace ngine::render {

using detail::depth_format;
using detail::hdr_format;
using detail::id_format;
using detail::motion_format;

std::span<const RendererCore::ShaderSpec> RendererCore::shader_specs() {
    static constexpr std::array specs{
        ShaderSpec{"pbr.slang", shaders::pbr_vertex, &RendererCore::pbr_vertex},
        ShaderSpec{"pbr.slang", shaders::pbr_fragment, &RendererCore::pbr_fragment},
        ShaderSpec{"shadow.slang", shaders::shadow_vertex, &RendererCore::shadow_vertex},
        ShaderSpec{"shadow.slang", shaders::shadow_fragment, &RendererCore::shadow_fragment},
        ShaderSpec{"debug.slang", shaders::debug_vertex, &RendererCore::debug_vertex},
        ShaderSpec{"debug.slang", shaders::debug_fragment, &RendererCore::debug_fragment},
        ShaderSpec{"fullscreen.slang", shaders::fullscreen_vertex,
                   &RendererCore::fullscreen_vertex},
        ShaderSpec{"tonemap.slang", shaders::tonemap_fragment, &RendererCore::tonemap_fragment},
        ShaderSpec{"id.slang", shaders::id_vertex, &RendererCore::id_vertex},
        ShaderSpec{"id.slang", shaders::id_fragment, &RendererCore::id_fragment},
        ShaderSpec{"terrain.slang", shaders::terrain_vertex, &RendererCore::terrain_vertex},
        ShaderSpec{"terrain.slang", shaders::terrain_fragment, &RendererCore::terrain_fragment},
        ShaderSpec{"terrain.slang", shaders::terrain_shadow_vertex,
                   &RendererCore::terrain_shadow_vertex},
        ShaderSpec{"terrain.slang", shaders::terrain_id_vertex, &RendererCore::terrain_id_vertex},
        ShaderSpec{"terrain.slang", shaders::terrain_id_fragment,
                   &RendererCore::terrain_id_fragment},
        ShaderSpec{"cull.slang", shaders::cull_compute, &RendererCore::cull_compute},
        ShaderSpec{"hiz.slang", shaders::hiz_compute, &RendererCore::hiz_compute},
        ShaderSpec{"skinning.slang", shaders::skinning_compute, &RendererCore::skinning_compute},
        ShaderSpec{"taa.slang", shaders::taa_compute, &RendererCore::taa_compute},
        ShaderSpec{"bloom.slang", shaders::bloom_downsample, &RendererCore::bloom_downsample},
        ShaderSpec{"bloom.slang", shaders::bloom_upsample, &RendererCore::bloom_upsample},
        ShaderSpec{"exposure.slang", shaders::exposure_histogram,
                   &RendererCore::exposure_histogram},
        ShaderSpec{"exposure.slang", shaders::exposure_average, &RendererCore::exposure_average},
        ShaderSpec{"clusters.slang", shaders::cluster_compute, &RendererCore::cluster_compute},
        ShaderSpec{"atmosphere.slang", shaders::transmittance_compute,
                   &RendererCore::transmittance_compute},
        ShaderSpec{"atmosphere.slang", shaders::multiscatter_compute,
                   &RendererCore::multiscatter_compute},
        ShaderSpec{"atmosphere.slang", shaders::sky_view_compute, &RendererCore::sky_view_compute},
        ShaderSpec{"atmosphere.slang", shaders::aerial_compute, &RendererCore::aerial_compute},
        ShaderSpec{"atmosphere.slang", shaders::sky_sh_compute, &RendererCore::sky_sh_compute},
        ShaderSpec{"atmosphere.slang", shaders::sky_vertex, &RendererCore::sky_vertex},
        ShaderSpec{"atmosphere.slang", shaders::sky_fragment, &RendererCore::sky_fragment},
        ShaderSpec{"fog.slang", shaders::fog_inject_compute, &RendererCore::fog_inject_compute},
        ShaderSpec{"fog.slang", shaders::fog_resolve_compute, &RendererCore::fog_resolve_compute},
        ShaderSpec{"fog.slang", shaders::fog_integrate_compute,
                   &RendererCore::fog_integrate_compute},
        ShaderSpec{"grass.slang", shaders::grass_vertex, &RendererCore::grass_vertex},
        ShaderSpec{"grass.slang", shaders::grass_fragment, &RendererCore::grass_fragment},
        ShaderSpec{"cull.slang", shaders::cull_task, &RendererCore::cull_task, ShaderTier::Mesh},
        ShaderSpec{"pbr.slang", shaders::pbr_mesh, &RendererCore::pbr_mesh, ShaderTier::Mesh},
        ShaderSpec{"shadow.slang", shaders::shadow_mesh, &RendererCore::shadow_mesh,
                   ShaderTier::Mesh},
        ShaderSpec{"id.slang", shaders::id_mesh, &RendererCore::id_mesh, ShaderTier::Mesh},
        ShaderSpec{"terrain.slang", shaders::terrain_mesh, &RendererCore::terrain_mesh,
                   ShaderTier::Mesh},
        ShaderSpec{"terrain.slang", shaders::terrain_shadow_mesh,
                   &RendererCore::terrain_shadow_mesh, ShaderTier::Mesh},
        ShaderSpec{"terrain.slang", shaders::terrain_id_mesh, &RendererCore::terrain_id_mesh,
                   ShaderTier::Mesh},
        // Raytracing (R6.6): Varianten der Vorwärts-Pässe mit Ray Queries, TLAS, Probes,
        // Verdeckung per Strahl; die Verdeckung im Bildraum und ihr Auftragen gibt es immer.
        ShaderSpec{"pbr_rt.slang", shaders::pbr_rt_fragment, &RendererCore::pbr_rt_fragment,
                   ShaderTier::RayTracing},
        ShaderSpec{"terrain_rt.slang", shaders::terrain_rt_fragment,
                   &RendererCore::terrain_rt_fragment, ShaderTier::RayTracing},
        ShaderSpec{"grass_rt.slang", shaders::grass_rt_fragment, &RendererCore::grass_rt_fragment,
                   ShaderTier::RayTracing},
        // Impostors (R6.7).
        ShaderSpec{"impostor.slang", shaders::impostor_vertex, &RendererCore::impostor_vertex},
        ShaderSpec{"impostor.slang", shaders::impostor_fragment, &RendererCore::impostor_fragment},
        ShaderSpec{"impostor_rt.slang", shaders::impostor_rt_fragment,
                   &RendererCore::impostor_rt_fragment, ShaderTier::RayTracing},
        ShaderSpec{"raytracing.slang", shaders::tlas_instances_compute,
                   &RendererCore::tlas_instances_compute, ShaderTier::RayTracing},
        ShaderSpec{"probes.slang", shaders::probe_trace_compute, &RendererCore::probe_trace_compute,
                   ShaderTier::RayTracing},
        ShaderSpec{"probes.slang", shaders::probe_update_compute,
                   &RendererCore::probe_update_compute, ShaderTier::RayTracing},
        ShaderSpec{"occlusion_rt.slang", shaders::occlusion_rt_compute,
                   &RendererCore::occlusion_rt_compute, ShaderTier::RayTracing},
        ShaderSpec{"occlusion.slang", shaders::occlusion_compute, &RendererCore::occlusion_compute},
        ShaderSpec{"occlusion.slang", shaders::occlusion_apply_compute,
                   &RendererCore::occlusion_apply_compute},
        // Denoiser (R6.7).
        ShaderSpec{"denoise.slang", shaders::denoise_motion_compute,
                   &RendererCore::denoise_motion_compute},
        ShaderSpec{"denoise.slang", shaders::denoise_temporal_compute,
                   &RendererCore::denoise_temporal_compute},
        ShaderSpec{"denoise.slang", shaders::denoise_filter_compute,
                   &RendererCore::denoise_filter_compute},
        // Feuer, Spuren und Kamera (R6.8).
        ShaderSpec{"particles.slang", shaders::particle_clear_compute,
                   &RendererCore::particle_clear_compute},
        ShaderSpec{"particles.slang", shaders::particle_simulate_compute,
                   &RendererCore::particle_simulate_compute},
        ShaderSpec{"particles.slang", shaders::particle_prefix_compute,
                   &RendererCore::particle_prefix_compute},
        ShaderSpec{"particles.slang", shaders::particle_scatter_compute,
                   &RendererCore::particle_scatter_compute},
        ShaderSpec{"particles.slang", shaders::particle_vertex, &RendererCore::particle_vertex},
        ShaderSpec{"particles.slang", shaders::particle_fragment, &RendererCore::particle_fragment},
        ShaderSpec{"camera.slang", shaders::dof_compute, &RendererCore::dof_compute},
        ShaderSpec{"camera.slang", shaders::motion_blur_compute,
                   &RendererCore::motion_blur_compute},
        ShaderSpec{"flare.slang", shaders::lens_flare_compute, &RendererCore::lens_flare_compute},
    };
    return specs;
}

bool RendererCore::mesh_capable() const {
    return device->capabilities().features.mesh_shader;
}

bool RendererCore::ray_capable() const {
    return device->capabilities().features.ray_tracing;
}

bool RendererCore::tier_available(ShaderTier tier) const {
    switch (tier) {
    case ShaderTier::Mesh: return mesh_capable();
    case ShaderTier::RayTracing: return ray_capable();
    case ShaderTier::Always: break;
    }
    return true;
}

rhi::Result<void> RendererCore::create_shaders() {
    for (const ShaderSpec& spec : shader_specs()) {
        // Ohne die Stufe nimmt die GPU kein SPIR-V für Task- und Mesh-Shader bzw. Ray Queries.
        if (!tier_available(spec.tier)) {
            continue;
        }
        auto created = device->create_shader(spec.embedded());
        if (!created) {
            return std::unexpected("Renderer, Shader: " + created.error());
        }
        this->*spec.slot = *std::move(created);
    }
    return {};
}

rhi::Result<void> RendererCore::reload_shaders(const ShaderSource& source) {
    NGINE_PROFILE_ZONE("Renderer::reload_shaders");
    const std::span<const ShaderSpec> specs = shader_specs();
    // Erst alles übersetzen; ein Fehler lässt die laufenden Shader stehen.
    std::vector<std::unique_ptr<rhi::Shader>> compiled;
    for (const ShaderSpec& spec : specs) {
        if (!tier_available(spec.tier)) {
            compiled.emplace_back();
            continue;
        }
        const rhi::ShaderDesc embedded = spec.embedded();
        auto spirv = source(spec.file, embedded.entry_point, embedded.stage);
        if (!spirv) {
            return std::unexpected(
                std::format("{} ({}): {}", spec.file, embedded.entry_point, spirv.error()));
        }
        auto shader = device->create_shader(
            {.stage = embedded.stage, .spirv = *spirv, .entry_point = embedded.entry_point});
        if (!shader) {
            return std::unexpected(
                std::format("{} ({}): {}", spec.file, embedded.entry_point, shader.error()));
        }
        compiled.push_back(*std::move(shader));
    }
    // Übersprungene Shader (ohne ihre Stufe) bleiben leer.
    std::vector<std::unique_ptr<rhi::Shader>> previous;
    for (usize i = 0; i < compiled.size(); ++i) {
        previous.push_back(std::exchange(this->*specs[i].slot, std::move(compiled[i])));
    }
    if (auto result = create_pipelines(); !result) {
        // Mit den alten Shadern weiter.
        for (usize i = 0; i < previous.size(); ++i) {
            this->*specs[i].slot = std::move(previous[i]);
        }
        static_cast<void>(create_pipelines());
        return result;
    }
    return {};
}

rhi::Result<void> RendererCore::create_pipelines() {
    // Mit der Stufe Raytracing zeichnen die Vorwärts-Pässe immer mit den Varianten mit Ray Queries
    // (R6.6); ob ein Bild Strahlen nutzt, schalten Werte im Frame.
    const bool rays = ray_capable() && pbr_rt_fragment && terrain_rt_fragment && grass_rt_fragment;
    const rhi::Shader* pbr_fs = rays ? pbr_rt_fragment.get() : pbr_fragment.get();
    const rhi::Shader* terrain_fs = rays ? terrain_rt_fragment.get() : terrain_fragment.get();
    const rhi::Shader* grass_fs = rays ? grass_rt_fragment.get() : grass_fragment.get();
    for (usize i = 0; i < pbr.size(); ++i) {
        const bool blend = i >= 2;
        auto pipeline = device->create_pipeline({
            .vertex = pbr_vertex.get(),
            .fragment = pbr_fs,
            .color_format = hdr_format,

            .second_color_format = motion_format,
            .depth_format = depth_format,
            // Umgekehrte Tiefe: näher heißt größer.
            .depth_compare = rhi::CompareOp::Greater,
            .depth_write = !blend,
            .cull_mode = (i % 2 == 1) ? rhi::CullMode::None : rhi::CullMode::Back,
            .blend = blend ? rhi::BlendMode::Alpha : rhi::BlendMode::None,
            // Durchsichtiges lässt die Bewegung des Undurchsichtigen dahinter stehen.
            .second_color_write = !blend,
        });
        if (!pipeline) {
            return std::unexpected("Renderer, PBR-Pipeline: " + pipeline.error());
        }
        pbr[i] = *std::move(pipeline);
    }
    const bool meshlets = mesh_capable();
    for (usize i = 0; meshlets && i < pbr_meshlets.size(); ++i) {
        const bool blend = i >= 2;
        auto pipeline = device->create_pipeline({
            .task = cull_task.get(),
            .mesh = pbr_mesh.get(),
            .fragment = pbr_fs,
            .color_format = hdr_format,

            .second_color_format = motion_format,
            .depth_format = depth_format,
            .depth_compare = rhi::CompareOp::Greater,
            .depth_write = !blend,
            .cull_mode = (i % 2 == 1) ? rhi::CullMode::None : rhi::CullMode::Back,
            .blend = blend ? rhi::BlendMode::Alpha : rhi::BlendMode::None,
            // Durchsichtiges lässt die Bewegung des Undurchsichtigen dahinter stehen.
            .second_color_write = !blend,
        });
        if (!pipeline) {
            return std::unexpected("Renderer, PBR-Pipeline (Mesh Shader): " + pipeline.error());
        }
        pbr_meshlets[i] = *std::move(pipeline);
    }
    if (auto result = create_shadow_pipelines(shadow_bias_constant, shadow_bias_slope); !result) {
        return result;
    }
    auto lines_pipeline = device->create_pipeline({.vertex = debug_vertex.get(),
                                                   .fragment = debug_fragment.get(),
                                                   .color_format = hdr_format,

                                                   .second_color_format = motion_format,
                                                   .depth_format = depth_format,
                                                   .depth_compare = rhi::CompareOp::GreaterOrEqual,
                                                   .depth_write = false,
                                                   .second_color_write = false});
    if (!lines_pipeline) {
        return std::unexpected("Renderer, Debug-Linien: " + lines_pipeline.error());
    }
    debug_lines = *std::move(lines_pipeline);
    auto top_lines_pipeline = device->create_pipeline({.vertex = debug_vertex.get(),
                                                       .fragment = debug_fragment.get(),
                                                       .color_format = hdr_format,

                                                       .second_color_format = motion_format,
                                                       .depth_format = depth_format,
                                                       .depth_compare = rhi::CompareOp::Always,
                                                       .depth_write = false,
                                                       .second_color_write = false});
    if (!top_lines_pipeline) {
        return std::unexpected("Renderer, Debug-Linien über allem: " + top_lines_pipeline.error());
    }
    debug_lines_on_top = *std::move(top_lines_pipeline);
    auto tonemap_pipeline = device->create_pipeline({.vertex = fullscreen_vertex.get(),
                                                     .fragment = tonemap_fragment.get(),
                                                     .color_format = target_format});
    if (!tonemap_pipeline) {
        return std::unexpected("Renderer, Tone Mapping: " + tonemap_pipeline.error());
    }
    tonemap = *std::move(tonemap_pipeline);
    // Himmel als Vollbild in das HDR-Ziel (R6.4).
    auto sky_pipeline = device->create_pipeline(
        {.vertex = sky_vertex.get(), .fragment = sky_fragment.get(), .color_format = hdr_format});
    if (!sky_pipeline) {
        return std::unexpected("Renderer, Himmel: " + sky_pipeline.error());
    }
    sky_draw = *std::move(sky_pipeline);
    for (usize i = 0; i < id_pipelines.size(); ++i) {
        auto pipeline = device->create_pipeline(
            {.vertex = id_vertex.get(),
             .fragment = id_fragment.get(),
             .color_format = id_format,
             .depth_format = depth_format,
             .depth_compare = rhi::CompareOp::Greater,
             .cull_mode = i == 0 ? rhi::CullMode::Back : rhi::CullMode::None});
        if (!pipeline) {
            return std::unexpected("Renderer, ID-Puffer: " + pipeline.error());
        }
        id_pipelines[i] = *std::move(pipeline);
    }
    for (usize i = 0; meshlets && i < id_meshlets.size(); ++i) {
        auto pipeline = device->create_pipeline(
            {.task = cull_task.get(),
             .mesh = id_mesh.get(),
             .fragment = id_fragment.get(),
             .color_format = id_format,
             .depth_format = depth_format,
             .depth_compare = rhi::CompareOp::Greater,
             .cull_mode = i == 0 ? rhi::CullMode::Back : rhi::CullMode::None});
        if (!pipeline) {
            return std::unexpected("Renderer, ID-Puffer (Mesh Shader): " + pipeline.error());
        }
        id_meshlets[i] = *std::move(pipeline);
    }
    auto terrain_pipeline = device->create_pipeline({.vertex = terrain_vertex.get(),
                                                     .fragment = terrain_fs,
                                                     .color_format = hdr_format,

                                                     .second_color_format = motion_format,
                                                     .depth_format = depth_format,
                                                     .depth_compare = rhi::CompareOp::Greater,
                                                     .cull_mode = rhi::CullMode::Back});
    if (!terrain_pipeline) {
        return std::unexpected("Renderer, Terrain: " + terrain_pipeline.error());
    }
    terrain = *std::move(terrain_pipeline);
    auto terrain_id_pipeline = device->create_pipeline({.vertex = terrain_id_vertex.get(),
                                                        .fragment = terrain_id_fragment.get(),
                                                        .color_format = id_format,
                                                        .depth_format = depth_format,
                                                        .depth_compare = rhi::CompareOp::Greater,
                                                        .cull_mode = rhi::CullMode::Back});
    if (!terrain_id_pipeline) {
        return std::unexpected("Renderer, ID-Puffer des Terrains: " + terrain_id_pipeline.error());
    }
    terrain_id = *std::move(terrain_id_pipeline);
    // Gras (R6.5): Halme ohne Indexpuffer, von beiden Seiten sichtbar.
    auto grass_pipeline = device->create_pipeline({.vertex = grass_vertex.get(),
                                                   .fragment = grass_fs,
                                                   .color_format = hdr_format,
                                                   .second_color_format = motion_format,
                                                   .depth_format = depth_format,
                                                   .depth_compare = rhi::CompareOp::Greater,
                                                   .cull_mode = rhi::CullMode::None});
    if (!grass_pipeline) {
        return std::unexpected("Renderer, Gras: " + grass_pipeline.error());
    }
    grass = *std::move(grass_pipeline);
    // Impostors (R6.7): Rechtecke zur Kamera, beide Seiten.
    const rhi::Shader* impostor_fs =
        rays && impostor_rt_fragment ? impostor_rt_fragment.get() : impostor_fragment.get();
    auto impostor_pipeline = device->create_pipeline({.vertex = impostor_vertex.get(),
                                                      .fragment = impostor_fs,
                                                      .color_format = hdr_format,
                                                      .second_color_format = motion_format,
                                                      .depth_format = depth_format,
                                                      .depth_compare = rhi::CompareOp::Greater,
                                                      .cull_mode = rhi::CullMode::None});
    if (!impostor_pipeline) {
        return std::unexpected("Renderer, Impostors: " + impostor_pipeline.error());
    }
    impostor = *std::move(impostor_pipeline);
    // Partikel (R6.8): Vierecke zur Kamera, vormultipliziertes Alpha, ohne Tiefenpuffer (der
    // Shader vergleicht selbst mit der Tiefe der Szene, für weiches Ausblenden).
    auto particle_pipeline = device->create_pipeline({.vertex = particle_vertex.get(),
                                                      .fragment = particle_fragment.get(),
                                                      .color_format = hdr_format,
                                                      .cull_mode = rhi::CullMode::None,
                                                      .blend = rhi::BlendMode::Premultiplied});
    if (!particle_pipeline) {
        return std::unexpected("Renderer, Partikel: " + particle_pipeline.error());
    }
    particle_draw = *std::move(particle_pipeline);
    if (meshlets) {
        auto forward = device->create_pipeline({.task = cull_task.get(),
                                                .mesh = terrain_mesh.get(),
                                                .fragment = terrain_fs,
                                                .color_format = hdr_format,

                                                .second_color_format = motion_format,
                                                .depth_format = depth_format,
                                                .depth_compare = rhi::CompareOp::Greater,
                                                .cull_mode = rhi::CullMode::Back});
        auto ids = device->create_pipeline({.task = cull_task.get(),
                                            .mesh = terrain_id_mesh.get(),
                                            .fragment = terrain_id_fragment.get(),
                                            .color_format = id_format,
                                            .depth_format = depth_format,
                                            .depth_compare = rhi::CompareOp::Greater,
                                            .cull_mode = rhi::CullMode::Back});
        if (!forward || !ids) {
            return std::unexpected("Renderer, Terrain (Mesh Shader): " +
                                   (!forward ? forward.error() : ids.error()));
        }
        terrain_meshlets = *std::move(forward);
        terrain_id_meshlets = *std::move(ids);
    }
    auto cull_pipeline = device->create_compute_pipeline({.compute = cull_compute.get()});
    if (!cull_pipeline) {
        return std::unexpected("Renderer, Prüfen der Meshlets: " + cull_pipeline.error());
    }
    cull = *std::move(cull_pipeline);
    auto hiz_pipeline = device->create_compute_pipeline({.compute = hiz_compute.get()});
    if (!hiz_pipeline) {
        return std::unexpected("Renderer, Hi-Z: " + hiz_pipeline.error());
    }
    hiz = *std::move(hiz_pipeline);
    auto skinning_pipeline = device->create_compute_pipeline({.compute = skinning_compute.get()});
    if (!skinning_pipeline) {
        return std::unexpected("Renderer, Skinning: " + skinning_pipeline.error());
    }
    skinning = *std::move(skinning_pipeline);
    // Bildaufbau (R6.2): TAA, Bloom abwärts und aufwärts, Histogramm und Belichtung.
    struct ComputeSpec {
        const char* name;
        rhi::Shader* shader;
        std::unique_ptr<rhi::Pipeline>* pipeline;
    };
    const std::array post_specs{
        ComputeSpec{"TAA", taa_compute.get(), &taa},
        ComputeSpec{"Bloom abwärts", bloom_downsample.get(), &bloom_down},
        ComputeSpec{"Bloom aufwärts", bloom_upsample.get(), &bloom_up},
        ComputeSpec{"Histogramm", exposure_histogram.get(), &histogram},
        ComputeSpec{"Belichtung", exposure_average.get(), &exposure},
        // Lichter im Dunkeln (R6.3).
        ComputeSpec{"Lichter einsortieren", cluster_compute.get(), &cluster},
        // Himmel, Tag-Nacht und Nebel (R6.4).
        ComputeSpec{"Durchlässigkeit", transmittance_compute.get(), &transmittance},
        ComputeSpec{"Mehrfachstreuung", multiscatter_compute.get(), &multiscatter},
        ComputeSpec{"Himmelsansicht", sky_view_compute.get(), &sky_view},
        ComputeSpec{"Luftperspektive", aerial_compute.get(), &aerial},
        ComputeSpec{"Umgebungslicht", sky_sh_compute.get(), &sky_sh},
        ComputeSpec{"Nebel streuen", fog_inject_compute.get(), &fog_inject},
        ComputeSpec{"Nebel glätten", fog_resolve_compute.get(), &fog_resolve},
        ComputeSpec{"Nebel integrieren", fog_integrate_compute.get(), &fog_integrate},
        ComputeSpec{"Entrauschen (Bewegung)", denoise_motion_compute.get(), &denoise_motion},
        ComputeSpec{"Entrauschen (Verlauf)", denoise_temporal_compute.get(), &denoise_temporal},
        ComputeSpec{"Entrauschen (Filter)", denoise_filter_compute.get(), &denoise_filter},
        // Feuer, Spuren und Kamera (R6.8).
        ComputeSpec{"Partikel leeren", particle_clear_compute.get(), &particle_clear},
        ComputeSpec{"Partikel simulieren", particle_simulate_compute.get(), &particle_simulate},
        ComputeSpec{"Partikel zählen", particle_prefix_compute.get(), &particle_prefix},
        ComputeSpec{"Partikel sortieren", particle_scatter_compute.get(), &particle_scatter},
        ComputeSpec{"Tiefenschärfe", dof_compute.get(), &depth_of_field},
        ComputeSpec{"Bewegungsunschärfe", motion_blur_compute.get(), &motion_blur},
        ComputeSpec{"Linsenreflexe", lens_flare_compute.get(), &lens_flare},
    };
    for (const ComputeSpec& spec : post_specs) {
        auto pipeline = device->create_compute_pipeline({.compute = spec.shader});
        if (!pipeline) {
            return std::unexpected(std::format("Renderer, {}: {}", spec.name, pipeline.error()));
        }
        *spec.pipeline = *std::move(pipeline);
    }
    // Raytracing (R6.6): ohne die Stufe bleiben diese Pipelines leer.
    const std::array ray_specs{
        ComputeSpec{"Instanzen der TLAS", tlas_instances_compute.get(), &tlas_fill},
        ComputeSpec{"Probes (Strahlen)", probe_trace_compute.get(), &probe_trace},
        ComputeSpec{"Probes (aktualisieren)", probe_update_compute.get(), &probe_update},
        ComputeSpec{"Verdeckung (Strahlen)", occlusion_rt_compute.get(), &occlusion_rays},
        ComputeSpec{"Verdeckung (Bildraum)", occlusion_compute.get(), &occlusion_screen},
        ComputeSpec{"Verdeckung auftragen", occlusion_apply_compute.get(), &occlusion_apply},
    };
    for (const ComputeSpec& spec : ray_specs) {
        if (spec.shader == nullptr) {
            spec.pipeline->reset();
            continue;
        }
        auto pipeline = device->create_compute_pipeline({.compute = spec.shader});
        if (!pipeline) {
            return std::unexpected(std::format("Renderer, {}: {}", spec.name, pipeline.error()));
        }
        *spec.pipeline = *std::move(pipeline);
    }
    return {};
}

rhi::Result<void> RendererCore::create_shadow_pipelines(f32 constant, f32 slope) {
    for (const bool masked : {false, true}) {
        auto pipeline = device->create_pipeline({
            .vertex = shadow_vertex.get(),
            .fragment = masked ? shadow_fragment.get() : nullptr,
            .depth_format = depth_format,
            .depth_compare = rhi::CompareOp::LessOrEqual,
            .depth_bias_constant = constant,
            .depth_bias_slope = slope,
            // Ohne Aussortieren werfen auch einseitige Flächen von hinten Schatten.
            .cull_mode = rhi::CullMode::None,
        });
        if (!pipeline) {
            return std::unexpected("Renderer, Schatten-Pipeline: " + pipeline.error());
        }
        (masked ? shadow_masked : shadow_opaque) = *std::move(pipeline);
        if (!mesh_capable()) {
            continue;
        }
        auto meshlets = device->create_pipeline({
            .task = cull_task.get(),
            .mesh = shadow_mesh.get(),
            .fragment = masked ? shadow_fragment.get() : nullptr,
            .depth_format = depth_format,
            .depth_compare = rhi::CompareOp::LessOrEqual,
            .depth_bias_constant = constant,
            .depth_bias_slope = slope,
            .cull_mode = rhi::CullMode::None,
        });
        if (!meshlets) {
            return std::unexpected("Renderer, Schatten-Pipeline (Mesh Shader): " +
                                   meshlets.error());
        }
        (masked ? shadow_masked_meshlets : shadow_opaque_meshlets) = *std::move(meshlets);
    }
    auto terrain_pipeline = device->create_pipeline({
        .vertex = terrain_shadow_vertex.get(),
        .depth_format = depth_format,
        .depth_compare = rhi::CompareOp::LessOrEqual,
        .depth_bias_constant = constant,
        .depth_bias_slope = slope,
        .cull_mode = rhi::CullMode::None,
    });
    if (!terrain_pipeline) {
        return std::unexpected("Renderer, Schatten des Terrains: " + terrain_pipeline.error());
    }
    terrain_shadow = *std::move(terrain_pipeline);
    if (mesh_capable()) {
        auto meshlets = device->create_pipeline({
            .task = cull_task.get(),
            .mesh = terrain_shadow_mesh.get(),
            .depth_format = depth_format,
            .depth_compare = rhi::CompareOp::LessOrEqual,
            .depth_bias_constant = constant,
            .depth_bias_slope = slope,
            .cull_mode = rhi::CullMode::None,
        });
        if (!meshlets) {
            return std::unexpected("Renderer, Schatten des Terrains (Mesh Shader): " +
                                   meshlets.error());
        }
        terrain_shadow_meshlets = *std::move(meshlets);
    }
    shadow_bias_constant = constant;
    shadow_bias_slope = slope;
    return {};
}

// Durchsichtiges zeichnet draw_blend() sortiert, nicht draw_job() (keine Pipeline).
detail::CategoryPipelines RendererCore::forward_pipelines(bool mesh_shaders) const {
    if (mesh_shaders) {
        return {terrain_meshlets.get(),
                pbr_meshlets[0].get(),
                pbr_meshlets[0].get(),
                pbr_meshlets[1].get(),
                pbr_meshlets[1].get(),
                nullptr,
                nullptr};
    }
    return {terrain.get(), pbr[0].get(), pbr[0].get(), pbr[1].get(),
            pbr[1].get(),  nullptr,      nullptr};
}

detail::CategoryPipelines RendererCore::shadow_pipelines(bool mesh_shaders) const {
    if (mesh_shaders) {
        return {terrain_shadow_meshlets.get(), shadow_opaque_meshlets.get(),
                shadow_masked_meshlets.get(),  shadow_opaque_meshlets.get(),
                shadow_masked_meshlets.get(),  shadow_masked_meshlets.get(),
                shadow_masked_meshlets.get()};
    }
    // Durchsichtiges wirft Schatten mit der Alpha-Maske seines Materials (TD-43).
    return {terrain_shadow.get(), shadow_opaque.get(), shadow_masked.get(), shadow_opaque.get(),
            shadow_masked.get(),  shadow_masked.get(), shadow_masked.get()};
}

detail::CategoryPipelines RendererCore::pick_pipelines(bool mesh_shaders) const {
    if (mesh_shaders) {
        return {terrain_id_meshlets.get(), id_meshlets[0].get(), id_meshlets[0].get(),
                id_meshlets[1].get(),      id_meshlets[1].get(), id_meshlets[0].get(),
                id_meshlets[1].get()};
    }
    // Durchsichtiges zählt bei der Auswahl wie Undurchsichtiges.
    return {terrain_id.get(),      id_pipelines[0].get(), id_pipelines[0].get(),
            id_pipelines[1].get(), id_pipelines[1].get(), id_pipelines[0].get(),
            id_pipelines[1].get()};
}

} // namespace ngine::render
