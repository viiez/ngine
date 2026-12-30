cmake_minimum_required(VERSION 3.28)

project(NGine
    VERSION 0.1.0
    DESCRIPTION "A modern 3D engine with Vulkan and voxel terrain"
    LANGUAGES CXX)

if(NOT CMAKE_GENERATOR MATCHES "Ninja|Visual Studio")
    message(FATAL_ERROR "NGine uses C++ modules and needs Ninja or Visual Studio as the generator.")
endif()

# Mindestversionen der Compiler (ADR 0017). Ältere scheitern an C++-Modulen oder std::expected;
# besser hier mit klarer Meldung als später mit unverständlichen Fehlern.
if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 20)
    message(FATAL_ERROR "NGine needs Clang 20 or newer (found: ${CMAKE_CXX_COMPILER_VERSION}). "
        "On Ubuntu 24.04: sudo apt install clang-20 clang-tools-20")
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 14)
    message(FATAL_ERROR "NGine needs GCC 14 or newer (found: ${CMAKE_CXX_COMPILER_VERSION}).")
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(NGINE_BUILD_TESTS "Build the tests" ON)
option(NGINE_BUILD_SANDBOX "Build the sandbox application" ON)
# Der Editor braucht ein Fenster und wird ohne NGINE_WITH_WINDOW nicht gebaut.
option(NGINE_BUILD_EDITOR "Build the editor" ON)
option(NGINE_WARNINGS_AS_ERRORS "Treat warnings as errors" OFF)
# Ohne Fenster entsteht ein Build ohne SDL3, z. B. für Server oder reine Tests.
option(NGINE_WITH_WINDOW "Build window support (SDL3)" ON)
# Profiling mit Tracy (ADR 0016). Der Client lauscht nur, bis sich der Profiler verbindet.
option(NGINE_WITH_TRACY "Profiling with Tracy" ON)
# C#-Scripting (ADR 0006): Der C++-Teil baut immer, die Assemblies nur mit dem .NET-SDK.
option(NGINE_WITH_DOTNET "Build C# scripting with the .NET SDK" ON)
# Audio über miniaudio (ADR 0049). Ohne baut ngine.audio nur das Null-Gerät, z. B. für Server.
option(NGINE_WITH_AUDIO "Build the audio device and decoding (miniaudio)" ON)
# Sanitizer für alle Ziele (Clang und GCC), z. B. "thread" oder "address,undefined".
set(NGINE_SANITIZER "" CACHE STRING "Sanitizers for all targets (empty: none)")

if(NGINE_SANITIZER)
    if(MSVC)
        message(FATAL_ERROR "NGINE_SANITIZER is only supported with Clang and GCC.")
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
option(NGINE_BUILD_FUZZERS "Build the fuzzing targets for libFuzzer (Clang only)" OFF)
if(NGINE_BUILD_FUZZERS)
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        message(FATAL_ERROR "NGINE_BUILD_FUZZERS needs Clang (libFuzzer).")
    endif()
    add_compile_options(-fsanitize=fuzzer-no-link)
endif()

# Abdeckung mit llvm-cov (R7.1, nachts in der CI): Profil beim Ausführen, Zuordnung zu Zeilen beim
# Übersetzen. Auswertung mit tools/analysis/coverage.py.
option(NGINE_COVERAGE "Measure coverage with llvm-cov (Clang only)" OFF)
if(NGINE_COVERAGE)
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        message(FATAL_ERROR "NGINE_COVERAGE needs Clang (llvm-cov).")
    endif()
    add_compile_options(-fprofile-instr-generate -fcoverage-mapping)
    add_link_options(-fprofile-instr-generate)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(NgineCompilerOptions)
include(NgineShaders)
include(NgineDotnet)

# Die Prüfung der CPU läuft auf jedem x86-64-Rechner und kommt deshalb vor den Schaltern darunter.
add_subdirectory(engine/cpu_check)

# Befehlssatz aller eigenen Ziele: x86-64-v3 mit AVX2, FMA und BMI2 (ADR 0067). Hier und nicht je
# Ziel, weil Moduldateien und ihre Nutzer gleich übersetzt sein müssen. Clang meldet Moduldateien mit
# anderem -march nicht, mit anderem -mavx2 schon; deshalb steht es zusätzlich da.
#
# Clang und GCC ziehen a * b + c sonst zu FMA zusammen und ändern damit Ergebnisse, auch die der
# bitgleichen Funktionen aus ADR 0039. Wer FMA will, schreibt es hin. MSVC zieht unter /fp:precise
# ab Visual Studio 2022 nichts zusammen, ältere schon.
if(MSVC)
    if(MSVC_VERSION LESS 1930)
        message(FATAL_ERROR "NGine needs Visual Studio 2022 or newer (found: MSVC ${MSVC_VERSION}).")
    endif()
    add_compile_options(/arch:AVX2)
else()
    add_compile_options(-march=x86-64-v3 -mavx2 -ffp-contract=off)
endif()

add_subdirectory(engine)

# Immer dabei: gemeinsamer Code der Anwendungen (tests/app prüft die Spielwelt ohne GPU, auch unter
# den Sanitizern), das Werkzeug zum Kochen des Asset-Ordners (R2.5) und der Benchmark (R7.2), dessen
# Bibliothek die Tests prüfen. Sein Paket baut ohne Tests, Sandbox und Editor.
add_subdirectory(apps/common)
add_subdirectory(apps/cook)
add_subdirectory(apps/benchmark)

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
