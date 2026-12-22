# Benchmark der Engine (R7.2). ngine_benchmark_core (Regeln, Bericht, Vergleich) braucht weder GPU
# noch Fenster und wird in tests/benchmark geprüft; ngine_benchmark ist das eigenständige Programm.
add_library(ngine_benchmark_core)
target_sources(ngine_benchmark_core PUBLIC FILE_SET CXX_MODULES FILES
    rules.cppm report.cppm compare.cppm)
target_link_libraries(ngine_benchmark_core PUBLIC
    ngine::core ngine::filesystem ngine::platform ngine::profile ngine::serialize)
ngine_set_compiler_options(ngine_benchmark_core)

add_executable(ngine_benchmark main.cpp)
target_link_libraries(ngine_benchmark PRIVATE
    ngine_benchmark_core ngine::core ngine::filesystem ngine::serialize ngine_app_common)
ngine_set_compiler_options(ngine_benchmark)
