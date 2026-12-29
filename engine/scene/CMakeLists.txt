add_library(ngine_scene)
add_library(ngine::scene ALIAS ngine_scene)

target_sources(ngine_scene
    PUBLIC
        FILE_SET CXX_MODULES
        FILES
            scene.cppm
            components.cppm
            sky.cppm
            prefab.cppm
            file.cppm
    PRIVATE
        components.cpp
        sky.cpp
        prefab.cpp
        file.cpp)

target_link_libraries(ngine_scene
    PUBLIC ngine::core ngine::math ngine::reflect ngine::serialize ngine::asset ngine::world
    PRIVATE ngine::terrain ngine::filesystem)
ngine_set_compiler_options(ngine_scene)
