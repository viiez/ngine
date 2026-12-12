find_package(flecs CONFIG REQUIRED)

add_library(ngine_world)
add_library(ngine::world ALIAS ngine_world)

target_sources(ngine_world
    PUBLIC
        FILE_SET CXX_MODULES
        FILES
            world.cppm
            ecs.cppm
            components.cppm
            transform.cppm
            commands.cppm
            schedule.cppm
            simulation.cppm
            prefab.cppm
            scene.cppm
            terrain.cppm
            terrain_materials.cppm
            vegetation.cppm
    PRIVATE
        world.cpp
        schedule.cpp
        commands.cpp
        simulation.cpp
        scene.cpp
        prefab.cpp
        transform.cpp
        terrain.cpp
        terrain_materials.cpp
        vegetation.cpp)

# flecs steckt nur in world.cpp (ADR 0009). Alle anderen sehen World, Entity und Query.
target_link_libraries(ngine_world
    PUBLIC ngine::core ngine::math ngine::reflect ngine::jobs ngine::serialize ngine::voxel
    PRIVATE ngine::filesystem ngine::profile ngine::memory
            $<IF:$<TARGET_EXISTS:flecs::flecs>,flecs::flecs,flecs::flecs_static>)
ngine_set_compiler_options(ngine_world)
