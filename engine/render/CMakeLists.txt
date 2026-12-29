add_library(ngine_render)
add_library(ngine::render ALIAS ngine_render)

target_sources(ngine_render
    PUBLIC
        FILE_SET CXX_MODULES
        FILES
            render.cppm
            pool.cppm
            profiler.cppm
            graph.cppm
            lights.cppm
            shadows.cppm
            debug_draw.cppm
            materials.cppm
            geometry.cppm
            meshes.cppm
            culling.cppm
            instances.cppm
            terrain.cppm
            settings.cppm
            post.cppm
            clusters.cppm
            local_shadows.cppm
            sky.cppm
            vegetation.cppm
            raytracing.cppm
            impostors.cppm
            effects.cppm
            renderer.cppm
            renderer_detail.cppm
    PRIVATE
        pool.cpp
        profiler.cpp
        graph.cpp
        stores.cpp
        geometry.cpp
        culling.cpp
        instances.cpp
        driven.cpp
        terrain.cpp
        lights.cpp
        shadows.cpp
        debug_draw.cpp
        renderer.cpp
        skinning.cpp
        pipelines.cpp
        passes.cpp
        terrain_pass.cpp
        textures.cpp
        camera.cpp
        settings.cpp
        post.cpp
        post_pass.cpp
        clusters.cpp
        local_shadows.cpp
        lights_pass.cpp
        sky.cpp
        sky_pass.cpp
        models.cpp
        vegetation.cpp
        vegetation_pass.cpp
        raytracing.cpp
        raytracing_pass.cpp
        occlusion_pass.cpp
        impostors.cpp
        impostor_pass.cpp
        effects.cpp
        effects_pass.cpp
        particle_pass.cpp)

# Laufzeit-Schicht: kennt die RHI (nie Vulkan), die Welt für Kamera und MeshRenderer und die
# Ressourcen-Schicht für Modelle.
target_link_libraries(ngine_render
    PUBLIC ngine::core ngine::math ngine::rhi ngine::reflect ngine::world ngine::terrain ngine::scene ngine::asset
           ngine::meshlet ngine::animation
    PRIVATE ngine::profile ngine::jobs ngine::shaders ngine::filesystem ngine::voxel)
ngine_set_compiler_options(ngine_render)
