module;

#include <span>

// Eingebaute Shader als SPIR-V. Die Daten erzeugt CMake beim Bauen aus den .slang-Dateien.
export module ngine.shaders;

import ngine.core;
import ngine.rhi;

namespace ngine::shaders::detail {

constexpr u32 triangle_vertex[] = {
#include "triangle_vertex.spv.inc"
};

constexpr u32 triangle_fragment[] = {
#include "triangle_fragment.spv.inc"
};

constexpr u32 voxel_vertex[] = {
#include "voxel_vertex.spv.inc"
};

constexpr u32 voxel_fragment[] = {
#include "voxel_fragment.spv.inc"
};

constexpr u32 fullscreen_vertex[] = {
#include "fullscreen_vertex.spv.inc"
};

constexpr u32 fullscreen_fragment[] = {
#include "fullscreen_fragment.spv.inc"
};

constexpr u32 pbr_vertex[] = {
#include "pbr_vertex.spv.inc"
};

constexpr u32 pbr_fragment[] = {
#include "pbr_fragment.spv.inc"
};

constexpr u32 shadow_vertex[] = {
#include "shadow_vertex.spv.inc"
};

constexpr u32 shadow_fragment[] = {
#include "shadow_fragment.spv.inc"
};

constexpr u32 debug_vertex[] = {
#include "debug_vertex.spv.inc"
};

constexpr u32 debug_fragment[] = {
#include "debug_fragment.spv.inc"
};

constexpr u32 id_vertex[] = {
#include "id_vertex.spv.inc"
};

constexpr u32 id_fragment[] = {
#include "id_fragment.spv.inc"
};

constexpr u32 terrain_vertex[] = {
#include "terrain_vertex.spv.inc"
};

constexpr u32 terrain_fragment[] = {
#include "terrain_fragment.spv.inc"
};

constexpr u32 terrain_shadow_vertex[] = {
#include "terrain_shadow_vertex.spv.inc"
};

constexpr u32 terrain_id_vertex[] = {
#include "terrain_id_vertex.spv.inc"
};

constexpr u32 terrain_id_fragment[] = {
#include "terrain_id_fragment.spv.inc"
};

constexpr u32 tonemap_fragment[] = {
#include "tonemap_fragment.spv.inc"
};

constexpr u32 ui_vertex[] = {
#include "ui_vertex.spv.inc"
};

constexpr u32 ui_fragment[] = {
#include "ui_fragment.spv.inc"
};

constexpr u32 gradient_compute[] = {
#include "gradient_compute.spv.inc"
};

constexpr u32 pbr_mesh[] = {
#include "pbr_mesh.spv.inc"
};

constexpr u32 shadow_mesh[] = {
#include "shadow_mesh.spv.inc"
};

constexpr u32 id_mesh[] = {
#include "id_mesh.spv.inc"
};

constexpr u32 terrain_mesh[] = {
#include "terrain_mesh.spv.inc"
};

constexpr u32 terrain_shadow_mesh[] = {
#include "terrain_shadow_mesh.spv.inc"
};

constexpr u32 terrain_id_mesh[] = {
#include "terrain_id_mesh.spv.inc"
};

constexpr u32 cull_task[] = {
#include "cull_task.spv.inc"
};

constexpr u32 cull_compute[] = {
#include "cull_compute.spv.inc"
};

constexpr u32 hiz_compute[] = {
#include "hiz_compute.spv.inc"
};

constexpr u32 skinning_compute[] = {
#include "skinning_compute.spv.inc"
};

constexpr u32 taa_compute[] = {
#include "taa_compute.spv.inc"
};

constexpr u32 bloom_downsample[] = {
#include "bloom_downsample.spv.inc"
};

constexpr u32 bloom_upsample[] = {
#include "bloom_upsample.spv.inc"
};

constexpr u32 exposure_histogram[] = {
#include "exposure_histogram.spv.inc"
};

constexpr u32 exposure_average[] = {
#include "exposure_average.spv.inc"
};

constexpr u32 cluster_compute[] = {
#include "cluster_compute.spv.inc"
};

constexpr u32 transmittance_compute[] = {
#include "transmittance_compute.spv.inc"
};

constexpr u32 multiscatter_compute[] = {
#include "multiscatter_compute.spv.inc"
};

constexpr u32 sky_view_compute[] = {
#include "sky_view_compute.spv.inc"
};

constexpr u32 aerial_compute[] = {
#include "aerial_compute.spv.inc"
};

constexpr u32 sky_sh_compute[] = {
#include "sky_sh_compute.spv.inc"
};

constexpr u32 sky_vertex[] = {
#include "sky_vertex.spv.inc"
};

constexpr u32 sky_fragment[] = {
#include "sky_fragment.spv.inc"
};

constexpr u32 fog_inject_compute[] = {
#include "fog_inject_compute.spv.inc"
};

constexpr u32 pbr_rt_fragment[] = {
#include "pbr_rt_fragment.spv.inc"
};

constexpr u32 terrain_rt_fragment[] = {
#include "terrain_rt_fragment.spv.inc"
};

constexpr u32 grass_rt_fragment[] = {
#include "grass_rt_fragment.spv.inc"
};

constexpr u32 tlas_instances_compute[] = {
#include "tlas_instances_compute.spv.inc"
};

constexpr u32 probe_trace_compute[] = {
#include "probe_trace_compute.spv.inc"
};

constexpr u32 probe_update_compute[] = {
#include "probe_update_compute.spv.inc"
};

constexpr u32 occlusion_compute[] = {
#include "occlusion_compute.spv.inc"
};

constexpr u32 occlusion_rt_compute[] = {
#include "occlusion_rt_compute.spv.inc"
};

constexpr u32 occlusion_apply_compute[] = {
#include "occlusion_apply_compute.spv.inc"
};

constexpr u32 fog_resolve_compute[] = {
#include "fog_resolve_compute.spv.inc"
};

constexpr u32 fog_integrate_compute[] = {
#include "fog_integrate_compute.spv.inc"
};

constexpr u32 grass_vertex[] = {
#include "grass_vertex.spv.inc"
};

constexpr u32 grass_fragment[] = {
#include "grass_fragment.spv.inc"
};

constexpr u32 denoise_motion_compute[] = {
#include "denoise_motion_compute.spv.inc"
};

constexpr u32 denoise_temporal_compute[] = {
#include "denoise_temporal_compute.spv.inc"
};

constexpr u32 denoise_filter_compute[] = {
#include "denoise_filter_compute.spv.inc"
};

constexpr u32 impostor_vertex[] = {
#include "impostor_vertex.spv.inc"
};

constexpr u32 impostor_fragment[] = {
#include "impostor_fragment.spv.inc"
};

constexpr u32 impostor_rt_fragment[] = {
#include "impostor_rt_fragment.spv.inc"
};

constexpr u32 particle_clear_compute[] = {
#include "particle_clear_compute.spv.inc"
};

constexpr u32 particle_simulate_compute[] = {
#include "particle_simulate_compute.spv.inc"
};

constexpr u32 particle_prefix_compute[] = {
#include "particle_prefix_compute.spv.inc"
};

constexpr u32 particle_scatter_compute[] = {
#include "particle_scatter_compute.spv.inc"
};

constexpr u32 particle_vertex[] = {
#include "particle_vertex.spv.inc"
};

constexpr u32 particle_fragment[] = {
#include "particle_fragment.spv.inc"
};

constexpr u32 dof_compute[] = {
#include "dof_compute.spv.inc"
};

constexpr u32 motion_blur_compute[] = {
#include "motion_blur_compute.spv.inc"
};

constexpr u32 lens_flare_compute[] = {
#include "lens_flare_compute.spv.inc"
};

} // namespace ngine::shaders::detail

