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

# Das Programm: Welt der Szene, Fenster und Läufe mit GPU, Server mit Bots ohne GPU, Spiel als Host.
add_executable(ngine_benchmark main.cpp heap_counter.cpp)
target_sources(ngine_benchmark PRIVATE FILE_SET CXX_MODULES FILES
    scene_world.cppm workload.cppm display.cppm runner.cppm server_run.cppm
    host_run.cppm heap.cppm)
target_link_libraries(ngine_benchmark PRIVATE
    ngine_benchmark_core ngine::animation ngine::asset ngine::audio ngine::core ngine::editor_ui
    ngine::filesystem ngine::input ngine::jobs ngine::math ngine::memory ngine::net ngine::physics ngine::platform
    ngine::profile ngine::reflect ngine::render ngine::replication ngine::rhi ngine::rhi_vulkan ngine::scene
    ngine::script ngine::serialize ngine::terrain ngine::voxel ngine::world ngine::game ngine_app_common)
ngine_set_compiler_options(ngine_benchmark)
# Sanitizer ersetzen operator new selbst, zwei Fassungen lassen sich nicht linken (heap_counter.cpp).
if(NGINE_SANITIZER)
    target_compile_definitions(ngine_benchmark PRIVATE NGINE_COUNT_HEAP=0)
else()
    target_compile_definitions(ngine_benchmark PRIVATE NGINE_COUNT_HEAP=1)
endif()
# Skripte des Hosts; ohne .NET misst er ohne sie.
if(NGINE_WITH_DOTNET)
    ngine_copy_dotnet_assemblies(ngine_benchmark DEPENDS ngine_script_managed)
endif()
# Commit für den Bericht, Stand beim Konfigurieren (in der CI immer frisch).
find_package(Git QUIET)
set(NGINE_BENCHMARK_COMMIT "unknown")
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
    ngine::reflect ngine::render ngine::replication ngine::scene ngine::serialize ngine::voxel ngine::world
    Catch2::Catch2)
ngine_set_compiler_options(ngine_bench)
target_compile_definitions(ngine_bench PRIVATE NGINE_BENCHMARK_COMMIT="${NGINE_BENCHMARK_COMMIT}")

# Paket (R7.2): beide Programme, Assets samt Cache (vorher ngine_cook ausführen), Lizenzen der
# Fremdbibliotheken und README.txt in einem Ordner, der ohne Entwicklungsumgebung läuft:
#   cmake --install <build> --component benchmark --prefix <ordner> [--strip]
set(package COMPONENT benchmark)
if(WIN32)
    # DLLs aus vcpkg liegen nach dem Bauen neben den Programmen; Windows und Treiber bringt der
    # Rechner mit. Die Laufzeit von MSVC kommt aus dem Visual Studio, das baut.
    install(TARGETS ngine_benchmark ngine_bench
        RUNTIME_DEPENDENCIES
            DIRECTORIES "$<TARGET_FILE_DIR:ngine_benchmark>"
            PRE_EXCLUDE_REGEXES "^api-ms-" "^ext-ms-"
                "^[Mm][Ss][Vv][Cc][Pp]" "^[Vv][Cc][Rr][Uu][Nn][Tt][Ii][Mm][Ee]" "^[Cc][Oo][Nn][Cc][Rr][Tt]"
            POST_EXCLUDE_REGEXES "[/\\\\][Ss][Yy][Ss][Tt][Ee][Mm]32[/\\\\]"
        RUNTIME DESTINATION . ${package})
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION .)
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_COMPONENT benchmark)
    include(InstallRequiredSystemLibraries)
    # Misst den Ist-Stand auf dem Referenz-PC (docs/modules/apps.md).
    install(FILES "${PROJECT_SOURCE_DIR}/tools/benchmark/measure_reference.ps1" DESTINATION . ${package})
else()
    # vcpkg linkt unter Linux statisch; der Rest gehört zum System (ab Ubuntu 24.04).
    install(TARGETS ngine_benchmark ngine_bench RUNTIME DESTINATION . ${package})
endif()
if(NGINE_WITH_DOTNET)
    install(DIRECTORY "${NGINE_DOTNET_DIR}/" DESTINATION dotnet ${package})
endif()
install(FILES README.txt DESTINATION . ${package})
install(DIRECTORY "${PROJECT_SOURCE_DIR}/assets" DESTINATION . ${package})
file(GLOB licenses "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/*/copyright")
foreach(license IN LISTS licenses)
    cmake_path(GET license PARENT_PATH port)
    cmake_path(GET port FILENAME port)
    install(FILES "${license}" DESTINATION licenses RENAME "${port}.txt" ${package})
endforeach()
