find_package(Catch2 3 REQUIRED)
# GLM nur als Vergleich für die eigene Mathematik (ADR 0025).
find_package(glm CONFIG REQUIRED)

add_executable(ngine_tests
    core/hash_tests.cpp
    core/log_tests.cpp
    core/events_tests.cpp
    core/thread_rules_tests.cpp
    core/types_tests.cpp
    filesystem/filesystem_tests.cpp
    input/input_tests.cpp
    jobs/background_tests.cpp
    jobs/deque_tests.cpp
    jobs/job_system_tests.cpp
    jobs/task_graph_tests.cpp
    math/math_tests.cpp
    math/math_oracle_tests.cpp
    memory/allocator_tests.cpp
    memory/usage_tests.cpp
    profile/profile_tests.cpp
    profile/frames_tests.cpp
    profile/sections_tests.cpp
    reflect/reflect_tests.cpp
    serialize/json_tests.cpp
    serialize/reflected_tests.cpp
    rhi/vulkan_requirements_tests.cpp
    rhi/vulkan_triangle_tests.cpp
    rhi/vulkan_resources_tests.cpp
    rhi/vulkan_raytracing_tests.cpp
    render/render_graph_tests.cpp
    render/render_gpu_tests.cpp
    render/renderer_tests.cpp
    render/skinning_tests.cpp
    render/lighting_tests.cpp
    render/geometry_tests.cpp
    render/culling_tests.cpp
    render/instances_tests.cpp
    render/settings_tests.cpp
    render/post_tests.cpp
    render/post_gpu_tests.cpp
    render/clusters_tests.cpp
    render/sky_tests.cpp
    render/sky_gpu_tests.cpp
    render/vegetation_tests.cpp
    render/vegetation_gpu_tests.cpp
    render/raytracing_tests.cpp
    render/raytracing_gpu_tests.cpp
    render/upscale_tests.cpp
    render/impostors_tests.cpp
    render/effects_tests.cpp
    render/effects_gpu_tests.cpp
    render/calm_gpu_tests.cpp
    editor_ui/editor_ui_tests.cpp
    editor_ui/editor_ui_gpu_tests.cpp
    asset/gltf_tests.cpp
    asset/resources_tests.cpp
    asset/cooked_tests.cpp
    cook/cook_tests.cpp
    meshlet/meshlet_tests.cpp
    world/world_tests.cpp
    world/schedule_tests.cpp
    world/commands_tests.cpp
    world/simulation_tests.cpp
    scene/file_tests.cpp
    world/transform_tests.cpp
    scene/prefab_tests.cpp
    scene/sky_tests.cpp
    terrain/component_tests.cpp
    terrain/vegetation_tests.cpp
    physics/physics_tests.cpp
    audio/audio_tests.cpp
    animation/animation_tests.cpp
    platform/process_tests.cpp
    platform/system_tests.cpp
    edit/edit_tests.cpp
    edit/gizmo_play_tests.cpp
    edit/prefab_edit_tests.cpp
    edit/terrain_edit_tests.cpp
    voxel/voxel_tests.cpp
    voxel/chunk_tests.cpp
    voxel/generator_tests.cpp
    voxel/lod_tests.cpp
    voxel/delta_tests.cpp
    voxel/vegetation_tests.cpp
    script/script_tests.cpp
    game/listen_server_tests.cpp
    game/prediction_tests.cpp
    game/terrain_net_tests.cpp
    game/time_of_day_net_tests.cpp
    game/world_tests.cpp
    net/transport_tests.cpp
    replication/replication_tests.cpp
    replication/terrain_tests.cpp
    shader_compiler/shader_compiler_tests.cpp)
target_link_libraries(ngine_tests PRIVATE
    ngine::core ngine::filesystem ngine::math ngine::memory ngine::jobs ngine::profile ngine::reflect
    ngine::serialize ngine::world ngine::terrain ngine::scene ngine::asset ngine::meshlet ngine::voxel ngine::script ngine::game ngine::net ngine::replication ngine::rhi ngine::rhi_vulkan ngine::render ngine::shaders ngine::editor_ui ngine::edit ngine::shader_compiler ngine::cook ngine::input ngine::platform ngine::physics ngine::audio ngine::animation
    Catch2::Catch2WithMain glm::glm-header-only)
