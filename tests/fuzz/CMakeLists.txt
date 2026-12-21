# Fuzzing-Ziele für libFuzzer (R7.1): Nachrichten aus dem Netz, Serialisierung und Asset-Formate.
# Nur mit NGINE_BUILD_FUZZERS (Preset linux-clang-asan); Aufruf siehe tools/fuzz/laufen.sh.
add_library(ngine_fuzz_support STATIC)
target_sources(ngine_fuzz_support PUBLIC FILE_SET CXX_MODULES FILES support.cppm)
ngine_set_compiler_options(ngine_fuzz_support)

function(ngine_add_fuzzer name source)
    add_executable(${name} ${source})
    target_link_libraries(${name} PRIVATE ngine_fuzz_support ${ARGN})
    target_link_options(${name} PRIVATE -fsanitize=fuzzer)
    ngine_set_compiler_options(${name})
endfunction()

ngine_add_fuzzer(ngine_fuzz_net net_fuzz.cpp
    ngine::core ngine::math ngine::input ngine::reflect ngine::world ngine::replication)
ngine_add_fuzzer(ngine_fuzz_serialize serialize_fuzz.cpp
    ngine::core ngine::reflect ngine::serialize ngine::world ngine::voxel)
ngine_add_fuzzer(ngine_fuzz_assets assets_fuzz.cpp
    ngine::core ngine::asset ngine::animation ngine::audio ngine::input ngine::render ngine::world)
