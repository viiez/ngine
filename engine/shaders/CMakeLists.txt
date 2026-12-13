add_library(ngine_shaders)
add_library(ngine::shaders ALIAS ngine_shaders)

target_sources(ngine_shaders
    PUBLIC
        FILE_SET CXX_MODULES
        FILES
            shaders.cppm)

ngine_compile_shader(ngine_shaders SOURCE triangle.slang ENTRY vertex_main STAGE vertex NAME triangle_vertex)
ngine_compile_shader(ngine_shaders SOURCE triangle.slang ENTRY fragment_main STAGE fragment NAME triangle_fragment)
ngine_compile_shader(ngine_shaders SOURCE voxel.slang ENTRY vertex_main STAGE vertex NAME voxel_vertex)
ngine_compile_shader(ngine_shaders SOURCE voxel.slang ENTRY fragment_main STAGE fragment NAME voxel_fragment)
ngine_compile_shader(ngine_shaders SOURCE fullscreen.slang ENTRY vertex_main STAGE vertex NAME fullscreen_vertex DEPENDS bindless.slang)
ngine_compile_shader(ngine_shaders SOURCE fullscreen.slang ENTRY fragment_main STAGE fragment NAME fullscreen_fragment DEPENDS bindless.slang)
ngine_compile_shader(ngine_shaders SOURCE debug.slang ENTRY vertex_main STAGE vertex NAME debug_vertex DEPENDS bindless.slang scene.slang)
ngine_compile_shader(ngine_shaders SOURCE debug.slang ENTRY fragment_main STAGE fragment NAME debug_fragment DEPENDS bindless.slang scene.slang)
ngine_compile_shader(ngine_shaders SOURCE pbr.slang ENTRY vertex_main STAGE vertex NAME pbr_vertex DEPENDS bindless.slang scene.slang driven.slang wind.slang lighting.slang sky.slang)
ngine_compile_shader(ngine_shaders SOURCE pbr.slang ENTRY mesh_main STAGE mesh NAME pbr_mesh DEPENDS bindless.slang scene.slang driven.slang wind.slang lighting.slang sky.slang)
ngine_compile_shader(ngine_shaders SOURCE pbr.slang ENTRY fragment_main STAGE fragment NAME pbr_fragment DEPENDS bindless.slang scene.slang driven.slang wind.slang lighting.slang sky.slang)
ngine_compile_shader(ngine_shaders SOURCE shadow.slang ENTRY vertex_main STAGE vertex NAME shadow_vertex DEPENDS bindless.slang scene.slang driven.slang wind.slang)
ngine_compile_shader(ngine_shaders SOURCE shadow.slang ENTRY mesh_main STAGE mesh NAME shadow_mesh DEPENDS bindless.slang scene.slang driven.slang wind.slang)
ngine_compile_shader(ngine_shaders SOURCE shadow.slang ENTRY fragment_main STAGE fragment NAME shadow_fragment DEPENDS bindless.slang scene.slang driven.slang wind.slang)
ngine_compile_shader(ngine_shaders SOURCE id.slang ENTRY vertex_main STAGE vertex NAME id_vertex DEPENDS bindless.slang scene.slang driven.slang wind.slang)
ngine_compile_shader(ngine_shaders SOURCE id.slang ENTRY mesh_main STAGE mesh NAME id_mesh DEPENDS bindless.slang scene.slang driven.slang wind.slang)
ngine_compile_shader(ngine_shaders SOURCE id.slang ENTRY fragment_main STAGE fragment NAME id_fragment DEPENDS bindless.slang scene.slang driven.slang wind.slang)
ngine_compile_shader(ngine_shaders SOURCE terrain.slang ENTRY vertex_main STAGE vertex NAME terrain_vertex DEPENDS bindless.slang scene.slang driven.slang wind.slang lighting.slang sky.slang)
ngine_compile_shader(ngine_shaders SOURCE terrain.slang ENTRY mesh_main STAGE mesh NAME terrain_mesh DEPENDS bindless.slang scene.slang driven.slang wind.slang lighting.slang sky.slang)
ngine_compile_shader(ngine_shaders SOURCE terrain.slang ENTRY fragment_main STAGE fragment NAME terrain_fragment DEPENDS bindless.slang scene.slang driven.slang wind.slang lighting.slang sky.slang)
ngine_compile_shader(ngine_shaders SOURCE terrain.slang ENTRY shadow_vertex_main STAGE vertex NAME terrain_shadow_vertex DEPENDS bindless.slang scene.slang driven.slang wind.slang lighting.slang sky.slang)
ngine_compile_shader(ngine_shaders SOURCE terrain.slang ENTRY shadow_mesh_main STAGE mesh NAME terrain_shadow_mesh DEPENDS bindless.slang scene.slang driven.slang wind.slang lighting.slang sky.slang)
ngine_compile_shader(ngine_shaders SOURCE terrain.slang ENTRY id_vertex_main STAGE vertex NAME terrain_id_vertex DEPENDS bindless.slang scene.slang driven.slang wind.slang lighting.slang sky.slang)
ngine_compile_shader(ngine_shaders SOURCE terrain.slang ENTRY id_mesh_main STAGE mesh NAME terrain_id_mesh DEPENDS bindless.slang scene.slang driven.slang wind.slang lighting.slang sky.slang)
ngine_compile_shader(ngine_shaders SOURCE terrain.slang ENTRY id_fragment_main STAGE fragment NAME terrain_id_fragment DEPENDS bindless.slang scene.slang driven.slang wind.slang lighting.slang sky.slang)
# Gras (R6.5): Halme im Vertex-Shader auf den Dreiecken der Chunks in der Nähe.
ngine_compile_shader(ngine_shaders SOURCE grass.slang ENTRY vertex_main STAGE vertex NAME grass_vertex DEPENDS bindless.slang scene.slang driven.slang wind.slang lighting.slang sky.slang)
ngine_compile_shader(ngine_shaders SOURCE grass.slang ENTRY fragment_main STAGE fragment NAME grass_fragment DEPENDS bindless.slang scene.slang driven.slang wind.slang lighting.slang sky.slang)
# GPU-getriebenes Zeichnen (R3.5): Prüfen der Meshlets als Task- und als Compute-Shader, Hi-Z.
ngine_compile_shader(ngine_shaders SOURCE cull.slang ENTRY cull_task STAGE amplification NAME cull_task DEPENDS bindless.slang scene.slang driven.slang wind.slang)
ngine_compile_shader(ngine_shaders SOURCE cull.slang ENTRY cull_compute STAGE compute NAME cull_compute DEPENDS bindless.slang scene.slang driven.slang wind.slang)
# Skinning auf der GPU (R4.6).
ngine_compile_shader(ngine_shaders SOURCE skinning.slang ENTRY compute_main STAGE compute NAME skinning_compute DEPENDS bindless.slang scene.slang)
# Lichter in Zellen des Sichtstumpfs (R6.3).
ngine_compile_shader(ngine_shaders SOURCE clusters.slang ENTRY compute_main STAGE compute NAME cluster_compute DEPENDS bindless.slang scene.slang)
# Himmel, Tag-Nacht und Nebel (R6.4): Tabellen der Atmosphäre, Himmelsansicht, Luftperspektive,
# Umgebungslicht, Himmel als Vollbild, Nebel im Froxel-Gitter.
ngine_compile_shader(ngine_shaders SOURCE atmosphere.slang ENTRY transmittance_main STAGE compute NAME transmittance_compute DEPENDS bindless.slang scene.slang sky.slang)
ngine_compile_shader(ngine_shaders SOURCE atmosphere.slang ENTRY multiscatter_main STAGE compute NAME multiscatter_compute DEPENDS bindless.slang scene.slang sky.slang)
ngine_compile_shader(ngine_shaders SOURCE atmosphere.slang ENTRY sky_view_main STAGE compute NAME sky_view_compute DEPENDS bindless.slang scene.slang sky.slang)
ngine_compile_shader(ngine_shaders SOURCE atmosphere.slang ENTRY aerial_main STAGE compute NAME aerial_compute DEPENDS bindless.slang scene.slang sky.slang)
ngine_compile_shader(ngine_shaders SOURCE atmosphere.slang ENTRY sky_sh_main STAGE compute NAME sky_sh_compute DEPENDS bindless.slang scene.slang sky.slang)
ngine_compile_shader(ngine_shaders SOURCE atmosphere.slang ENTRY sky_vertex_main STAGE vertex NAME sky_vertex DEPENDS bindless.slang scene.slang sky.slang)
ngine_compile_shader(ngine_shaders SOURCE atmosphere.slang ENTRY sky_fragment_main STAGE fragment NAME sky_fragment DEPENDS bindless.slang scene.slang sky.slang)
ngine_compile_shader(ngine_shaders SOURCE fog.slang ENTRY inject_main STAGE compute NAME fog_inject_compute DEPENDS bindless.slang scene.slang sky.slang lighting.slang)
ngine_compile_shader(ngine_shaders SOURCE fog.slang ENTRY resolve_main STAGE compute NAME fog_resolve_compute DEPENDS bindless.slang scene.slang sky.slang lighting.slang)
ngine_compile_shader(ngine_shaders SOURCE fog.slang ENTRY integrate_main STAGE compute NAME fog_integrate_compute DEPENDS bindless.slang scene.slang sky.slang lighting.slang)
ngine_compile_shader(ngine_shaders SOURCE hiz.slang ENTRY compute_main STAGE compute NAME hiz_compute DEPENDS bindless.slang)
ngine_compile_shader(ngine_shaders SOURCE tonemap.slang ENTRY fragment_main STAGE fragment NAME tonemap_fragment DEPENDS bindless.slang)
ngine_compile_shader(ngine_shaders SOURCE taa.slang ENTRY compute_main STAGE compute NAME taa_compute DEPENDS bindless.slang scene.slang)
ngine_compile_shader(ngine_shaders SOURCE bloom.slang ENTRY downsample_main STAGE compute NAME bloom_downsample DEPENDS bindless.slang)
ngine_compile_shader(ngine_shaders SOURCE bloom.slang ENTRY upsample_main STAGE compute NAME bloom_upsample DEPENDS bindless.slang)
ngine_compile_shader(ngine_shaders SOURCE exposure.slang ENTRY histogram_main STAGE compute NAME exposure_histogram DEPENDS bindless.slang)
ngine_compile_shader(ngine_shaders SOURCE exposure.slang ENTRY average_main STAGE compute NAME exposure_average DEPENDS bindless.slang)
ngine_compile_shader(ngine_shaders SOURCE ui.slang ENTRY vertex_main STAGE vertex NAME ui_vertex DEPENDS bindless.slang)
ngine_compile_shader(ngine_shaders SOURCE ui.slang ENTRY fragment_main STAGE fragment NAME ui_fragment DEPENDS bindless.slang)
ngine_compile_shader(ngine_shaders SOURCE gradient.slang ENTRY compute_main STAGE compute NAME gradient_compute DEPENDS bindless.slang)

target_link_libraries(ngine_shaders PUBLIC ngine::core ngine::rhi)
ngine_set_compiler_options(ngine_shaders)
