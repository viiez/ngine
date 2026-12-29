add_library(ngine_game)
add_library(ngine::game ALIAS ngine_game)

target_sources(ngine_game
    PUBLIC
        FILE_SET CXX_MODULES
        FILES
            game.cppm
            client_session.cppm
            dust.cppm
            listen_server.cppm
            model_shapes.cppm
            net_client.cppm
            player.cppm
            players.cppm
            prediction.cppm
            prefabs.cppm
            server_session.cppm
            terrain_materials.cppm
            tick_clock.cppm
            vegetation.cppm
            world.cppm
    PRIVATE
        client_session.cpp
        dust.cpp
        listen_server.cpp
        model_shapes.cpp
        net_client.cpp
        player.cpp
        players.cpp
        prediction.cpp
        prefabs.cpp
        server_session.cpp
        terrain_materials.cpp
        tick_clock.cpp
        vegetation.cpp
        world.cpp)

# Ohne Renderer, RHI und Fenster: Der dedizierte Server braucht nur das hier.
target_link_libraries(ngine_game
    PUBLIC ngine::core ngine::math ngine::reflect ngine::jobs ngine::filesystem ngine::input ngine::asset
        ngine::voxel ngine::world ngine::terrain ngine::scene ngine::physics ngine::audio ngine::animation
        ngine::net ngine::replication ngine::script
    PRIVATE ngine::profile)
ngine_set_compiler_options(ngine_game)
