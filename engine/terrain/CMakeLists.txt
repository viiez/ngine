add_library(ngine_terrain)
add_library(ngine::terrain ALIAS ngine_terrain)

target_sources(ngine_terrain
    PUBLIC
        FILE_SET CXX_MODULES
        FILES
            terrain.cppm
            component.cppm
            materials.cppm
            vegetation.cppm
    PRIVATE
        component.cpp
        materials.cpp
        vegetation.cpp)

target_link_libraries(ngine_terrain
    PUBLIC ngine::core ngine::math ngine::reflect ngine::jobs ngine::voxel ngine::world
    PRIVATE ngine::filesystem ngine::serialize ngine::profile)
ngine_set_compiler_options(ngine_terrain)
