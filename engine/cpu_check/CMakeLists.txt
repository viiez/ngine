# Prüfung der CPU beim Start (ADR 0067). Kein Modul: eine Objektdatei, die jedes Programm bindet
# (ngine_check_cpu_at_start()). Das oberste CMakeLists.txt liest diesen Ordner vor den Schaltern für
# x86-64-v3, damit die Prüfung selbst auf jeder x86-64-CPU läuft.
add_library(ngine_cpu_check OBJECT cpu_check.cpp)
ngine_set_compiler_options(ngine_cpu_check)
