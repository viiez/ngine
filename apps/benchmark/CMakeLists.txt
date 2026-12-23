# Benchmark der Engine (R7.2). ngine_benchmark_core (Regeln, Bericht, Vergleich, Szenen, Vorgaben,
# Kameraflug, Ablauf und Messung der Läufe) braucht weder GPU noch Fenster und wird in
# tests/benchmark geprüft; ngine_benchmark ist das eigenständige Programm.
add_library(ngine_benchmark_core)
target_sources(ngine_benchmark_core
    PUBLIC FILE_SET CXX_MODULES FILES
        rules.cppm report.cppm compare.cppm path.cppm scene.cppm presets.cppm schedule.cppm
        record.cppm stress.cppm server.cppm micro.cppm
    PRIVATE path.cpp)
target_link_libraries(ngine_benchmark_core PUBLIC
    ngine::core ngine::filesystem ngine::math ngine::platform ngine::profile ngine::serialize)
ngine_set_compiler_options(ngine_benchmark_core)
# Der Kameraflug rechnet wie der Generator ohne FMA (ADR 0039), damit die Prüfsumme der Kamera auf
# jedem Rechner gleich ist; nur die Implementierung, aus demselben Grund wie in engine/voxel.
if(NOT MSVC)
    set_source_files_properties(path.cpp PROPERTIES COMPILE_OPTIONS -ffp-contract=off)
endif()

# Das Programm: Welt der Szene, Fenster und Läufe mit GPU, Server mit Bots ohne GPU.
add_executable(ngine_benchmark main.cpp)
target_sources(ngine_benchmark PRIVATE FILE_SET CXX_MODULES FILES
    scene_world.cppm workload.cppm display.cppm runner.cppm server_run.cppm)
target_link_libraries(ngine_benchmark PRIVATE
    ngine_benchmark_core ngine::animation ngine::asset ngine::core ngine::editor_ui
    ngine::filesystem ngine::jobs ngine::math ngine::net ngine::physics ngine::platform ngine::profile
    ngine::reflect ngine::render ngine::replication ngine::rhi ngine::rhi_vulkan ngine::serialize
    ngine::voxel ngine::world ngine_app_common)
ngine_set_compiler_options(ngine_benchmark)
# Commit für den Bericht, Stand beim Konfigurieren (in der CI immer frisch).
find_package(Git QUIET)
set(NGINE_BENCHMARK_COMMIT "unbekannt")
if(GIT_FOUND)
    execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --short=12 HEAD
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" OUTPUT_VARIABLE commit
        OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE commit_result)
    if(commit_result EQUAL 0 AND commit)
        set(NGINE_BENCHMARK_COMMIT "${commit}")
    endif()
endif()
target_compile_definitions(ngine_benchmark PRIVATE NGINE_BENCHMARK_COMMIT="${NGINE_BENCHMARK_COMMIT}")

# Mikrobenchmarks der CPU-Systeme mit Catch2, ein eigenes Programm und kein Teil von ctest.
find_package(Catch2 3 REQUIRED)
add_executable(ngine_bench
    micro/main.cpp micro/jobs_bench.cpp micro/render_bench.cpp micro/replication_bench.cpp
    micro/serialize_bench.cpp micro/voxel_bench.cpp micro/world_bench.cpp)
target_link_libraries(ngine_bench PRIVATE
    ngine_benchmark_core ngine::core ngine::filesystem ngine::jobs ngine::math ngine::platform
    ngine::reflect ngine::render ngine::replication ngine::serialize ngine::voxel ngine::world
    Catch2::Catch2)
ngine_set_compiler_options(ngine_bench)
target_compile_definitions(ngine_bench PRIVATE NGINE_BENCHMARK_COMMIT="${NGINE_BENCHMARK_COMMIT}")
