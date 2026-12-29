# Gemeinsamer Code der Anwendungen über dem Spielrahmen (ngine.game): Inhalt der Sandbox, Szene mit
# Renderer, Bots, Belegung der Eingaben und Kommandozeile.
add_library(ngine_app_common)
target_sources(ngine_app_common
    PUBLIC FILE_SET CXX_MODULES FILES
        bots.cppm collider_debug.cppm command_line.cppm input_bindings.cppm model_scene.cppm
        model_scene_camera.cppm model_scene_content.cppm paths.cppm playground.cppm scripting.cppm
    PRIVATE playground.cpp)
target_link_libraries(ngine_app_common PUBLIC
    ngine::core ngine::math ngine::profile ngine::reflect ngine::world ngine::terrain ngine::scene ngine::asset ngine::rhi
    ngine::render ngine::filesystem ngine::jobs ngine::input ngine::platform ngine::physics ngine::voxel ngine::script ngine::audio
    ngine::animation ngine::replication ngine::game)
ngine_set_compiler_options(ngine_app_common)
