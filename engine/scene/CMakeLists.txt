add_library(ngine_scene)
add_library(ngine::scene ALIAS ngine_scene)

target_sources(ngine_scene
    PUBLIC
        FILE_SET CXX_MODULES
        FILES
            scene.cppm
            prefab.cppm
            file.cppm
    PRIVATE
        prefab.cpp
        file.cpp)

target_link_libraries(ngine_scene
    PUBLIC ngine::core ngine::reflect ngine::serialize ngine::world
    PRIVATE ngine::math ngine::filesystem)
ngine_set_compiler_options(ngine_scene)
