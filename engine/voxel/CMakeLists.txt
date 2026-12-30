add_library(ngine_voxel)
add_library(ngine::voxel ALIAS ngine_voxel)

target_sources(ngine_voxel
    PUBLIC
        FILE_SET CXX_MODULES
        FILES
            voxel.cppm
            grid.cppm
            chunk.cppm
            mesh.cppm
            meshing.cppm
            edit.cppm
            noise.cppm
            generator.cppm
            lod.cppm
            delta.cppm
            streaming.cppm
            vegetation.cppm
    PRIVATE
        grid.cpp
        chunk.cpp
        surface_nets.cpp
        meshing.cpp
        edit.cpp
        noise.cpp
        generator.cpp
        lod.cpp
        delta.cpp
        streaming.cpp
        vegetation.cpp)

# Läuft ohne GPU: Der Server braucht Dichtefeld und Bearbeitung, nur das Zeichnen nicht. Seit
# R3.1 laufen Füllen und Meshing vieler Chunks im Job-System.
target_link_libraries(ngine_voxel PUBLIC ngine::core ngine::math ngine::meshlet ngine::jobs
    PRIVATE ngine::profile)
ngine_set_compiler_options(ngine_voxel)
