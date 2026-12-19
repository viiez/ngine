module;

#include <cctype>
#include <optional>
#include <string>
#include <string_view>

module ngine.render;

import ngine.core;

namespace ngine::render {

RenderSettings quality_settings(Quality quality) {
    RenderSettings settings{.quality = quality};
    switch (quality) {
    case Quality::Low:
        settings.shadow_resolution = 1024;
        settings.bloom_levels = 4;
        settings.cluster_x = 16;
        settings.cluster_y = 9;
        settings.cluster_z = 24;
        settings.shadow_atlas = 2048;
        settings.spot_shadows = 2;
        settings.point_shadows = 1;
        settings.fog_x = 80;
        settings.fog_y = 45;
        settings.fog_z = 32;
        settings.vegetation_distance = 160.0f;
        settings.vegetation_shadows = 30.0f;
        settings.vegetation_density = 0.5f;
        settings.grass_distance = 25.0f;
        settings.grass_density = 0.5f;
        // Ohne Raytracing (integrierte Grafik): Verdeckung im Bildraum mit wenigen Proben.
        settings.ray_tracing = false;
        settings.global_illumination = false;
        settings.ao_samples = 4;
        // Integrierte Grafik: Szene in zwei Dritteln der Auflösung, früh Impostors.
        settings.denoise_passes = 2;
        settings.resolution_scale = 0.67f;
        settings.impostor_distance = 40.0f;
        // Wenige Partikel, kurze Unschärfe.
        settings.particle_budget = 4096;
        settings.dof_samples = 8;
        settings.motion_blur_samples = 4;
        break;
    case Quality::Medium:
        settings.shadow_resolution = 1536;
        settings.cluster_x = 24;
        settings.cluster_y = 14;
        settings.cluster_z = 32;
        settings.shadow_atlas = 2048;
        settings.spot_shadows = 4;
        settings.point_shadows = 1;
        settings.fog_x = 120;
        settings.fog_y = 68;
        settings.fog_z = 48;
        settings.vegetation_distance = 200.0f;
        settings.vegetation_shadows = 50.0f;
        settings.vegetation_density = 0.75f;
        settings.grass_distance = 35.0f;
        settings.grass_density = 0.75f;
        settings.ray_distance = 100.0f;
        settings.blas_budget = 150000;
        settings.soft_shadow_distance = 40.0f;
        settings.soft_shadow_rays = 2;
        settings.ao_samples = 6;
        settings.gi_cascades = 1;
        settings.gi_rays = 64;
        settings.gi_update_period = 8;
        settings.denoise_passes = 2;
        settings.resolution_scale = 0.85f;
        settings.impostor_distance = 60.0f;
        settings.particle_budget = 8192;
        settings.dof_samples = 12;
        settings.motion_blur_samples = 6;
        break;
    case Quality::High: settings.shadow_resolution = 2048; break;
    case Quality::Ultra:
        settings.shadow_resolution = 4096;
        settings.bloom_levels = 7;
        settings.cluster_x = 48;
        settings.cluster_y = 27;
        settings.cluster_z = 64;
        settings.point_shadows = 4;
        settings.fog_x = 240;
        settings.fog_y = 135;
        settings.fog_z = 96;
        settings.vegetation_shadows = 120.0f;
        settings.grass_distance = 70.0f;
        settings.grass_density = 1.25f;
        settings.ray_distance = 250.0f;
        settings.blas_budget = 500000;
        settings.soft_shadow_distance = 100.0f;
        settings.soft_shadow_rays = 8;
        settings.ao_samples = 12;
        settings.ao_rays = 2;
        settings.gi_rays = 128;
        settings.gi_update_period = 2;
        settings.denoise_passes = 4;
        settings.impostor_distance = 130.0f;
        settings.particle_budget = 32768;
        settings.dof_samples = 24;
        settings.motion_blur_samples = 12;
        break;
    }
    return settings;
}

std::string_view quality_name(Quality quality) {
    switch (quality) {
    case Quality::Low: return "niedrig";
    case Quality::Medium: return "mittel";
    case Quality::High: return "hoch";
    case Quality::Ultra: return "ultra";
    }
    return "hoch";
}

std::optional<Quality> parse_quality(std::string_view text) {
    std::string lower;
    lower.reserve(text.size());
    for (const char c : text) {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    if (lower == "niedrig" || lower == "low" || lower == "0") {
        return Quality::Low;
    }
    if (lower == "mittel" || lower == "medium" || lower == "1") {
        return Quality::Medium;
    }
    if (lower == "hoch" || lower == "high" || lower == "2") {
        return Quality::High;
    }
    if (lower == "ultra" || lower == "3") {
        return Quality::Ultra;
    }
    return std::nullopt;
}

} // namespace ngine::render
