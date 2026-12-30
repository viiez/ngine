# Kopie des Ports joltphysics aus vcpkg (Baseline in vcpkg.json) mit den Schaltern für NGine,
# markiert mit „NGine“. Siehe docs/third-party.md.
vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO jrouwe/JoltPhysics
    REF "v${VERSION}"
    SHA512 bc6f2436bef91a6ffd09eee98186be645f6e9a9b3f65a7a645abf00432ac40ada03320c1fe946661817a94eda372cf8d88e4889991cdd25f1c16ecf9a4486677
    HEAD_REF master
)

# NGine: immer statisch. Als DLL liefen Jolts Konstruktoren mit AVX2, bevor das Programm die CPU
# prüfen kann (engine/cpu_check).
vcpkg_check_linkage(ONLY_STATIC_LIBRARY)

# NGine (ADR 0067): unter Linux mit Clang wie die Engine. vcpkg nähme den Compiler des Systems, GCC.
# Mit AVX übergeben GCC und Clang DVec3 verschieden, die Physik stürzte beim ersten Aufruf ab.
set(NGINE_TOOLCHAIN "")
if(VCPKG_TARGET_IS_LINUX)
    find_program(NGINE_CLANG NAMES clang++-20 clang++ REQUIRED)
    set(NGINE_TOOLCHAIN "-DCMAKE_CXX_COMPILER=${NGINE_CLANG}")
endif()

# NGine (ADR 0067): Jolt.cmake setzt den Befehlssatz mit MSVC nur, wenn diese Variable gesetzt ist.
# Das macht CMake nur beim Generator von Visual Studio, vcpkg baut mit Ninja. Ohne sie bliebe Jolt bei
# SSE2 und passte beim Linken nicht zur Engine.
if(VCPKG_TARGET_IS_WINDOWS)
    set(NGINE_TOOLCHAIN "-DCMAKE_VS_PLATFORM_NAME=${VCPKG_TARGET_ARCHITECTURE}")
endif()

string(COMPARE EQUAL "${VCPKG_CRT_LINKAGE}" "static" USE_STATIC_CRT)

vcpkg_check_features(OUT_FEATURE_OPTIONS FEATURE_OPTIONS
    FEATURES
        debugrenderer       DEBUG_RENDERER_IN_DEBUG_AND_RELEASE
        profiler            PROFILER_IN_DEBUG_AND_RELEASE
        rtti                CPP_RTTI_ENABLED
)

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}/Build"
    OPTIONS
        -DTARGET_UNIT_TESTS=OFF
        -DTARGET_HELLO_WORLD=OFF
        -DTARGET_PERFORMANCE_TEST=OFF
        -DTARGET_SAMPLES=OFF
        -DTARGET_VIEWER=OFF
        -DCROSS_PLATFORM_DETERMINISTIC=OFF
        # NGine (ADR 0045): Positionen in doppelter Genauigkeit wie Transform::position.
        -DDOUBLE_PRECISION=ON
        # NGine (ADR 0067): derselbe Befehlssatz wie die Engine, x86-64-v3. Jolts Header wählen
        # danach die Form ihrer Typen, die Schalter müssen also zur Engine passen.
        -DUSE_SSE4_1=ON
        -DUSE_SSE4_2=ON
        -DUSE_AVX=ON
        -DUSE_AVX2=ON
        -DUSE_AVX512=OFF
        -DUSE_LZCNT=ON
        -DUSE_TZCNT=ON
        -DUSE_F16C=ON
        -DUSE_FMADD=ON
        # NGine: Definitionen, die nur für die Konfigurationen Debug und Release gesetzt werden,
        # passen nicht zu RelWithDebInfo der Engine; deshalb aus.
        -DFLOATING_POINT_EXCEPTIONS_ENABLED=OFF
        -DINTERPROCEDURAL_OPTIMIZATION=OFF
        -DUSE_STATIC_MSVC_RUNTIME_LIBRARY=${USE_STATIC_CRT}
        -DENABLE_ALL_WARNINGS=OFF
        -DOVERRIDE_CXX_FLAGS=OFF
        -DJPH_USE_DX12=OFF
        -DJPH_USE_VK=OFF
        -DJPH_USE_MTL=OFF
        ${FEATURE_OPTIONS}
        ${NGINE_TOOLCHAIN}
    OPTIONS_RELEASE
        -DGENERATE_DEBUG_SYMBOLS=OFF
)

vcpkg_cmake_install()
vcpkg_copy_pdbs()
vcpkg_fixup_pkgconfig()

file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/include")
vcpkg_cmake_config_fixup(PACKAGE_NAME Jolt CONFIG_PATH "lib/cmake/Jolt")

vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
