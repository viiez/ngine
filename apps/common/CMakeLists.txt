# Gemeinsamer Code der Anwendungen (Sandbox und Editor), z. B. die Standardszene.
add_library(ngine_app_common)
target_sources(ngine_app_common PUBLIC FILE_SET CXX_MODULES FILES
    game_world.cppm model_scene.cppm model_scene_camera.cppm model_scene_content.cppm prefabs.cppm paths.cppm input_bindings.cppm model_shapes.cppm
    collider_debug.cppm playground.cppm player.cppm dust.cppm prediction.cppm scripting.cppm terrain_materials.cppm vegetation_library.cppm net_client.cppm command_line.cppm
    bots.cppm game_server.cppm
    game_server_shared.cppm game_server_players.cppm game_server_session.cppm game_server_listen.cppm)
target_sources(ngine_app_common PRIVATE playground.cpp)
target_link_libraries(ngine_app_common PUBLIC
    ngine::core ngine::math ngine::profile ngine::reflect ngine::world ngine::terrain ngine::scene ngine::asset ngine::rhi
    ngine::render ngine::filesystem ngine::jobs ngine::input ngine::platform ngine::physics ngine::voxel ngine::script ngine::audio
    ngine::animation ngine::net ngine::replication)
ngine_set_compiler_options(ngine_app_common)
