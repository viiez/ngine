# Editor (R2): eigene Anwendung neben der Sandbox, braucht ein Fenster (SDL3).
add_executable(ngine_editor main.cpp)
target_sources(ngine_editor PRIVATE FILE_SET CXX_MODULES FILES
    assets.cppm input.cppm inspector_panel.cppm menu.cppm overlay.cppm scene_tree.cppm
    viewport_tools.cppm prefab_tools.cppm terrain_tools.cppm
    terrain_materials_panel.cppm scripts_panel.cppm audio_panel.cppm
    animation_panel.cppm listen_play.cppm rendering_panel.cppm)
target_link_libraries(ngine_editor PRIVATE
    ngine::core ngine::edit ngine::filesystem ngine::math ngine::profile ngine::reflect
    ngine::world ngine::terrain ngine::scene ngine::asset ngine::rhi ngine::rhi_vulkan ngine::render ngine::platform
    ngine::editor_ui ngine::shader_compiler ngine::cook ngine::input ngine::script ngine::audio ngine::animation ngine::game ngine_app_common)
ngine_set_compiler_options(ngine_editor)
ngine_check_cpu_at_start(ngine_editor)
ngine_copy_slang_runtime(ngine_editor)
# NGine.Scripting neben den Editor; die Spiel-Skripte baut er selbst (R4.4).
if(NGINE_WITH_DOTNET)
    ngine_copy_dotnet_assemblies(ngine_editor DEPENDS ngine_script_managed)
endif()
