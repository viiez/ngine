cmake_minimum_required(VERSION 3.28)

project(NGine
    VERSION 0.1.0
    DESCRIPTION "Eine moderne 3D-Engine mit Vulkan und Voxel-Terrain"
    LANGUAGES CXX)

if(NOT CMAKE_GENERATOR MATCHES "Ninja|Visual Studio")
    message(FATAL_ERROR "NGine nutzt C++-Module und braucht Ninja oder Visual Studio als Generator.")
endif()

# Mindestversionen der Compiler (ADR 0017). Ältere scheitern an C++-Modulen oder std::expected;
# besser hier mit klarer Meldung als später mit unverständlichen Fehlern.
if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 20)
    message(FATAL_ERROR "NGine braucht Clang 20 oder neuer (gefunden: ${CMAKE_CXX_COMPILER_VERSION}). "
        "Unter Ubuntu 24.04: sudo apt install clang-20 clang-tools-20")
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 14)
    message(FATAL_ERROR "NGine braucht GCC 14 oder neuer (gefunden: ${CMAKE_CXX_COMPILER_VERSION}).")
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(NGINE_BUILD_TESTS "Tests bauen" ON)
option(NGINE_BUILD_SANDBOX "Sandbox-Anwendung bauen" ON)
# Der Editor braucht ein Fenster und wird ohne NGINE_WITH_WINDOW nicht gebaut.
option(NGINE_BUILD_EDITOR "Editor bauen" ON)
option(NGINE_WARNINGS_AS_ERRORS "Warnungen als Fehler behandeln" OFF)
# Ohne Fenster entsteht ein Build ohne SDL3, z. B. für Server oder reine Tests.
option(NGINE_WITH_WINDOW "Fenster-Unterstützung (SDL3) bauen" ON)
# Profiling mit Tracy (ADR 0016). Der Client lauscht nur, bis sich der Profiler verbindet.
option(NGINE_WITH_TRACY "Profiling mit Tracy" ON)
# C#-Scripting (ADR 0006): Der C++-Teil baut immer, die Assemblies nur mit dem .NET-SDK.
option(NGINE_WITH_DOTNET "C#-Scripting mit dem .NET-SDK bauen" ON)
# Audio über miniaudio (ADR 0049). Ohne baut ngine.audio nur das Null-Gerät, z. B. für Server.
option(NGINE_WITH_AUDIO "Audio-Gerät und Dekodieren (miniaudio) bauen" ON)
# Sanitizer für alle Ziele (Clang und GCC), z. B. "thread" oder "address,undefined".
set(NGINE_SANITIZER "" CACHE STRING "Sanitizer für alle Ziele (leer: keiner)")

if(NGINE_SANITIZER)
    if(MSVC)
        message(FATAL_ERROR "NGINE_SANITIZER wird nur mit Clang und GCC unterstützt.")
    endif()
    # -O1 empfehlen ThreadSanitizer und AddressSanitizer für brauchbare Laufzeit; mit
    # -fno-omit-frame-pointer bleiben die Stacks lesbar (R7.1: Tests unter TSan sonst 15 min).
    add_compile_options(-fsanitize=${NGINE_SANITIZER} -fno-omit-frame-pointer -O1)
    add_link_options(-fsanitize=${NGINE_SANITIZER})
    # UndefinedBehaviorSanitizer meldet sonst nur und läuft weiter; ein Fund soll den Test brechen.
    if(NGINE_SANITIZER MATCHES "undefined")
        add_compile_options(-fno-sanitize-recover=all)
        add_link_options(-fno-sanitize-recover=all)
    endif()
endif()

# Fuzzing-Ziele für libFuzzer (R7.1, tests/fuzz): Der Engine-Code bekommt die Instrumentierung für
# die Abdeckung, die Ziele zusätzlich den Treiber von libFuzzer.
option(NGINE_BUILD_FUZZERS "Fuzzing-Ziele für libFuzzer bauen (nur Clang)" OFF)
if(NGINE_BUILD_FUZZERS)
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        message(FATAL_ERROR "NGINE_BUILD_FUZZERS braucht Clang (libFuzzer).")
    endif()
    add_compile_options(-fsanitize=fuzzer-no-link)
endif()

# Abdeckung mit llvm-cov (R7.1, nachts in der CI): Profil beim Ausführen, Zuordnung zu Zeilen beim
# Übersetzen. Auswertung mit tools/analyse/abdeckung.py.
option(NGINE_COVERAGE "Abdeckung mit llvm-cov messen (nur Clang)" OFF)
if(NGINE_COVERAGE)
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        message(FATAL_ERROR "NGINE_COVERAGE braucht Clang (llvm-cov).")
    endif()
    add_compile_options(-fprofile-instr-generate -fcoverage-mapping)
    add_link_options(-fprofile-instr-generate)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(NgineCompilerOptions)
include(NgineShaders)
include(NgineDotnet)

add_subdirectory(engine)

# apps/common auch für die Tests: tests/app prüft die Spielwelt ohne GPU, auch unter den Sanitizern
# (bis R7.1 fehlten diese Tests dort, weil die Presets ohne Sandbox bauen).
if(NGINE_BUILD_SANDBOX OR NGINE_BUILD_TESTS OR (NGINE_BUILD_EDITOR AND NGINE_WITH_WINDOW))
    add_subdirectory(apps/common)
    # Werkzeug zum Kochen des Asset-Ordners (R2.5).
    add_subdirectory(apps/cook)
    # Benchmark (R7.2); seine Bibliothek prüfen die Tests.
    add_subdirectory(apps/benchmark)
endif()

if(NGINE_BUILD_SANDBOX)
    add_subdirectory(apps/sandbox)
endif()

if(NGINE_BUILD_EDITOR AND NGINE_WITH_WINDOW)
    add_subdirectory(apps/editor)
endif()

if(NGINE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