export namespace ngine::shaders {

rhi::ShaderDesc triangle_vertex() {
    return {rhi::ShaderStage::Vertex, detail::triangle_vertex, "vertex_main"};
}

rhi::ShaderDesc triangle_fragment() {
    return {rhi::ShaderStage::Fragment, detail::triangle_fragment, "fragment_main"};
}

// Voxel-Terrain (Durchstich D1). Erwartet Push Constants wie voxel.slang: Matrix in Zeilen
// (64 Bytes), Licht (16), Kamera mit Nebel (16) und die Adresse der Eckpunkte (8).
rhi::ShaderDesc voxel_vertex() {
    return {rhi::ShaderStage::Vertex, detail::voxel_vertex, "vertex_main"};
}

rhi::ShaderDesc voxel_fragment() {
    return {rhi::ShaderStage::Fragment, detail::voxel_fragment, "fragment_main"};
}

// Zeichnet eine Textur über das ganze Ziel (drei Eckpunkte, ohne Puffer). Push Constants: Index
// der Textur und des Samplers im bindlosen Satz (je u32).
rhi::ShaderDesc fullscreen_vertex() {
    return {rhi::ShaderStage::Vertex, detail::fullscreen_vertex, "vertex_main"};
}

rhi::ShaderDesc fullscreen_fragment() {
    return {rhi::ShaderStage::Fragment, detail::fullscreen_fragment, "fragment_main"};
}

// PBR-Materialien im Vorwärts-Pass (pbr.slang). Seit R3.5 GPU-getrieben (driven.slang): Push
// Constants wie render::detail::DrivenPush, die Instanz kommt als erste Instanz des Draws
// (Rückfallpfad) bzw. über den Task-Shader (pbr_mesh()); der Frame wie render::GpuFrame.
rhi::ShaderDesc pbr_vertex() {
    return {rhi::ShaderStage::Vertex, detail::pbr_vertex, "vertex_main"};
}

rhi::ShaderDesc pbr_fragment() {
    return {rhi::ShaderStage::Fragment, detail::pbr_fragment, "fragment_main"};
}

// Schattenkarten der Sonne (shadow.slang): nur Tiefe. Push Constants wie render::detail::DrivenPush
// mit der Kaskade. Den Fragment-Shader brauchen nur Materialien mit Alpha-Maske.
rhi::ShaderDesc shadow_vertex() {
    return {rhi::ShaderStage::Vertex, detail::shadow_vertex, "vertex_main"};
}

rhi::ShaderDesc shadow_fragment() {
    return {rhi::ShaderStage::Fragment, detail::shadow_fragment, "fragment_main"};
}

// Debug-Linien (debug.slang), sechs Eckpunkte pro Linie. Push Constants: Adressen der Linien und
// des Frames (je 8), Größe des Ziels in Pixeln (2 × f32), Breite in Pixeln (f32).
rhi::ShaderDesc debug_vertex() {
    return {rhi::ShaderStage::Vertex, detail::debug_vertex, "vertex_main"};
}

rhi::ShaderDesc debug_fragment() {
    return {rhi::ShaderStage::Fragment, detail::debug_fragment, "fragment_main"};
}

// ID-Puffer für die Auswahl im Editor (id.slang): schreibt die Kennung der Instanz in ein
// R32Uint-Ziel. Push Constants wie render::detail::DrivenPush (R3.5).
rhi::ShaderDesc id_vertex() {
    return {rhi::ShaderStage::Vertex, detail::id_vertex, "vertex_main"};
}

rhi::ShaderDesc id_fragment() {
    return {rhi::ShaderStage::Fragment, detail::id_fragment, "fragment_main"};
}

// Voxel-Terrain (terrain.slang, R3.1): Netze aus voxel::Vertex mit Beleuchtung wie pbr.slang,
// dazu Schattenkarten und ID-Puffer. Push Constants wie render::detail::DrivenPush (R3.5).
rhi::ShaderDesc terrain_vertex() {
    return {rhi::ShaderStage::Vertex, detail::terrain_vertex, "vertex_main"};
}

rhi::ShaderDesc terrain_fragment() {
    return {rhi::ShaderStage::Fragment, detail::terrain_fragment, "fragment_main"};
}

rhi::ShaderDesc terrain_shadow_vertex() {
    return {rhi::ShaderStage::Vertex, detail::terrain_shadow_vertex, "shadow_vertex_main"};
}

rhi::ShaderDesc terrain_id_vertex() {
    return {rhi::ShaderStage::Vertex, detail::terrain_id_vertex, "id_vertex_main"};
}

rhi::ShaderDesc terrain_id_fragment() {
    return {rhi::ShaderStage::Fragment, detail::terrain_id_fragment, "id_fragment_main"};
}

// Tone Mapping (tonemap.slang) mit dem Vertex-Shader von fullscreen_vertex(). Push Constants:
// Index der HDR-Textur (u32), Belichtung (f32), 1 für eigene sRGB-Kodierung (u32).
rhi::ShaderDesc tonemap_fragment() {
    return {rhi::ShaderStage::Fragment, detail::tonemap_fragment, "fragment_main"};
}

// Editor-UI (ui.slang): Dreiecke aus der Zeichenliste von Dear ImGui. Push Constants: Adresse der
// Eckpunkte (8, wie editor_ui::UiVertex), Skalierung und Verschiebung von Pixeln in
// Clip-Koordinaten (je 2 × f32), Index der Textur und des Samplers, 1 für eigene sRGB-Kodierung
// (je u32).
rhi::ShaderDesc ui_vertex() {
    return {rhi::ShaderStage::Vertex, detail::ui_vertex, "vertex_main"};
}

rhi::ShaderDesc ui_fragment() {
    return {rhi::ShaderStage::Fragment, detail::ui_fragment, "fragment_main"};
}

// Testmuster: Farbverlauf in eine Storage-Textur, Gruppen zu 8×8. Push Constants: Index der
// Storage-Textur, Breite, Höhe (je u32) und Blauanteil (f32).
rhi::ShaderDesc gradient_compute() {
    return {rhi::ShaderStage::Compute, detail::gradient_compute, "compute_main"};
}

// Mesh Shader der Szene (R3.5, driven.slang): je ein Meshlet pro Arbeitsgruppe, ausgewählt von
// cull_task(). Gleiche Ausgabe wie der Vertex-Shader derselben Datei.
rhi::ShaderDesc pbr_mesh() {
    return {rhi::ShaderStage::Mesh, detail::pbr_mesh, "mesh_main"};
}

rhi::ShaderDesc shadow_mesh() {
    return {rhi::ShaderStage::Mesh, detail::shadow_mesh, "mesh_main"};
}

rhi::ShaderDesc id_mesh() {
    return {rhi::ShaderStage::Mesh, detail::id_mesh, "mesh_main"};
}

rhi::ShaderDesc terrain_mesh() {
    return {rhi::ShaderStage::Mesh, detail::terrain_mesh, "mesh_main"};
}

rhi::ShaderDesc terrain_shadow_mesh() {
    return {rhi::ShaderStage::Mesh, detail::terrain_shadow_mesh, "shadow_mesh_main"};
}

rhi::ShaderDesc terrain_id_mesh() {
    return {rhi::ShaderStage::Mesh, detail::terrain_id_mesh, "id_mesh_main"};
}

// Prüfen der Meshlets (cull.slang, R3.5): Task-Shader für den Mesh-Shader-Pfad, Compute-Shader
// für den Rückfallpfad mit indirekten Draws. Gruppen zu 32 Meshlets.
rhi::ShaderDesc cull_task() {
    return {rhi::ShaderStage::Task, detail::cull_task, "cull_task"};
}

rhi::ShaderDesc cull_compute() {
    return {rhi::ShaderStage::Compute, detail::cull_compute, "cull_compute"};
}

// Hi-Z (hiz.slang, R3.5): eine Stufe der Tiefenpyramide aus der Tiefe oder der Stufe davor,
// Gruppen zu 8×8. Push Constants wie render::detail::HizPush.
rhi::ShaderDesc hiz_compute() {
    return {rhi::ShaderStage::Compute, detail::hiz_compute, "compute_main"};
}

// Skinning (skinning.slang, R4.6): verformt die Eckpunkte eines Netzes mit einer Palette in einen
// eigenen Bereich, Gruppen zu 64 Eckpunkten. Push Constants wie render::detail::SkinningPush.
rhi::ShaderDesc skinning_compute() {
    return {rhi::ShaderStage::Compute, detail::skinning_compute, "compute_main"};
}

// Bildaufbau (R6.2), alle in Gruppen zu 8×8 außer dem Histogramm (16×16) und dem Mittel (eine
// Gruppe zu 256). Push Constants wie render::detail::TaaPush, BloomPush und ExposurePush.
// TAA (taa.slang): neues Bild und Verlauf zum geglätteten Bild.
rhi::ShaderDesc taa_compute() {
    return {rhi::ShaderStage::Compute, detail::taa_compute, "compute_main"};
}

// Bloom (bloom.slang): eine Stufe kleiner und eine Stufe größer.
rhi::ShaderDesc bloom_downsample() {
    return {rhi::ShaderStage::Compute, detail::bloom_downsample, "downsample_main"};
}

rhi::ShaderDesc bloom_upsample() {
    return {rhi::ShaderStage::Compute, detail::bloom_upsample, "upsample_main"};
}

// Automatische Belichtung (exposure.slang): Histogramm der Helligkeit und Anpassung.
rhi::ShaderDesc exposure_histogram() {
    return {rhi::ShaderStage::Compute, detail::exposure_histogram, "histogram_main"};
}

rhi::ShaderDesc exposure_average() {
    return {rhi::ShaderStage::Compute, detail::exposure_average, "average_main"};
}

// Lichter in Zellen des Sichtstumpfs (clusters.slang, R6.3): ein Thread je Zelle, Gruppen zu 64.
// Push Constants wie render::detail::ClusterPush.
rhi::ShaderDesc cluster_compute() {
    return {rhi::ShaderStage::Compute, detail::cluster_compute, "compute_main"};
}

// Himmel, Tag-Nacht und Nebel (R6.4): Tabellen der Atmosphäre, Himmelsansicht, Luftperspektive
// und Umgebungslicht (atmosphere.slang, Push Constants wie render::detail::SkyPush), der Himmel als
// Vollbild und der Nebel im Froxel-Gitter (fog.slang, render::detail::FogPush).
rhi::ShaderDesc transmittance_compute() {
    return {rhi::ShaderStage::Compute, detail::transmittance_compute, "transmittance_main"};
}

rhi::ShaderDesc multiscatter_compute() {
    return {rhi::ShaderStage::Compute, detail::multiscatter_compute, "multiscatter_main"};
}

rhi::ShaderDesc sky_view_compute() {
    return {rhi::ShaderStage::Compute, detail::sky_view_compute, "sky_view_main"};
}

rhi::ShaderDesc aerial_compute() {
    return {rhi::ShaderStage::Compute, detail::aerial_compute, "aerial_main"};
}

rhi::ShaderDesc sky_sh_compute() {
    return {rhi::ShaderStage::Compute, detail::sky_sh_compute, "sky_sh_main"};
}

rhi::ShaderDesc sky_vertex() {
    return {rhi::ShaderStage::Vertex, detail::sky_vertex, "sky_vertex_main"};
}

rhi::ShaderDesc sky_fragment() {
    return {rhi::ShaderStage::Fragment, detail::sky_fragment, "sky_fragment_main"};
}

rhi::ShaderDesc fog_inject_compute() {
    return {rhi::ShaderStage::Compute, detail::fog_inject_compute, "inject_main"};
}

rhi::ShaderDesc fog_resolve_compute() {
    return {rhi::ShaderStage::Compute, detail::fog_resolve_compute, "resolve_main"};
}

rhi::ShaderDesc fog_integrate_compute() {
    return {rhi::ShaderStage::Compute, detail::fog_integrate_compute, "integrate_main"};
}

// Gras (R6.5).
rhi::ShaderDesc grass_vertex() {
    return {rhi::ShaderStage::Vertex, detail::grass_vertex, "vertex_main"};
}

rhi::ShaderDesc grass_fragment() {
    return {rhi::ShaderStage::Fragment, detail::grass_fragment, "fragment_main"};
}

// Raytracing und globale Beleuchtung (R6.6, ADR 0061). Varianten der Vorwärts-Pässe mit Ray
// Queries (nur mit der Stufe Raytracing): weiche Schatten der Sonne und Licht der Probes.
rhi::ShaderDesc pbr_rt_fragment() {
    return {rhi::ShaderStage::Fragment, detail::pbr_rt_fragment, "fragment_main"};
}

rhi::ShaderDesc terrain_rt_fragment() {
    return {rhi::ShaderStage::Fragment, detail::terrain_rt_fragment, "fragment_main"};
}

rhi::ShaderDesc grass_rt_fragment() {
    return {rhi::ShaderStage::Fragment, detail::grass_rt_fragment, "fragment_main"};
}

// Instanzen der TLAS (raytracing.slang): ein Thread je Platz, Gruppen zu 64. Push Constants wie
// render::detail::TlasPush.
rhi::ShaderDesc tlas_instances_compute() {
    return {rhi::ShaderStage::Compute, detail::tlas_instances_compute, "tlas_instances_main"};
}

// Probes (probes.slang): Strahlen (ein Thread je Strahl, Gruppen zu 64) und Aktualisieren der
// Texturen (eine Gruppe zu 144 je Probe). Push Constants wie render::detail::ProbePush.
rhi::ShaderDesc probe_trace_compute() {
    return {rhi::ShaderStage::Compute, detail::probe_trace_compute, "trace_main"};
}

rhi::ShaderDesc probe_update_compute() {
    return {rhi::ShaderStage::Compute, detail::probe_update_compute, "update_main"};
}

// Verdeckung (occlusion.slang): im Bildraum, mit Strahlen (occlusion_rt.slang) und Auftragen auf
// das HDR-Bild, Gruppen zu 8×8. Push Constants wie render::detail::OcclusionPush.
rhi::ShaderDesc occlusion_compute() {
    return {rhi::ShaderStage::Compute, detail::occlusion_compute, "ao_main"};
}

rhi::ShaderDesc occlusion_rt_compute() {
    return {rhi::ShaderStage::Compute, detail::occlusion_rt_compute, "ao_main"};
}

rhi::ShaderDesc occlusion_apply_compute() {
    return {rhi::ShaderStage::Compute, detail::occlusion_apply_compute, "apply_main"};
}

// Denoiser (denoise.slang, R6.7): Bewegung je Kachel, Verlauf, Filter im Bild; Gruppen zu 8×8,
// Push Constants wie render::detail::DenoisePush.
rhi::ShaderDesc denoise_motion_compute() {
    return {rhi::ShaderStage::Compute, detail::denoise_motion_compute, "motion_main"};
}

rhi::ShaderDesc denoise_temporal_compute() {
    return {rhi::ShaderStage::Compute, detail::denoise_temporal_compute, "temporal_main"};
}

rhi::ShaderDesc denoise_filter_compute() {
    return {rhi::ShaderStage::Compute, detail::denoise_filter_compute, "filter_main"};
}

// Impostors ferner Pflanzen (impostor.slang, R6.7): sechs Eckpunkte je Pflanze, Push Constants wie
// render::detail::ImpostorPush; impostor_rt.slang mit Ray Queries.
rhi::ShaderDesc impostor_vertex() {
    return {rhi::ShaderStage::Vertex, detail::impostor_vertex, "vertex_main"};
}

rhi::ShaderDesc impostor_fragment() {
    return {rhi::ShaderStage::Fragment, detail::impostor_fragment, "fragment_main"};
}

rhi::ShaderDesc impostor_rt_fragment() {
    return {rhi::ShaderStage::Fragment, detail::impostor_rt_fragment, "fragment_main"};
}

// GPU-Partikel (particles.slang, R6.8): Leeren, Simulation je Emitter, Anfänge der Fächer (ein
// Thread), Sortieren, vier Ecken je Partikel; Push Constants wie render::detail::ParticlePush.
rhi::ShaderDesc particle_clear_compute() {
    return {rhi::ShaderStage::Compute, detail::particle_clear_compute, "clear_main"};
}

rhi::ShaderDesc particle_simulate_compute() {
    return {rhi::ShaderStage::Compute, detail::particle_simulate_compute, "simulate_main"};
}

rhi::ShaderDesc particle_prefix_compute() {
    return {rhi::ShaderStage::Compute, detail::particle_prefix_compute, "prefix_main"};
}

rhi::ShaderDesc particle_scatter_compute() {
    return {rhi::ShaderStage::Compute, detail::particle_scatter_compute, "scatter_main"};
}

rhi::ShaderDesc particle_vertex() {
    return {rhi::ShaderStage::Vertex, detail::particle_vertex, "vertex_main"};
}

rhi::ShaderDesc particle_fragment() {
    return {rhi::ShaderStage::Fragment, detail::particle_fragment, "fragment_main"};
}

// Kameraeffekte (camera.slang, R6.8): Tiefenschärfe und Bewegungsunschärfe, Gruppen zu 8×8,
// Push Constants wie render::detail::CameraPush.
rhi::ShaderDesc dof_compute() {
    return {rhi::ShaderStage::Compute, detail::dof_compute, "dof_main"};
}

rhi::ShaderDesc motion_blur_compute() {
    return {rhi::ShaderStage::Compute, detail::motion_blur_compute, "motion_main"};
}

// Linsenreflexe (flare.slang, R6.8): Geisterbilder und Ring aus einer Stufe des Bloom, Gruppen zu
// 8×8, Push Constants wie render::detail::FlarePush.
rhi::ShaderDesc lens_flare_compute() {
    return {rhi::ShaderStage::Compute, detail::lens_flare_compute, "flare_main"};
}

} // namespace ngine::shaders
