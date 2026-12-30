# Fuzzing-Ziele für libFuzzer (R7.1): Nachrichten aus dem Netz, Serialisierung und Asset-Formate.
# Nur mit NGINE_BUILD_FUZZERS (Preset linux-clang-asan); Aufruf siehe tools/fuzz/run.sh.
add_library(ngine_fuzz_support STATIC)
target_sources(ngine_fuzz_support PUBLIC FILE_SET CXX_MODULES FILES support.cppm)
ngine_set_compiler_options(ngine_fuzz_support)

# Funde früherer Läufe liegen unter regression/<ziel>/ und laufen als Test mit ctest: libFuzzer
# führt Dateien, die es als Argument bekommt, je einmal aus, ohne zu fuzzen.
function(ngine_add_fuzzer target name source)
    add_executable(${target} ${source} sanitizer_options.cpp)
    target_link_libraries(${target} PRIVATE ngine_fuzz_support ${ARGN})
    target_link_options(${target} PRIVATE -fsanitize=fuzzer)
    ngine_set_compiler_options(${target})
    ngine_check_cpu_at_start(${target})
    file(GLOB regression CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/regression/${name}/*")
    if(regression)
        add_test(NAME "Fuzzing finds of ${name} stay fixed" COMMAND ${target} ${regression})
        set_tests_properties("Fuzzing finds of ${name} stay fixed" PROPERTIES LABELS "fuzz")
    endif()
endfunction()

ngine_add_fuzzer(ngine_fuzz_net net net_fuzz.cpp
    ngine::core ngine::math ngine::input ngine::reflect ngine::world ngine::replication)
ngine_add_fuzzer(ngine_fuzz_serialize serialize serialize_fuzz.cpp
    ngine::core ngine::reflect ngine::serialize ngine::world ngine::terrain ngine::scene ngine::voxel)
ngine_add_fuzzer(ngine_fuzz_assets assets assets_fuzz.cpp
    ngine::core ngine::asset ngine::animation ngine::audio ngine::input ngine::render
    ngine::scene ngine::terrain ngine::world)