ngine_set_compiler_options(ngine_tests)
# Gemeinsamer Code der Anwendungen; nur wenn apps/common gebaut wird.
if(TARGET ngine_app_common)
    target_sources(ngine_tests PRIVATE app/bots_tests.cpp app/command_line_tests.cpp
        app/playground_tests.cpp)
    target_link_libraries(ngine_tests PRIVATE ngine_app_common)
    set_source_files_properties(app/playground_tests.cpp PROPERTIES
        COMPILE_DEFINITIONS "NGINE_ASSET_SOURCE_DIR=\"${PROJECT_SOURCE_DIR}/assets\"")
endif()
# Bibliothek des Benchmarks (R7.2): Regeln, Bericht, Vergleich, Szenen, Vorgaben, Flug und Läufe.
if(TARGET ngine_benchmark_core)
    target_sources(ngine_tests PRIVATE benchmark/rules_tests.cpp benchmark/report_tests.cpp
        benchmark/compare_tests.cpp benchmark/path_tests.cpp benchmark/scene_tests.cpp
        benchmark/presets_tests.cpp benchmark/schedule_tests.cpp benchmark/record_tests.cpp
        benchmark/scene_data_tests.cpp benchmark/stress_tests.cpp benchmark/server_tests.cpp
        benchmark/micro_tests.cpp)
    target_link_libraries(ngine_tests PRIVATE ngine_benchmark_core)
    # Vorgaben und Szenen, wie sie mit der Engine kommen.
    set_source_files_properties(benchmark/presets_tests.cpp benchmark/scene_tests.cpp
        benchmark/scene_data_tests.cpp benchmark/stress_tests.cpp benchmark/server_tests.cpp
        PROPERTIES
        COMPILE_DEFINITIONS "NGINE_BENCHMARK_ASSETS=\"${PROJECT_SOURCE_DIR}/assets/benchmark\"")
endif()
# Quellen der Renderer-Shader für den Test des Hot Reload (R2.4), dazu die beim Bauen übersetzten.
set_source_files_properties(shader_compiler/shader_compiler_tests.cpp PROPERTIES
    COMPILE_DEFINITIONS "NGINE_SHADER_SOURCE_DIR=\"${PROJECT_SOURCE_DIR}/engine/shaders\";NGINE_SHADER_SPIRV_DIR=\"${PROJECT_BINARY_DIR}/engine/shaders\"")
ngine_copy_slang_runtime(ngine_tests)
# Beispiel-Assets für den Test des Ladens über Asset-IDs.
set_source_files_properties(render/renderer_tests.cpp cook/cook_tests.cpp input/input_tests.cpp
    terrain/component_tests.cpp terrain/vegetation_tests.cpp script/script_tests.cpp PROPERTIES
    COMPILE_DEFINITIONS "NGINE_ASSET_SOURCE_DIR=\"${PROJECT_SOURCE_DIR}/assets\"")
set_source_files_properties(platform/process_tests.cpp PROPERTIES
    COMPILE_DEFINITIONS "NGINE_CMAKE_COMMAND=\"${CMAKE_COMMAND}\";NGINE_TEST_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}\"")
set_source_files_properties(math/math_oracle_tests.cpp PROPERTIES
    COMPILE_DEFINITIONS "GLM_FORCE_DEPTH_ZERO_TO_ONE;GLM_FORCE_CTOR_INIT")

# Skripte für die Tests von ngine.script; ohne .NET-SDK werden diese Tests übersprungen.
if(NGINE_WITH_DOTNET)
    ngine_add_dotnet_project(ngine_test_scripts
        PROJECT "${CMAKE_CURRENT_SOURCE_DIR}/script/scripts/Tests.Scripts.csproj"
        SOURCES script/scripts/TestScripts.cs
        DEPENDS ngine_script_managed)
    ngine_copy_dotnet_assemblies(ngine_tests DEPENDS ngine_test_scripts)
    target_compile_definitions(ngine_tests PRIVATE NGINE_WITH_DOTNET=1)
endif()

include(Catch)
# Tags als Labels: `ctest -LE gpu` lässt z. B. die GPU-Tests weg (Sanitizer, R7.1).
catch_discover_tests(ngine_tests ADD_TAGS_AS_LABELS)

if(NGINE_BUILD_FUZZERS)
    add_subdirectory(fuzz)
endif()
