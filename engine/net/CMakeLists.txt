find_package(GameNetworkingSockets CONFIG REQUIRED)

add_library(ngine_net)
add_library(ngine::net ALIAS ngine_net)

target_sources(ngine_net
    PUBLIC
        FILE_SET CXX_MODULES
        FILES
            net.cppm
    PRIVATE
        transport_gns.cpp)

# GameNetworkingSockets steckt nur in transport_gns.cpp (ADR 0009, ADR 0024). vcpkg baut unter
# Linux eine statische, unter Windows eine dynamische Bibliothek.
target_link_libraries(ngine_net
    PUBLIC ngine::core
    PRIVATE ngine::profile
            $<IF:$<TARGET_EXISTS:GameNetworkingSockets::GameNetworkingSockets>,GameNetworkingSockets::GameNetworkingSockets,GameNetworkingSockets::GameNetworkingSockets_s>)
ngine_set_compiler_options(ngine_net)

# GameNetworkingSockets ist ohne RTTI gebaut. Die vptr-Prüfung von UBSan findet an seinen Objekten
# deshalb keine Typinformation und hält jeden Aufruf für einen Aufruf auf ein falsches Objekt
# (Fehlalarm, R7.1). Nur diese Datei ruft die Bibliothek auf; die übrigen Prüfungen bleiben an.
if(NGINE_SANITIZER MATCHES "undefined")
    set_source_files_properties(transport_gns.cpp PROPERTIES COMPILE_OPTIONS -fno-sanitize=vptr)
endif()
