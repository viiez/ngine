if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    # GCC und Clang übergeben Jolts DVec3 mit AVX verschieden (ADR 0067); das fiele erst als Absturz
    # auf.
    message(FATAL_ERROR "The port of Jolt (cmake/vcpkg-ports/joltphysics) builds with Clang. "
        "To build NGine with GCC, remove NGINE_TOOLCHAIN from its portfile.cmake and this check.")
endif()

find_package(Jolt CONFIG REQUIRED)
# Jolt gibt Schalter wie -pthread, -mavx2 und -mfpmath=sse an Nutzer weiter. Moduldateien müssen
# mit denselben Schaltern übersetzt sein wie ihre Nutzer, sonst lädt Clang sie nicht. Den
# Befehlssatz setzt das oberste CMakeLists.txt für alle Ziele, Threads bindet die Engine selbst ein.
# Die Definitionen (JPH_DOUBLE_PRECISION) bleiben.
set_property(TARGET Jolt::Jolt PROPERTY INTERFACE_COMPILE_OPTIONS "")

add_library(ngine_physics)
add_library(ngine::physics ALIAS ngine_physics)

target_sources(ngine_physics
    PUBLIC
        FILE_SET CXX_MODULES
        FILES
            physics.cppm
            components.cppm
            physics_world.cppm
    PRIVATE
        FILE_SET internal TYPE CXX_MODULES
        FILES
            jolt.cppm
    PRIVATE
        components.cpp
        jolt_world.cpp
        jolt_characters.cpp
        jolt_terrain.cpp
        jolt_queries.cpp)

# Jolt steckt nur in jolt.cppm und jolt_*.cpp (ADR 0045). Der Port in cmake/vcpkg-ports baut mit doppelter
# Genauigkeit und demselben Befehlssatz wie die Engine (ADR 0067).
target_link_libraries(ngine_physics
    PUBLIC ngine::core ngine::math ngine::reflect ngine::jobs ngine::world ngine::terrain
    PRIVATE ngine::profile Jolt::Jolt)
ngine_set_compiler_options(ngine_physics)
