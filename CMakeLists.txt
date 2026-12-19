cmake_minimum_required(VERSION 3.16)

project(OPX
    VERSION 0.8.0
    DESCRIPTION "Open, spatially indexed, multi-resolution geospatial scene container"
    LANGUAGES CXX)

set(OPX_VERSION_SUFFIX "-dev")

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(CTest)

option(OPX_BUILD_TESTS "Build OPX unit tests" ${BUILD_TESTING})
option(OPX_BUILD_TOOLS "Build OPX command-line tools" ON)
option(OPX_BUILD_EXAMPLES "Build OPX examples" OFF)
option(OPX_ENABLE_HTTP "Enable optional HTTP range reader backend" OFF)
option(OPX_ENABLE_PDAL "Build optional PDAL reader/writer plugin skeleton" OFF)
option(OPX_ENABLE_ZSTD "Enable optional Zstandard stream compression" OFF)
option(OPX_ENABLE_E57 "Enable optional E57 import backend" OFF)
option(OPX_ENABLE_LAZ "Enable optional LAZ import backend" OFF)
set(OPX_E57_TEST_FILE "" CACHE FILEPATH
    "Optional E57 fixture used by dependency-backed E57 import CTests")
set(OPX_E57_EXPECTED_POINTS "" CACHE STRING
    "Optional expected point count for OPX_E57_TEST_FILE")
set(OPX_E57_EXPECTED_SCANS "" CACHE STRING
    "Optional expected scan count for OPX_E57_TEST_FILE")
set(OPX_LAZ_TEST_FILE "" CACHE FILEPATH
    "Optional LAZ fixture used by dependency-backed LAZ import CTests")

function(opx_apply_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive-)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

add_library(opx STATIC
    src/attribute_schema.cpp
    src/binary_io.cpp
    src/block_directory.cpp
    src/builder.cpp
    src/compression.cpp
    src/coordinate_model.cpp
    src/converter.cpp
    src/crs.cpp
    src/dataset.cpp
    src/e57.cpp
    src/geodetic_metadata.cpp
    src/grid.cpp
    src/image.cpp
    src/integrity.cpp
    src/las.cpp
    src/laz.cpp
    src/lod.cpp
    src/metadata.cpp
    src/point_batch.cpp
    src/pointcloud_import.cpp
    src/point_tile.cpp
    src/sensor_observation.cpp
    src/spatial_index.cpp
    src/docsys_project.cpp
    src/docsys_sha.cpp
    src/sha256_blocks.cpp
    src/streaming.cpp
    src/superblock.cpp
    src/survey.cpp
    src/transform.cpp
    src/uncertainty.cpp
    src/validation.cpp
    src/vector_layer.cpp
    src/web_api.cpp)

add_library(OPX::opx ALIAS opx)

target_compile_features(opx PUBLIC cxx_std_20)
set_target_properties(opx PROPERTIES
    CXX_EXTENSIONS OFF
    EXPORT_NAME opx)

target_include_directories(opx
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>)
target_compile_definitions(opx PUBLIC
    OPX_ENABLE_HTTP=$<BOOL:${OPX_ENABLE_HTTP}>
    OPX_ENABLE_ZSTD=$<BOOL:${OPX_ENABLE_ZSTD}>
    OPX_ENABLE_E57=$<BOOL:${OPX_ENABLE_E57}>
    OPX_ENABLE_LAZ=$<BOOL:${OPX_ENABLE_LAZ}>)

if(OPX_ENABLE_E57)
    find_package(e57format CONFIG QUIET)
    if(NOT e57format_FOUND)
        find_package(E57Format CONFIG QUIET)
    endif()

    set(OPX_E57_TARGET "")
    foreach(opx_e57_candidate IN ITEMS
        E57Format
        E57Format::E57Format
        e57format::E57Format
        e57format::e57format)
        if(TARGET ${opx_e57_candidate})
            set(OPX_E57_TARGET ${opx_e57_candidate})
            break()
        endif()
    endforeach()

    if(NOT OPX_E57_TARGET)
        message(FATAL_ERROR
            "OPX_ENABLE_E57=ON requires libE57Format development files")
    endif()

    target_link_libraries(opx PRIVATE ${OPX_E57_TARGET})
    target_compile_definitions(opx PRIVATE
        OPX_HAS_E57FORMAT=1
        OPX_E57_BACKEND_NAME="libE57Format")
    message(STATUS "OPX E57 backend: libE57Format")
else()
    target_compile_definitions(opx PRIVATE
        OPX_HAS_E57FORMAT=0
        OPX_E57_BACKEND_NAME="none")
endif()

if(OPX_ENABLE_ZSTD)
    find_package(ZSTD CONFIG QUIET)
    if(NOT ZSTD_FOUND)
        find_package(zstd CONFIG QUIET)
    endif()

    set(OPX_ZSTD_TARGET "")
    foreach(opx_zstd_candidate IN ITEMS
        ZSTD::ZSTD
        zstd::libzstd_shared
        zstd::libzstd_static
        zstd::zstd)
        if(TARGET ${opx_zstd_candidate})
            set(OPX_ZSTD_TARGET ${opx_zstd_candidate})
            break()
        endif()
    endforeach()

    if(NOT OPX_ZSTD_TARGET)
        find_path(OPX_ZSTD_INCLUDE_DIR zstd.h)
        find_library(OPX_ZSTD_LIBRARY NAMES zstd zstd_static libzstd)
        if(OPX_ZSTD_INCLUDE_DIR AND OPX_ZSTD_LIBRARY)
            add_library(OPX::zstd UNKNOWN IMPORTED)
            set_target_properties(OPX::zstd PROPERTIES
                IMPORTED_LOCATION "${OPX_ZSTD_LIBRARY}"
                INTERFACE_INCLUDE_DIRECTORIES "${OPX_ZSTD_INCLUDE_DIR}")
            set(OPX_ZSTD_TARGET OPX::zstd)
        endif()
    endif()

    if(NOT OPX_ZSTD_TARGET)
        message(FATAL_ERROR
            "OPX_ENABLE_ZSTD=ON requires Zstandard development files")
    endif()

    target_link_libraries(opx PRIVATE ${OPX_ZSTD_TARGET})
endif()

if(OPX_ENABLE_LAZ)
    find_package(lazperf CONFIG QUIET)
    if(NOT lazperf_FOUND)
        find_package(LazPerf CONFIG QUIET)
    endif()

    set(OPX_LAZPERF_TARGET "")
    foreach(opx_lazperf_candidate IN ITEMS
        lazperf::lazperf
        LazPerf::lazperf
        lazperf)
        if(TARGET ${opx_lazperf_candidate})
            set(OPX_LAZPERF_TARGET ${opx_lazperf_candidate})
            break()
        endif()
    endforeach()

    if(OPX_LAZPERF_TARGET)
        message(STATUS
            "OPX LAZ: laz-perf was found, but the current built adapter uses "
            "the LASzip C API; trying LASzip next")
    endif()

    find_package(LASzip CONFIG QUIET)
    if(NOT LASzip_FOUND)
        find_package(laszip CONFIG QUIET)
    endif()

    set(OPX_LASZIP_TARGET "")
    foreach(opx_laszip_candidate IN ITEMS
        LASzip::LASzip
        LASzip::laszip
        LASzip::laszip3
        laszip::laszip
        laszip::laszip3
        laszip)
        if(TARGET ${opx_laszip_candidate})
            set(OPX_LASZIP_TARGET ${opx_laszip_candidate})
            break()
        endif()
    endforeach()

    if(NOT OPX_LASZIP_TARGET)
        find_path(OPX_LASZIP_INCLUDE_DIR
            NAMES laszip/laszip_api.h laszip_api.h)
        if(OPX_LASZIP_LIBRARY AND
                OPX_LASZIP_LIBRARY MATCHES "laszip_api3")
            message(STATUS
                "OPX LAZ: ignoring cached LASzip API shim library; "
                "searching for the LASzip core library instead")
            unset(OPX_LASZIP_LIBRARY CACHE)
        endif()
        find_library(OPX_LASZIP_LIBRARY
            NAMES laszip3 liblaszip3 laszip LASzip liblaszip
                laszip_api3 liblaszip_api3)
        if(OPX_LASZIP_INCLUDE_DIR AND OPX_LASZIP_LIBRARY)
            set(OPX_LASZIP_INCLUDE_DIRS "${OPX_LASZIP_INCLUDE_DIR}")
            if(EXISTS "${OPX_LASZIP_INCLUDE_DIR}/laszip/laszip_common.h")
                list(APPEND OPX_LASZIP_INCLUDE_DIRS
                    "${OPX_LASZIP_INCLUDE_DIR}/laszip")
            endif()
            add_library(OPX::laszip UNKNOWN IMPORTED)
            set_target_properties(OPX::laszip PROPERTIES
                IMPORTED_LOCATION "${OPX_LASZIP_LIBRARY}"
                INTERFACE_INCLUDE_DIRECTORIES "${OPX_LASZIP_INCLUDE_DIRS}")
            set(OPX_LASZIP_TARGET OPX::laszip)
        endif()
    endif()

    if(NOT OPX_LASZIP_TARGET)
        message(FATAL_ERROR
            "OPX_ENABLE_LAZ=ON requires laz-perf or LASzip development files")
    endif()

    target_link_libraries(opx PRIVATE ${OPX_LASZIP_TARGET})
    target_compile_definitions(opx PRIVATE
        OPX_HAS_LASZIP=1
        OPX_HAS_LAZPERF=0
        OPX_LAZ_BACKEND_NAME="LASzip")
    message(STATUS "OPX LAZ backend: LASzip")
else()
    target_compile_definitions(opx PRIVATE
        OPX_HAS_LASZIP=0
        OPX_HAS_LAZPERF=0
        OPX_LAZ_BACKEND_NAME="none")
endif()

opx_apply_warnings(opx)

if(OPX_ENABLE_PDAL)
    add_subdirectory(plugins/pdal)
endif()

if(OPX_BUILD_TOOLS)
add_executable(opx-project-info tools/opx-project-info/main.cpp)
target_link_libraries(opx-project-info PRIVATE OPX::opx)
opx_apply_warnings(opx-project-info)

add_executable(opx-info tools/opx-info/main.cpp)
target_link_libraries(opx-info PRIVATE OPX::opx)
target_compile_features(opx-info PRIVATE cxx_std_20)
set_target_properties(opx-info PROPERTIES CXX_EXTENSIONS OFF)
opx_apply_warnings(opx-info)

add_executable(opx-validate tools/opx-validate/main.cpp)
target_link_libraries(opx-validate PRIVATE OPX::opx)
target_compile_features(opx-validate PRIVATE cxx_std_20)
set_target_properties(opx-validate PROPERTIES CXX_EXTENSIONS OFF)
opx_apply_warnings(opx-validate)

add_executable(opx-create-sample tools/opx-create-sample/main.cpp)
target_link_libraries(opx-create-sample PRIVATE OPX::opx)
target_compile_features(opx-create-sample PRIVATE cxx_std_20)
set_target_properties(opx-create-sample PROPERTIES CXX_EXTENSIONS OFF)
opx_apply_warnings(opx-create-sample)

add_executable(opx-build-synthetic tools/opx-build-synthetic/main.cpp)
target_link_libraries(opx-build-synthetic PRIVATE OPX::opx)
target_compile_features(opx-build-synthetic PRIVATE cxx_std_20)
set_target_properties(opx-build-synthetic PROPERTIES CXX_EXTENSIONS OFF)
opx_apply_warnings(opx-build-synthetic)

add_executable(opx-check-layout tools/opx-check-layout/main.cpp)
target_link_libraries(opx-check-layout PRIVATE OPX::opx)
target_compile_features(opx-check-layout PRIVATE cxx_std_20)
set_target_properties(opx-check-layout PROPERTIES CXX_EXTENSIONS OFF)
opx_apply_warnings(opx-check-layout)

add_executable(opx-fetch-ranges tools/opx-fetch-ranges/main.cpp)
target_link_libraries(opx-fetch-ranges PRIVATE OPX::opx)
target_compile_features(opx-fetch-ranges PRIVATE cxx_std_20)
set_target_properties(opx-fetch-ranges PROPERTIES CXX_EXTENSIONS OFF)
opx_apply_warnings(opx-fetch-ranges)

add_executable(opx-export-webapi tools/opx-export-webapi/main.cpp)
target_link_libraries(opx-export-webapi PRIVATE OPX::opx)
target_compile_features(opx-export-webapi PRIVATE cxx_std_20)
set_target_properties(opx-export-webapi PROPERTIES CXX_EXTENSIONS OFF)
opx_apply_warnings(opx-export-webapi)

add_executable(opx-query-box tools/opx-query-box/main.cpp)
target_link_libraries(opx-query-box PRIVATE OPX::opx)
target_compile_features(opx-query-box PRIVATE cxx_std_20)
set_target_properties(opx-query-box PROPERTIES CXX_EXTENSIONS OFF)
opx_apply_warnings(opx-query-box)

add_executable(opx-dump-points tools/opx-dump-points/main.cpp)
target_link_libraries(opx-dump-points PRIVATE OPX::opx)
target_compile_features(opx-dump-points PRIVATE cxx_std_20)
set_target_properties(opx-dump-points PROPERTIES CXX_EXTENSIONS OFF)
opx_apply_warnings(opx-dump-points)

add_executable(opx-rewrite tools/opx-rewrite/main.cpp)
target_link_libraries(opx-rewrite PRIVATE OPX::opx)
target_compile_features(opx-rewrite PRIVATE cxx_std_20)
set_target_properties(opx-rewrite PROPERTIES CXX_EXTENSIONS OFF)
opx_apply_warnings(opx-rewrite)

add_executable(opx-import-las tools/opx-import-las/main.cpp)
target_link_libraries(opx-import-las PRIVATE OPX::opx)
target_compile_features(opx-import-las PRIVATE cxx_std_20)
set_target_properties(opx-import-las PROPERTIES CXX_EXTENSIONS OFF)
opx_apply_warnings(opx-import-las)

add_executable(opx-export-las tools/opx-export-las/main.cpp)
target_link_libraries(opx-export-las PRIVATE OPX::opx)
target_compile_features(opx-export-las PRIVATE cxx_std_20)
set_target_properties(opx-export-las PROPERTIES CXX_EXTENSIONS OFF)
opx_apply_warnings(opx-export-las)

add_executable(opx-import-pointcloud tools/opx-import-pointcloud/main.cpp)
target_link_libraries(opx-import-pointcloud PRIVATE OPX::opx)
target_compile_features(opx-import-pointcloud PRIVATE cxx_std_20)
set_target_properties(opx-import-pointcloud PROPERTIES CXX_EXTENSIONS OFF)
opx_apply_warnings(opx-import-pointcloud)

add_executable(opx-converter tools/opx-converter/main.cpp)
target_link_libraries(opx-converter PRIVATE OPX::opx)
target_compile_features(opx-converter PRIVATE cxx_std_20)
set_target_properties(opx-converter PROPERTIES CXX_EXTENSIONS OFF)
opx_apply_warnings(opx-converter)

add_executable(opx-benchmark tools/opx-benchmark/main.cpp)
target_link_libraries(opx-benchmark PRIVATE OPX::opx)
target_compile_features(opx-benchmark PRIVATE cxx_std_20)
set_target_properties(opx-benchmark PROPERTIES CXX_EXTENSIONS OFF)
opx_apply_warnings(opx-benchmark)

if(WIN32)
add_executable(opx-converter-gui WIN32 tools/opx-converter-gui/main.cpp)
target_link_libraries(opx-converter-gui PRIVATE OPX::opx comdlg32 comctl32 shell32)
target_compile_features(opx-converter-gui PRIVATE cxx_std_20)
set_target_properties(opx-converter-gui PROPERTIES CXX_EXTENSIONS OFF)
opx_apply_warnings(opx-converter-gui)
endif()

set(OPX_TOOL_TARGETS
    opx-project-info
    opx-info
    opx-validate
    opx-create-sample
    opx-build-synthetic
    opx-check-layout
    opx-fetch-ranges
    opx-export-webapi
    opx-query-box
    opx-dump-points
    opx-rewrite
    opx-import-las
    opx-export-las
    opx-import-pointcloud
    opx-converter
    opx-benchmark)

if(WIN32)
    list(APPEND OPX_TOOL_TARGETS opx-converter-gui)
endif()
endif()

if(OPX_BUILD_EXAMPLES)
    function(opx_add_example target source)
        add_executable(${target} ${source})
        target_link_libraries(${target} PRIVATE OPX::opx)
        target_compile_features(${target} PRIVATE cxx_std_20)
        set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF)
        opx_apply_warnings(${target})
    endfunction()

    opx_add_example(opx-example-create-synthetic examples/create_synthetic.cpp)
    opx_add_example(opx-example-read-dataset examples/read_dataset.cpp)
    opx_add_example(opx-example-query-points examples/query_points.cpp)
    opx_add_example(opx-example-export-webapi examples/export_webapi.cpp)
    opx_add_example(
        opx-example-rewrite-preserve-unknown
        examples/rewrite_preserve_unknown.cpp)
endif()

set(OPX_INSTALL_CMAKEDIR
    "${CMAKE_INSTALL_LIBDIR}/cmake/OPX"
    CACHE STRING "Install path for OPX CMake package files")

install(TARGETS opx
    EXPORT OPXTargets
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    INCLUDES DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")

if(OPX_BUILD_TOOLS)
    install(TARGETS ${OPX_TOOL_TARGETS}
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
endif()

set(OPX_WINDOWS_RUNTIME_DLLS)
set(OPX_WINDOWS_RUNTIME_DLL_PATHS)

function(opx_register_windows_runtime_dll dll_path)
    if(NOT EXISTS "${dll_path}")
        return()
    endif()

    get_filename_component(OPX_RUNTIME_DLL_NAME "${dll_path}" NAME)
    file(TO_CMAKE_PATH "${dll_path}" OPX_RUNTIME_DLL_CMAKE)
    install(FILES "${OPX_RUNTIME_DLL_CMAKE}"
        DESTINATION "${CMAKE_INSTALL_BINDIR}")
    list(APPEND OPX_WINDOWS_RUNTIME_DLLS "${OPX_RUNTIME_DLL_NAME}")
    list(APPEND OPX_WINDOWS_RUNTIME_DLL_PATHS "${OPX_RUNTIME_DLL_CMAKE}")
    set(OPX_WINDOWS_RUNTIME_DLLS
        "${OPX_WINDOWS_RUNTIME_DLLS}"
        PARENT_SCOPE)
    set(OPX_WINDOWS_RUNTIME_DLL_PATHS
        "${OPX_WINDOWS_RUNTIME_DLL_PATHS}"
        PARENT_SCOPE)
endfunction()

function(opx_install_runtime_dll_from_prefixes dll_name)
    foreach(OPX_RUNTIME_PREFIX IN LISTS CMAKE_PREFIX_PATH)
        set(OPX_PREFIX_RUNTIME_DLL
            "${OPX_RUNTIME_PREFIX}/bin/${dll_name}")
        if(EXISTS "${OPX_PREFIX_RUNTIME_DLL}")
            opx_register_windows_runtime_dll("${OPX_PREFIX_RUNTIME_DLL}")
            set(OPX_WINDOWS_RUNTIME_DLLS
                "${OPX_WINDOWS_RUNTIME_DLLS}"
                PARENT_SCOPE)
            set(OPX_WINDOWS_RUNTIME_DLL_PATHS
                "${OPX_WINDOWS_RUNTIME_DLL_PATHS}"
                PARENT_SCOPE)
            return()
        endif()
    endforeach()
endfunction()

if(WIN32 AND NOT MSVC)
    get_filename_component(
        OPX_COMPILER_RUNTIME_DIR "${CMAKE_CXX_COMPILER}" DIRECTORY)
    foreach(OPX_RUNTIME_DLL IN ITEMS
        libstdc++-6.dll
        libgcc_s_seh-1.dll
        libwinpthread-1.dll
        libgomp-1.dll
        libssp-0.dll)
        set(OPX_RUNTIME_DLL_PATH
            "${OPX_COMPILER_RUNTIME_DIR}/${OPX_RUNTIME_DLL}")
        if(EXISTS "${OPX_RUNTIME_DLL_PATH}")
            opx_register_windows_runtime_dll("${OPX_RUNTIME_DLL_PATH}")
        endif()
    endforeach()

    if(OPX_ENABLE_E57)
        foreach(OPX_RUNTIME_DLL IN ITEMS
            libE57Format.dll
            E57Format.dll
            libxerces-c.dll
            xerces-c_3_2.dll
            xerces-c_4_0.dll)
            opx_install_runtime_dll_from_prefixes("${OPX_RUNTIME_DLL}")
        endforeach()
    endif()

    if(OPX_ENABLE_LAZ)
        foreach(OPX_RUNTIME_DLL IN ITEMS
            laszip.dll
            liblaszip.dll
            laszip3.dll
            liblaszip3.dll
            laszip_api3.dll
            liblaszip_api3.dll)
            opx_install_runtime_dll_from_prefixes("${OPX_RUNTIME_DLL}")
        endforeach()
    endif()

    if(OPX_ENABLE_ZSTD)
        foreach(OPX_RUNTIME_DLL IN ITEMS
            zstd.dll
            libzstd.dll)
            opx_install_runtime_dll_from_prefixes("${OPX_RUNTIME_DLL}")
        endforeach()
    endif()

    list(REMOVE_DUPLICATES OPX_WINDOWS_RUNTIME_DLLS)
    list(REMOVE_DUPLICATES OPX_WINDOWS_RUNTIME_DLL_PATHS)

    function(opx_stage_runtime_dlls_for_target target)
        if(TARGET ${target} AND OPX_WINDOWS_RUNTIME_DLL_PATHS)
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    ${OPX_WINDOWS_RUNTIME_DLL_PATHS}
                    "$<TARGET_FILE_DIR:${target}>"
                COMMAND_EXPAND_LISTS
                VERBATIM)
        endif()
    endfunction()

    if(OPX_BUILD_TOOLS AND OPX_WINDOWS_RUNTIME_DLL_PATHS)
        foreach(OPX_RUNTIME_TARGET IN LISTS OPX_TOOL_TARGETS)
            opx_stage_runtime_dlls_for_target("${OPX_RUNTIME_TARGET}")
        endforeach()
    endif()
endif()

install(DIRECTORY include/opx
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")

set(OPX_LASZIP_LIBRARY_DIR "")
if(OPX_LASZIP_LIBRARY)
    get_filename_component(
        OPX_LASZIP_LIBRARY_DIR "${OPX_LASZIP_LIBRARY}" DIRECTORY)
endif()

configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/OPXConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/OPXConfig.cmake"
    INSTALL_DESTINATION "${OPX_INSTALL_CMAKEDIR}")

write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/OPXConfigVersion.cmake"
    VERSION "${PROJECT_VERSION}"
    COMPATIBILITY SameMajorVersion)

install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/OPXConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/OPXConfigVersion.cmake"
    DESTINATION "${OPX_INSTALL_CMAKEDIR}")

install(EXPORT OPXTargets
    FILE OPXTargets.cmake
    NAMESPACE OPX::
    DESTINATION "${OPX_INSTALL_CMAKEDIR}")

set(CPACK_PACKAGE_NAME "OPX")
set(CPACK_PACKAGE_VENDOR "OPX")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "${PROJECT_DESCRIPTION}")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}${OPX_VERSION_SUFFIX}")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
set(CPACK_GENERATOR "TGZ;ZIP")
include(CPack)

add_custom_target(opx_release_check
    COMMAND "${CMAKE_CTEST_COMMAND}" --output-on-failure
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    COMMENT "Run OPX release verification tests"
    USES_TERMINAL)

if(OPX_BUILD_TESTS)
    if(TARGET opx-project-info)
        find_package(Python3 3.10 QUIET COMPONENTS Interpreter)
        if(Python3_Interpreter_FOUND)
            add_test(NAME opx-docsys-interop COMMAND "${Python3_EXECUTABLE}" -B
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/docsys_interop.py" $<TARGET_FILE:opx-project-info>)
            add_test(NAME opx-docsys-python COMMAND "${Python3_EXECUTABLE}" -B
                "${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_docsys_project.py")
        endif()
    endif()
    enable_testing()

    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/truncated.opx" "OPX")

    add_executable(opx-test-superblock tests/test_superblock.cpp)
    target_link_libraries(opx-test-superblock PRIVATE OPX::opx)
    target_compile_features(opx-test-superblock PRIVATE cxx_std_20)
    set_target_properties(opx-test-superblock PROPERTIES CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-superblock)

    add_executable(opx-test-block-directory tests/test_block_directory.cpp)
    target_link_libraries(opx-test-block-directory PRIVATE OPX::opx)
    target_compile_features(opx-test-block-directory PRIVATE cxx_std_20)
    set_target_properties(opx-test-block-directory PROPERTIES
        CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-block-directory)

    add_executable(opx-test-crs tests/test_crs.cpp)
    target_link_libraries(opx-test-crs PRIVATE OPX::opx)
    target_compile_features(opx-test-crs PRIVATE cxx_std_20)
    set_target_properties(opx-test-crs PROPERTIES CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-crs)

    add_executable(opx-test-compression tests/test_compression.cpp)
    target_link_libraries(opx-test-compression PRIVATE OPX::opx)
    target_compile_features(opx-test-compression PRIVATE cxx_std_20)
    set_target_properties(opx-test-compression PROPERTIES CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-compression)

    add_executable(opx-test-point-tile tests/test_point_tile.cpp)
    target_link_libraries(opx-test-point-tile PRIVATE OPX::opx)
    target_compile_features(opx-test-point-tile PRIVATE cxx_std_20)
    set_target_properties(opx-test-point-tile PROPERTIES CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-point-tile)

    add_executable(opx-test-metadata tests/test_metadata.cpp)
    target_link_libraries(opx-test-metadata PRIVATE OPX::opx)
    target_compile_features(opx-test-metadata PRIVATE cxx_std_20)
    set_target_properties(opx-test-metadata PROPERTIES CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-metadata)

    add_executable(opx-test-image tests/test_image.cpp)
    target_link_libraries(opx-test-image PRIVATE OPX::opx)
    target_compile_features(opx-test-image PRIVATE cxx_std_20)
    set_target_properties(opx-test-image PROPERTIES CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-image)

    add_executable(opx-test-vector-layer tests/test_vector_layer.cpp)
    target_link_libraries(opx-test-vector-layer PRIVATE OPX::opx)
    target_compile_features(opx-test-vector-layer PRIVATE cxx_std_20)
    set_target_properties(opx-test-vector-layer PROPERTIES CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-vector-layer)

    add_executable(opx-test-survey tests/test_survey.cpp)
    target_link_libraries(opx-test-survey PRIVATE OPX::opx)
    target_compile_features(opx-test-survey PRIVATE cxx_std_20)
    set_target_properties(opx-test-survey PROPERTIES CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-survey)

    add_executable(opx-test-grid tests/test_grid.cpp)
    target_link_libraries(opx-test-grid PRIVATE OPX::opx)
    target_compile_features(opx-test-grid PRIVATE cxx_std_20)
    set_target_properties(opx-test-grid PROPERTIES CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-grid)

    add_executable(opx-test-geodetic-metadata
        tests/test_geodetic_metadata.cpp)
    target_link_libraries(opx-test-geodetic-metadata PRIVATE OPX::opx)
    target_compile_features(opx-test-geodetic-metadata PRIVATE cxx_std_20)
    set_target_properties(opx-test-geodetic-metadata PROPERTIES
        CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-geodetic-metadata)

    add_executable(opx-test-uncertainty tests/test_uncertainty.cpp)
    target_link_libraries(opx-test-uncertainty PRIVATE OPX::opx)
    target_compile_features(opx-test-uncertainty PRIVATE cxx_std_20)
    set_target_properties(opx-test-uncertainty PROPERTIES CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-uncertainty)

    add_executable(opx-test-sensor-observation
        tests/test_sensor_observation.cpp)
    target_link_libraries(opx-test-sensor-observation PRIVATE OPX::opx)
    target_compile_features(opx-test-sensor-observation PRIVATE cxx_std_20)
    set_target_properties(opx-test-sensor-observation PROPERTIES
        CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-sensor-observation)

    add_executable(opx-test-transform tests/test_transform.cpp)
    target_link_libraries(opx-test-transform PRIVATE OPX::opx)
    target_compile_features(opx-test-transform PRIVATE cxx_std_20)
    set_target_properties(opx-test-transform PROPERTIES CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-transform)

    add_executable(opx-test-integrity tests/test_integrity.cpp)
    target_link_libraries(opx-test-integrity PRIVATE OPX::opx)
    target_compile_features(opx-test-integrity PRIVATE cxx_std_20)
    set_target_properties(opx-test-integrity PROPERTIES CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-integrity)

    add_executable(opx-test-lod tests/test_lod.cpp)
    target_link_libraries(opx-test-lod PRIVATE OPX::opx)
    target_compile_features(opx-test-lod PRIVATE cxx_std_20)
    set_target_properties(opx-test-lod PROPERTIES CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-lod)

    add_executable(opx-test-las tests/test_las.cpp)
    target_link_libraries(opx-test-las PRIVATE OPX::opx)
    target_compile_features(opx-test-las PRIVATE cxx_std_20)
    set_target_properties(opx-test-las PROPERTIES CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-las)

    add_executable(opx-test-las-smoke tests/test_las_smoke.cpp)
    target_link_libraries(opx-test-las-smoke PRIVATE OPX::opx)
    target_compile_features(opx-test-las-smoke PRIVATE cxx_std_20)
    set_target_properties(opx-test-las-smoke PROPERTIES CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-las-smoke)

    add_executable(opx-test-pdal-dim-mapping
        tests/test_pdal_dim_mapping.cpp
        plugins/pdal/OPXDimMapping.cpp
        plugins/pdal/OPXDimMapping.hpp)
    target_include_directories(opx-test-pdal-dim-mapping PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/plugins/pdal")
    target_compile_features(opx-test-pdal-dim-mapping PRIVATE cxx_std_20)
    set_target_properties(opx-test-pdal-dim-mapping PROPERTIES
        CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-pdal-dim-mapping)

    add_executable(opx-test-pdal-reader-contract
        tests/test_pdal_reader_contract.cpp)
    target_compile_features(opx-test-pdal-reader-contract PRIVATE cxx_std_20)
    set_target_properties(opx-test-pdal-reader-contract PROPERTIES
        CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-pdal-reader-contract)

    add_executable(opx-test-pdal-reader-scaffold
        tests/test_pdal_reader_scaffold.cpp
        plugins/pdal/OPXReader.cpp
        plugins/pdal/OPXReader.hpp
        plugins/pdal/OPXDimMapping.cpp
        plugins/pdal/OPXDimMapping.hpp)
    target_link_libraries(opx-test-pdal-reader-scaffold PRIVATE OPX::opx)
    target_include_directories(opx-test-pdal-reader-scaffold PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/plugins/pdal")
    target_compile_features(opx-test-pdal-reader-scaffold PRIVATE cxx_std_20)
    target_compile_definitions(opx-test-pdal-reader-scaffold PRIVATE
        OPX_ENABLE_PDAL=1)
    set_target_properties(opx-test-pdal-reader-scaffold PROPERTIES
        CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-pdal-reader-scaffold)

    add_executable(opx-test-spatial-index tests/test_spatial_index.cpp)
    target_link_libraries(opx-test-spatial-index PRIVATE OPX::opx)
    target_compile_features(opx-test-spatial-index PRIVATE cxx_std_20)
    set_target_properties(opx-test-spatial-index PROPERTIES CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-spatial-index)

    add_executable(opx-test-streaming tests/test_streaming.cpp)
    target_link_libraries(opx-test-streaming PRIVATE OPX::opx)
    target_compile_features(opx-test-streaming PRIVATE cxx_std_20)
    set_target_properties(opx-test-streaming PROPERTIES CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-streaming)

    add_executable(opx-test-web-api tests/test_web_api.cpp)
    target_link_libraries(opx-test-web-api PRIVATE OPX::opx)
    target_compile_features(opx-test-web-api PRIVATE cxx_std_20)
    set_target_properties(opx-test-web-api PROPERTIES CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-web-api)

    add_executable(opx-test-builder tests/test_builder.cpp)
    target_link_libraries(opx-test-builder PRIVATE OPX::opx)
    target_compile_features(opx-test-builder PRIVATE cxx_std_20)
    set_target_properties(opx-test-builder PROPERTIES CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-builder)

    add_executable(opx-test-dataset tests/test_dataset.cpp)
    target_link_libraries(opx-test-dataset PRIVATE OPX::opx)
    target_compile_features(opx-test-dataset PRIVATE cxx_std_20)
    set_target_properties(opx-test-dataset PROPERTIES CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-dataset)

    add_executable(opx-test-point-batch tests/test_point_batch.cpp)
    target_link_libraries(opx-test-point-batch PRIVATE OPX::opx)
    target_compile_features(opx-test-point-batch PRIVATE cxx_std_20)
    set_target_properties(opx-test-point-batch PROPERTIES CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-point-batch)

    add_executable(opx-test-pointcloud-import
        tests/test_pointcloud_import.cpp)
    target_link_libraries(opx-test-pointcloud-import PRIVATE OPX::opx)
    target_compile_features(opx-test-pointcloud-import PRIVATE cxx_std_20)
    set_target_properties(opx-test-pointcloud-import PROPERTIES
        CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-pointcloud-import)

    add_executable(opx-test-rewrite tests/test_rewrite.cpp)
    target_link_libraries(opx-test-rewrite PRIVATE OPX::opx)
    target_compile_features(opx-test-rewrite PRIVATE cxx_std_20)
    set_target_properties(opx-test-rewrite PROPERTIES CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-rewrite)

    add_executable(opx-test-public-headers
        tests/test_public_headers.cpp
        tests/test_header_attribute_schema.cpp
        tests/test_header_binary_io.cpp
        tests/test_header_block_directory.cpp
        tests/test_header_builder.cpp
        tests/test_header_compression.cpp
        tests/test_header_converter.cpp
        tests/test_header_coordinate_model.cpp
        tests/test_header_crs.cpp
        tests/test_header_dataset.cpp
        tests/test_header_e57.cpp
        tests/test_header_geodetic_metadata.cpp
        tests/test_header_grid.cpp
        tests/test_header_image.cpp
        tests/test_header_import_control.cpp
        tests/test_header_integrity.cpp
        tests/test_header_las.cpp
        tests/test_header_laz.cpp
        tests/test_header_lod.cpp
        tests/test_header_metadata.cpp
        tests/test_header_opx.cpp
        tests/test_header_point_batch.cpp
        tests/test_header_pointcloud_import.cpp
        tests/test_header_point_tile.cpp
        tests/test_header_sensor_observation.cpp
        tests/test_header_spatial_index.cpp
        tests/test_header_streaming.cpp
        tests/test_header_superblock.cpp
        tests/test_header_survey.cpp
        tests/test_header_transform.cpp
        tests/test_header_uncertainty.cpp
        tests/test_header_validation.cpp
        tests/test_header_vector_layer.cpp
        tests/test_header_web_api.cpp)
    target_link_libraries(opx-test-public-headers PRIVATE OPX::opx)
    target_compile_features(opx-test-public-headers PRIVATE cxx_std_20)
    set_target_properties(opx-test-public-headers PROPERTIES CXX_EXTENSIONS OFF)
    opx_apply_warnings(opx-test-public-headers)

    add_test(NAME opx.superblock COMMAND opx-test-superblock)
    add_test(NAME opx.block_directory COMMAND opx-test-block-directory)
    add_test(NAME opx.crs COMMAND opx-test-crs)
    add_test(NAME opx.compression COMMAND opx-test-compression)
    add_test(NAME opx.point_tile COMMAND opx-test-point-tile)
    add_test(NAME opx.metadata COMMAND opx-test-metadata)
    add_test(NAME opx.image COMMAND opx-test-image)
    add_test(NAME opx.vector_layer COMMAND opx-test-vector-layer)
    add_test(NAME opx.survey COMMAND opx-test-survey)
    add_test(NAME opx.grid COMMAND opx-test-grid)
    add_test(NAME opx.geodetic_metadata COMMAND opx-test-geodetic-metadata)
    add_test(NAME opx.uncertainty COMMAND opx-test-uncertainty)
    add_test(NAME opx.sensor_observation COMMAND opx-test-sensor-observation)
    add_test(NAME opx.transform COMMAND opx-test-transform)
    add_test(NAME opx.integrity COMMAND opx-test-integrity)
    add_test(NAME opx.lod COMMAND opx-test-lod)
    add_test(NAME opx.las COMMAND opx-test-las)
    add_test(NAME opx.pdal_dim_mapping COMMAND opx-test-pdal-dim-mapping)
    add_test(
        NAME opx.pdal_reader_contract
        COMMAND opx-test-pdal-reader-contract
            "${CMAKE_CURRENT_SOURCE_DIR}/plugins/pdal/reader_contract.md")
    set_tests_properties(opx.pdal_reader_contract PROPERTIES
        PASS_REGULAR_EXPRESSION "PDAL reader contract checks passed")
    add_test(NAME opx.pdal_reader_scaffold
        COMMAND opx-test-pdal-reader-scaffold)
    add_test(NAME opx.spatial_index COMMAND opx-test-spatial-index)
    add_test(NAME opx.streaming COMMAND opx-test-streaming)
    add_test(NAME opx.web_api COMMAND opx-test-web-api)
    add_test(NAME opx.builder COMMAND opx-test-builder)
    add_test(NAME opx.dataset COMMAND opx-test-dataset)
    add_test(NAME opx.point_batch COMMAND opx-test-point-batch)
    add_test(NAME opx.pointcloud_import COMMAND opx-test-pointcloud-import)
    add_test(NAME opx.rewrite COMMAND opx-test-rewrite)
    add_test(NAME opx.public_headers COMMAND opx-test-public-headers)

    if(OPX_BUILD_EXAMPLES)
        add_test(
            NAME opx.example_create_synthetic
            COMMAND opx-example-create-synthetic
                "${CMAKE_CURRENT_BINARY_DIR}/example-synthetic.opx")
        set_tests_properties(opx.example_create_synthetic PROPERTIES
            PASS_REGULAR_EXPRESSION "Created example OPX dataset")
    endif()

    if(OPX_BUILD_TOOLS)
    set(OPX_HELP_TOOL_TARGETS ${OPX_TOOL_TARGETS})
    if(WIN32)
        list(REMOVE_ITEM OPX_HELP_TOOL_TARGETS opx-converter-gui)
    endif()
    foreach(opx_tool_target IN LISTS OPX_HELP_TOOL_TARGETS)
        add_test(
            NAME "opx.help.${opx_tool_target}"
            COMMAND ${opx_tool_target} --help)
        set_tests_properties("opx.help.${opx_tool_target}" PROPERTIES
            PASS_REGULAR_EXPRESSION "Usage:")
    endforeach()
    if(WIN32)
        add_test(
            NAME opx.help.opx-converter-gui
            COMMAND opx-converter-gui --help)
        list(JOIN OPX_HELP_TOOL_TARGETS ","
            OPX_BUILD_TREE_SMOKE_TOOL_TARGETS_ARG)
        add_test(
            NAME opx.build_tree_tool_help
            COMMAND "${CMAKE_COMMAND}"
                "-DCHECK_DIR=$<TARGET_FILE_DIR:opx-info>"
                "-DTOOL_NAMES=${OPX_BUILD_TREE_SMOKE_TOOL_TARGETS_ARG}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_installed_tool_help.cmake")
    endif()

    add_test(
        NAME opx.create_sample
        COMMAND opx-create-sample "${CMAKE_CURRENT_BINARY_DIR}/sample.opx")
    set_tests_properties(opx.create_sample PROPERTIES
        FIXTURES_SETUP opx_sample
        PASS_REGULAR_EXPRESSION "Created sample OPX file")

    add_test(
        NAME opx.validate_valid
        COMMAND opx-validate "${CMAKE_CURRENT_BINARY_DIR}/sample.opx")
    set_tests_properties(opx.validate_valid PROPERTIES
        FIXTURES_REQUIRED opx_sample
        PASS_REGULAR_EXPRESSION "Valid OPX file")

    add_test(
        NAME opx.info_valid
        COMMAND opx-info "${CMAKE_CURRENT_BINARY_DIR}/sample.opx")
    set_tests_properties(opx.info_valid PROPERTIES
        FIXTURES_REQUIRED opx_sample
        PASS_REGULAR_EXPRESSION "crs.epsg_code: 32633")

    add_test(
        NAME opx.info_metadata_sample
        COMMAND opx-info "${CMAKE_CURRENT_BINARY_DIR}/sample.opx")
    set_tests_properties(opx.info_metadata_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample
        PASS_REGULAR_EXPRESSION "metadata.format.name: OPX")

    add_test(
        NAME opx.create_sample_point_tile
        COMMAND opx-create-sample --with-point-tile
            "${CMAKE_CURRENT_BINARY_DIR}/sample-point-tile.opx")
    set_tests_properties(opx.create_sample_point_tile PROPERTIES
        FIXTURES_SETUP opx_sample_point_tile
        PASS_REGULAR_EXPRESSION "Created sample OPX file")

    add_test(
        NAME opx.validate_point_tile_sample
        COMMAND opx-validate
            "${CMAKE_CURRENT_BINARY_DIR}/sample-point-tile.opx")
    set_tests_properties(opx.validate_point_tile_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_point_tile
        PASS_REGULAR_EXPRESSION "Valid OPX file")

    add_test(
        NAME opx.info_point_tile_sample
        COMMAND opx-info "${CMAKE_CURRENT_BINARY_DIR}/sample-point-tile.opx")
    set_tests_properties(opx.info_point_tile_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_point_tile
        PASS_REGULAR_EXPRESSION "point_tile.point_count: 3")

    add_test(
        NAME opx.info_spatial_index_sample
        COMMAND opx-info "${CMAKE_CURRENT_BINARY_DIR}/sample-point-tile.opx")
    set_tests_properties(opx.info_spatial_index_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_point_tile
        PASS_REGULAR_EXPRESSION "spatial_index.node_count: 1")

    add_test(
        NAME opx.create_sample_image
        COMMAND opx-create-sample --with-point-tile --with-image
            "${CMAKE_CURRENT_BINARY_DIR}/sample-image.opx")
    set_tests_properties(opx.create_sample_image PROPERTIES
        FIXTURES_SETUP opx_sample_image
        PASS_REGULAR_EXPRESSION "Created sample OPX file")

    add_test(
        NAME opx.validate_image_sample
        COMMAND opx-validate "${CMAKE_CURRENT_BINARY_DIR}/sample-image.opx")
    set_tests_properties(opx.validate_image_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_image
        PASS_REGULAR_EXPRESSION "Valid OPX file")

    add_test(
        NAME opx.info_image_sample
        COMMAND opx-info "${CMAKE_CURRENT_BINARY_DIR}/sample-image.opx")
    set_tests_properties(opx.info_image_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_image
        PASS_REGULAR_EXPRESSION "image\\[0\\]\\.type: Perspective")

    add_test(
        NAME opx.create_sample_vector
        COMMAND opx-create-sample --with-point-tile --with-image --with-vector
            "${CMAKE_CURRENT_BINARY_DIR}/sample-vector.opx")
    set_tests_properties(opx.create_sample_vector PROPERTIES
        FIXTURES_SETUP opx_sample_vector
        PASS_REGULAR_EXPRESSION "Created sample OPX file")

    add_test(
        NAME opx.validate_vector_sample
        COMMAND opx-validate "${CMAKE_CURRENT_BINARY_DIR}/sample-vector.opx")
    set_tests_properties(opx.validate_vector_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_vector
        PASS_REGULAR_EXPRESSION "Valid OPX file")

    add_test(
        NAME opx.info_vector_sample
        COMMAND opx-info "${CMAKE_CURRENT_BINARY_DIR}/sample-vector.opx")
    set_tests_properties(opx.info_vector_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_vector
        PASS_REGULAR_EXPRESSION "vector_layer\\[0\\]\\.name: sample-vector")

    add_test(
        NAME opx.rewrite_vector_sample
        COMMAND opx-rewrite
            "${CMAKE_CURRENT_BINARY_DIR}/sample-vector.opx"
            "${CMAKE_CURRENT_BINARY_DIR}/sample-vector-rewritten.opx")
    set_tests_properties(opx.rewrite_vector_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_vector
        PASS_REGULAR_EXPRESSION "Rewritten OPX file")

    add_test(
        NAME opx.validate_rewritten_vector_sample
        COMMAND opx-validate
            "${CMAKE_CURRENT_BINARY_DIR}/sample-vector-rewritten.opx")
    set_tests_properties(opx.validate_rewritten_vector_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_vector
        DEPENDS opx.rewrite_vector_sample
        PASS_REGULAR_EXPRESSION "Valid OPX file")

    add_test(
        NAME opx.create_sample_survey
        COMMAND opx-create-sample --with-survey
            "${CMAKE_CURRENT_BINARY_DIR}/sample-survey.opx")
    set_tests_properties(opx.create_sample_survey PROPERTIES
        FIXTURES_SETUP opx_sample_survey
        PASS_REGULAR_EXPRESSION "Created sample OPX file")

    add_test(
        NAME opx.validate_survey_sample
        COMMAND opx-validate "${CMAKE_CURRENT_BINARY_DIR}/sample-survey.opx")
    set_tests_properties(opx.validate_survey_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_survey
        PASS_REGULAR_EXPRESSION "Valid OPX file")

    add_test(
        NAME opx.info_survey_sample
        COMMAND opx-info "${CMAKE_CURRENT_BINARY_DIR}/sample-survey.opx")
    set_tests_properties(opx.info_survey_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_survey
        PASS_REGULAR_EXPRESSION "survey\\[0\\]\\.control_point_count: 2")

    add_test(
        NAME opx.rewrite_survey_sample
        COMMAND opx-rewrite
            "${CMAKE_CURRENT_BINARY_DIR}/sample-survey.opx"
            "${CMAKE_CURRENT_BINARY_DIR}/sample-survey-rewritten.opx")
    set_tests_properties(opx.rewrite_survey_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_survey
        PASS_REGULAR_EXPRESSION "Rewritten OPX file")

    add_test(
        NAME opx.validate_rewritten_survey_sample
        COMMAND opx-validate
            "${CMAKE_CURRENT_BINARY_DIR}/sample-survey-rewritten.opx")
    set_tests_properties(opx.validate_rewritten_survey_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_survey
        DEPENDS opx.rewrite_survey_sample
        PASS_REGULAR_EXPRESSION "Valid OPX file")

    add_test(
        NAME opx.create_sample_grid
        COMMAND opx-create-sample --with-grid
            "${CMAKE_CURRENT_BINARY_DIR}/sample-grid.opx")
    set_tests_properties(opx.create_sample_grid PROPERTIES
        FIXTURES_SETUP opx_sample_grid
        PASS_REGULAR_EXPRESSION "Created sample OPX file")

    add_test(
        NAME opx.validate_grid_sample
        COMMAND opx-validate "${CMAKE_CURRENT_BINARY_DIR}/sample-grid.opx")
    set_tests_properties(opx.validate_grid_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_grid
        PASS_REGULAR_EXPRESSION "Valid OPX file")

    add_test(
        NAME opx.info_grid_sample
        COMMAND opx-info "${CMAKE_CURRENT_BINARY_DIR}/sample-grid.opx")
    set_tests_properties(opx.info_grid_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_grid
        PASS_REGULAR_EXPRESSION "grid_block\\[0\\]\\.grid\\[0\\]\\.type: GeoidHeightGrid")

    add_test(
        NAME opx.rewrite_grid_sample
        COMMAND opx-rewrite
            "${CMAKE_CURRENT_BINARY_DIR}/sample-grid.opx"
            "${CMAKE_CURRENT_BINARY_DIR}/sample-grid-rewritten.opx")
    set_tests_properties(opx.rewrite_grid_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_grid
        PASS_REGULAR_EXPRESSION "Rewritten OPX file")

    add_test(
        NAME opx.validate_rewritten_grid_sample
        COMMAND opx-validate
            "${CMAKE_CURRENT_BINARY_DIR}/sample-grid-rewritten.opx")
    set_tests_properties(opx.validate_rewritten_grid_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_grid
        DEPENDS opx.rewrite_grid_sample
        PASS_REGULAR_EXPRESSION "Valid OPX file")

    add_test(
        NAME opx.create_sample_geodetic_quality_sensor
        COMMAND opx-create-sample --with-point-tile
            --with-geodetic-metadata --with-quality
            --with-sensor-observations
            "${CMAKE_CURRENT_BINARY_DIR}/sample-geodetic-quality-sensor.opx")
    set_tests_properties(opx.create_sample_geodetic_quality_sensor PROPERTIES
        FIXTURES_SETUP opx_sample_geodetic_quality_sensor
        PASS_REGULAR_EXPRESSION "Created sample OPX file")

    add_test(
        NAME opx.validate_geodetic_quality_sensor_sample
        COMMAND opx-validate
            "${CMAKE_CURRENT_BINARY_DIR}/sample-geodetic-quality-sensor.opx")
    set_tests_properties(opx.validate_geodetic_quality_sensor_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_geodetic_quality_sensor
        PASS_REGULAR_EXPRESSION "Valid OPX file")

    add_test(
        NAME opx.info_geodetic_quality_sensor_sample
        COMMAND opx-info
            "${CMAKE_CURRENT_BINARY_DIR}/sample-geodetic-quality-sensor.opx")
    set_tests_properties(opx.info_geodetic_quality_sensor_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_geodetic_quality_sensor
        PASS_REGULAR_EXPRESSION "sensor_observation_block_count: 1")

    add_test(
        NAME opx.create_sample_webapi_full
        COMMAND opx-create-sample --with-point-tile --with-image
            --with-vector --with-survey --with-grid
            "${CMAKE_CURRENT_BINARY_DIR}/sample-webapi-full.opx")
    set_tests_properties(opx.create_sample_webapi_full PROPERTIES
        FIXTURES_SETUP opx_sample_webapi_full
        PASS_REGULAR_EXPRESSION "Created sample OPX file")

    add_test(
        NAME opx.export_webapi_sample
        COMMAND opx-export-webapi
            "${CMAKE_CURRENT_BINARY_DIR}/sample-webapi-full.opx"
            "${CMAKE_CURRENT_BINARY_DIR}/webapi-export"
            --bbox 0 5700000 0 2000 5702000 100)
    set_tests_properties(opx.export_webapi_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_webapi_full
        PASS_REGULAR_EXPRESSION
            "summary: images=1 vectors=1 control_points=2 grids=1")

    add_test(
        NAME opx.export_webapi_metadata_json
        COMMAND "${CMAKE_COMMAND}" -E cat
            "${CMAKE_CURRENT_BINARY_DIR}/webapi-export/metadata.json")
    set_tests_properties(opx.export_webapi_metadata_json PROPERTIES
        FIXTURES_REQUIRED opx_sample_webapi_full
        DEPENDS opx.export_webapi_sample
        PASS_REGULAR_EXPRESSION "\"project.name\"")

    add_test(
        NAME opx.export_webapi_images_json
        COMMAND "${CMAKE_COMMAND}" -E cat
            "${CMAKE_CURRENT_BINARY_DIR}/webapi-export/images.json")
    set_tests_properties(opx.export_webapi_images_json PROPERTIES
        FIXTURES_REQUIRED opx_sample_webapi_full
        DEPENDS opx.export_webapi_sample
        PASS_REGULAR_EXPRESSION "\"image_count\": 1")

    add_test(
        NAME opx.export_webapi_vectors_json
        COMMAND "${CMAKE_COMMAND}" -E cat
            "${CMAKE_CURRENT_BINARY_DIR}/webapi-export/vectors.json")
    set_tests_properties(opx.export_webapi_vectors_json PROPERTIES
        FIXTURES_REQUIRED opx_sample_webapi_full
        DEPENDS opx.export_webapi_sample
        PASS_REGULAR_EXPRESSION "\"vector_layer_count\": 1")

    add_test(
        NAME opx.export_webapi_control_points_json
        COMMAND "${CMAKE_COMMAND}" -E cat
            "${CMAKE_CURRENT_BINARY_DIR}/webapi-export/control_points.json")
    set_tests_properties(opx.export_webapi_control_points_json PROPERTIES
        FIXTURES_REQUIRED opx_sample_webapi_full
        DEPENDS opx.export_webapi_sample
        PASS_REGULAR_EXPRESSION "\"control_point_count\": 2")

    add_test(
        NAME opx.export_webapi_grids_json
        COMMAND "${CMAKE_COMMAND}" -E cat
            "${CMAKE_CURRENT_BINARY_DIR}/webapi-export/grids.json")
    set_tests_properties(opx.export_webapi_grids_json PROPERTIES
        FIXTURES_REQUIRED opx_sample_webapi_full
        DEPENDS opx.export_webapi_sample
        PASS_REGULAR_EXPRESSION "\"grid_count\": 1")

    add_test(
        NAME opx.create_sample_compressed
        COMMAND opx-create-sample --with-point-tile --compress-rle
            "${CMAKE_CURRENT_BINARY_DIR}/sample-compressed.opx")
    set_tests_properties(opx.create_sample_compressed PROPERTIES
        FIXTURES_SETUP opx_sample_compressed
        PASS_REGULAR_EXPRESSION "Created sample OPX file")

    add_test(
        NAME opx.validate_compressed_sample
        COMMAND opx-validate "${CMAKE_CURRENT_BINARY_DIR}/sample-compressed.opx")
    set_tests_properties(opx.validate_compressed_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_compressed
        PASS_REGULAR_EXPRESSION "Valid OPX file")

    add_test(
        NAME opx.info_compressed_sample
        COMMAND opx-info "${CMAKE_CURRENT_BINARY_DIR}/sample-compressed.opx")
    set_tests_properties(opx.info_compressed_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_compressed
        PASS_REGULAR_EXPRESSION "RleUInt8")

    add_test(
        NAME opx.dump_points_compressed_sample
        COMMAND opx-dump-points
            "${CMAKE_CURRENT_BINARY_DIR}/sample-compressed.opx"
            0 5700000 0 2000 5702000 100
            --attributes classification)
    set_tests_properties(opx.dump_points_compressed_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_compressed
        PASS_REGULAR_EXPRESSION "x,y,z,classification")

    if(OPX_ENABLE_ZSTD)
    add_test(
        NAME opx.create_sample_zstd
        COMMAND opx-create-sample --with-point-tile --compress-zstd
            "${CMAKE_CURRENT_BINARY_DIR}/sample-zstd.opx")
    set_tests_properties(opx.create_sample_zstd PROPERTIES
        FIXTURES_SETUP opx_sample_zstd
        PASS_REGULAR_EXPRESSION "Created sample OPX file")

    add_test(
        NAME opx.validate_zstd_sample
        COMMAND opx-validate "${CMAKE_CURRENT_BINARY_DIR}/sample-zstd.opx")
    set_tests_properties(opx.validate_zstd_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_zstd
        PASS_REGULAR_EXPRESSION "Valid OPX file")

    add_test(
        NAME opx.info_zstd_sample
        COMMAND opx-info "${CMAKE_CURRENT_BINARY_DIR}/sample-zstd.opx")
    set_tests_properties(opx.info_zstd_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_zstd
        PASS_REGULAR_EXPRESSION "Zstd")

    add_test(
        NAME opx.dump_points_zstd_sample
        COMMAND opx-dump-points
            "${CMAKE_CURRENT_BINARY_DIR}/sample-zstd.opx"
            0 5700000 0 2000 5702000 100
            --attributes classification,intensity)
    set_tests_properties(opx.dump_points_zstd_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_zstd
        PASS_REGULAR_EXPRESSION "x,y,z,classification,intensity")

    add_test(
        NAME opx.build_synthetic_zstd
        COMMAND opx-build-synthetic
            --output "${CMAKE_CURRENT_BINARY_DIR}/synthetic-zstd.opx"
            --points 96
            --tiles-per-axis 3
            --with-classification
            --with-intensity
            --compress-zstd)
    set_tests_properties(opx.build_synthetic_zstd PROPERTIES
        FIXTURES_SETUP opx_synthetic_zstd
        PASS_REGULAR_EXPRESSION "attribute_compression: Zstd")

    add_test(
        NAME opx.validate_synthetic_zstd
        COMMAND opx-validate
            "${CMAKE_CURRENT_BINARY_DIR}/synthetic-zstd.opx")
    set_tests_properties(opx.validate_synthetic_zstd PROPERTIES
        FIXTURES_REQUIRED opx_synthetic_zstd
        PASS_REGULAR_EXPRESSION "Valid OPX file")

    add_test(
        NAME opx.query_box_synthetic_zstd
        COMMAND opx-query-box
            "${CMAKE_CURRENT_BINARY_DIR}/synthetic-zstd.opx"
            0 0 0 3000000 3000000 3000000 --count-points)
    set_tests_properties(opx.query_box_synthetic_zstd PROPERTIES
        FIXTURES_REQUIRED opx_synthetic_zstd
        PASS_REGULAR_EXPRESSION "actual_point_count: 96")
    endif()

    add_test(
        NAME opx.create_sample_lod
        COMMAND opx-create-sample --with-point-tile --with-lod
            "${CMAKE_CURRENT_BINARY_DIR}/sample-lod.opx")
    set_tests_properties(opx.create_sample_lod PROPERTIES
        FIXTURES_SETUP opx_sample_lod
        PASS_REGULAR_EXPRESSION "Created sample OPX file")

    add_test(
        NAME opx.validate_lod_sample
        COMMAND opx-validate "${CMAKE_CURRENT_BINARY_DIR}/sample-lod.opx")
    set_tests_properties(opx.validate_lod_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_lod
        PASS_REGULAR_EXPRESSION "Valid OPX file")

    add_test(
        NAME opx.info_lod_sample
        COMMAND opx-info "${CMAKE_CURRENT_BINARY_DIR}/sample-lod.opx")
    set_tests_properties(opx.info_lod_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_lod
        PASS_REGULAR_EXPRESSION "lod_summary_block\\[0\\]\\.summary_count: 2")

    add_test(
        NAME opx.query_box_lod_sample
        COMMAND opx-query-box "${CMAKE_CURRENT_BINARY_DIR}/sample-lod.opx"
            0 5700000 0 2000 5702000 100 --count-points
            --lod coarse --lod-level 1)
    set_tests_properties(opx.query_box_lod_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_lod
        PASS_REGULAR_EXPRESSION "actual_point_count: 2")

    add_test(
        NAME opx.dump_points_lod_sample
        COMMAND opx-dump-points "${CMAKE_CURRENT_BINARY_DIR}/sample-lod.opx"
            0 5700000 0 2000 5702000 100
            --lod coarse --lod-level 2
            --attributes classification)
    set_tests_properties(opx.dump_points_lod_sample PROPERTIES
        FIXTURES_REQUIRED opx_sample_lod
        PASS_REGULAR_EXPRESSION "x,y,z,classification")

    add_test(
        NAME opx.validate_truncated
        COMMAND opx-validate "${CMAKE_CURRENT_BINARY_DIR}/truncated.opx")
    set_tests_properties(opx.validate_truncated PROPERTIES
        WILL_FAIL TRUE)

    add_test(
        NAME opx.build_synthetic
        COMMAND opx-build-synthetic
            --output "${CMAKE_CURRENT_BINARY_DIR}/synthetic.opx"
            --points 96
            --tiles-per-axis 3
            --with-rgb
            --with-intensity
            --with-classification)
    set_tests_properties(opx.build_synthetic PROPERTIES
        FIXTURES_SETUP opx_synthetic
        PASS_REGULAR_EXPRESSION "Created synthetic OPX file")

    add_test(
        NAME opx.build_synthetic_lod
        COMMAND opx-build-synthetic
            --output "${CMAKE_CURRENT_BINARY_DIR}/synthetic-lod.opx"
            --points 96
            --tiles-per-axis 3
            --with-classification
            --with-lod)
    set_tests_properties(opx.build_synthetic_lod PROPERTIES
        FIXTURES_SETUP opx_synthetic_lod
        PASS_REGULAR_EXPRESSION "lod_summaries:")

    add_test(
        NAME opx.validate_synthetic_lod
        COMMAND opx-validate "${CMAKE_CURRENT_BINARY_DIR}/synthetic-lod.opx")
    set_tests_properties(opx.validate_synthetic_lod PROPERTIES
        FIXTURES_REQUIRED opx_synthetic_lod
        PASS_REGULAR_EXPRESSION "Valid OPX file")

    add_test(
        NAME opx.query_box_synthetic_lod
        COMMAND opx-query-box "${CMAKE_CURRENT_BINARY_DIR}/synthetic-lod.opx"
            0 0 0 3000000 3000000 3000000
            --count-points --lod adaptive --max-points 40)
    set_tests_properties(opx.query_box_synthetic_lod PROPERTIES
        FIXTURES_REQUIRED opx_synthetic_lod
        PASS_REGULAR_EXPRESSION "lod_mode: adaptive")

    add_test(
        NAME opx.build_synthetic_octree
        COMMAND opx-build-synthetic
            --output "${CMAKE_CURRENT_BINARY_DIR}/synthetic-octree.opx"
            --points 96
            --tiles-per-axis 3
            --tiling octree
            --max-points-per-tile 8
            --max-octree-depth 6
            --with-classification
            --with-lod)
    set_tests_properties(opx.build_synthetic_octree PROPERTIES
        FIXTURES_SETUP opx_synthetic_octree
        PASS_REGULAR_EXPRESSION "tiling: octree")

    add_test(
        NAME opx.validate_synthetic_octree
        COMMAND opx-validate
            "${CMAKE_CURRENT_BINARY_DIR}/synthetic-octree.opx")
    set_tests_properties(opx.validate_synthetic_octree PROPERTIES
        FIXTURES_REQUIRED opx_synthetic_octree
        PASS_REGULAR_EXPRESSION "Valid OPX file")

    add_test(
        NAME opx.info_synthetic_octree
        COMMAND opx-info "${CMAKE_CURRENT_BINARY_DIR}/synthetic-octree.opx")
    set_tests_properties(opx.info_synthetic_octree PROPERTIES
        FIXTURES_REQUIRED opx_synthetic_octree
        PASS_REGULAR_EXPRESSION "spatial_index.max_node_point_count:")

    add_test(
        NAME opx.query_box_synthetic_octree
        COMMAND opx-query-box
            "${CMAKE_CURRENT_BINARY_DIR}/synthetic-octree.opx"
            0 0 0 3000000 3000000 3000000
            --count-points --lod adaptive --max-points 40)
    set_tests_properties(opx.query_box_synthetic_octree PROPERTIES
        FIXTURES_REQUIRED opx_synthetic_octree
        PASS_REGULAR_EXPRESSION "lod_mode: adaptive")

    add_test(
        NAME opx.build_synthetic_cloud
        COMMAND opx-build-synthetic
            --output "${CMAKE_CURRENT_BINARY_DIR}/synthetic-cloud.opx"
            --points 96
            --tiles-per-axis 3
            --layout cloud
            --with-classification
            --with-lod)
    set_tests_properties(opx.build_synthetic_cloud PROPERTIES
        FIXTURES_SETUP opx_synthetic_cloud
        PASS_REGULAR_EXPRESSION "layout: cloud")

    add_test(
        NAME opx.validate_synthetic_cloud
        COMMAND opx-validate
            "${CMAKE_CURRENT_BINARY_DIR}/synthetic-cloud.opx")
    set_tests_properties(opx.validate_synthetic_cloud PROPERTIES
        FIXTURES_REQUIRED opx_synthetic_cloud
        PASS_REGULAR_EXPRESSION "Valid OPX file")

    add_test(
        NAME opx.check_layout_synthetic_cloud
        COMMAND opx-check-layout
            "${CMAKE_CURRENT_BINARY_DIR}/synthetic-cloud.opx")
    set_tests_properties(opx.check_layout_synthetic_cloud PROPERTIES
        FIXTURES_REQUIRED opx_synthetic_cloud
        PASS_REGULAR_EXPRESSION "cloud_optimized: yes")

    if(WIN32)
        add_test(
            NAME opx.large_workflow_check_synthetic_cloud
            COMMAND powershell
                -NoProfile
                -ExecutionPolicy Bypass
                -File "${CMAKE_CURRENT_SOURCE_DIR}/scripts/run_large_opx_workflow_check.ps1"
                -OpxFile "${CMAKE_CURRENT_BINARY_DIR}/synthetic-cloud.opx"
                -BuildDir "${CMAKE_CURRENT_BINARY_DIR}"
                -OutputDir "${CMAKE_CURRENT_BINARY_DIR}/large-workflow-check"
                -StreamTiles 4
                -ViewerTileBudget 8
                -ViewerPointBudget 1000)
        set_tests_properties(opx.large_workflow_check_synthetic_cloud PROPERTIES
            FIXTURES_REQUIRED opx_synthetic_cloud
            PASS_REGULAR_EXPRESSION "Large OPX workflow check passed.")
    endif()

    add_test(
        NAME opx.validate_synthetic
        COMMAND opx-validate "${CMAKE_CURRENT_BINARY_DIR}/synthetic.opx")
    set_tests_properties(opx.validate_synthetic PROPERTIES
        FIXTURES_REQUIRED opx_synthetic
        PASS_REGULAR_EXPRESSION "Valid OPX file")

    add_test(
        NAME opx.info_synthetic
        COMMAND opx-info "${CMAKE_CURRENT_BINARY_DIR}/synthetic.opx")
    set_tests_properties(opx.info_synthetic PROPERTIES
        FIXTURES_REQUIRED opx_synthetic
        PASS_REGULAR_EXPRESSION "spatial_index.node_count:")

    add_test(
        NAME opx.info_synthetic_summary
        COMMAND opx-info --summary
            "${CMAKE_CURRENT_BINARY_DIR}/synthetic.opx")
    set_tests_properties(opx.info_synthetic_summary PROPERTIES
        FIXTURES_REQUIRED opx_synthetic
        PASS_REGULAR_EXPRESSION "point_tile_point_count:")

    add_test(
        NAME opx.query_box_synthetic
        COMMAND opx-query-box "${CMAKE_CURRENT_BINARY_DIR}/synthetic.opx"
            0 0 0 3000000 3000000 3000000 --count-points)
    set_tests_properties(opx.query_box_synthetic PROPERTIES
        FIXTURES_REQUIRED opx_synthetic
        PASS_REGULAR_EXPRESSION "actual_point_count: 96")

    add_test(
        NAME opx.query_box_synthetic_cached
        COMMAND opx-query-box "${CMAKE_CURRENT_BINARY_DIR}/synthetic.opx"
            0 0 0 3000000 3000000 3000000 --count-points
            --cache-bytes 4096)
    set_tests_properties(opx.query_box_synthetic_cached PROPERTIES
        FIXTURES_REQUIRED opx_synthetic
        PASS_REGULAR_EXPRESSION "cache_hits:")

    add_test(
        NAME opx.fetch_ranges_synthetic
        COMMAND opx-fetch-ranges "${CMAKE_CURRENT_BINARY_DIR}/synthetic.opx"
            --cache-bytes 4096 0:16 0:16)
    set_tests_properties(opx.fetch_ranges_synthetic PROPERTIES
        FIXTURES_REQUIRED opx_synthetic
        PASS_REGULAR_EXPRESSION "cache_hits: 1")

    add_test(
        NAME opx.dump_points_synthetic
        COMMAND opx-dump-points "${CMAKE_CURRENT_BINARY_DIR}/synthetic.opx"
            0 0 0 3000000 3000000 3000000
            --limit 1
            --attributes classification,intensity,red,green,blue)
    set_tests_properties(opx.dump_points_synthetic PROPERTIES
        FIXTURES_REQUIRED opx_synthetic
        PASS_REGULAR_EXPRESSION "x,y,z,classification,intensity,red,green,blue")

    add_test(
        NAME opx.rewrite_synthetic
        COMMAND opx-rewrite
            "${CMAKE_CURRENT_BINARY_DIR}/synthetic.opx"
            "${CMAKE_CURRENT_BINARY_DIR}/synthetic-rewritten.opx")
    set_tests_properties(opx.rewrite_synthetic PROPERTIES
        FIXTURES_REQUIRED opx_synthetic
        PASS_REGULAR_EXPRESSION "Rewritten OPX file")

    add_test(
        NAME opx.validate_rewritten_synthetic
        COMMAND opx-validate
            "${CMAKE_CURRENT_BINARY_DIR}/synthetic-rewritten.opx")
    set_tests_properties(opx.validate_rewritten_synthetic PROPERTIES
        FIXTURES_REQUIRED opx_synthetic
        DEPENDS opx.rewrite_synthetic
        PASS_REGULAR_EXPRESSION "Valid OPX file")

    add_test(
        NAME opx.release_create_full_sample
        COMMAND opx-create-sample --with-point-tile --with-image
            --with-vector --with-survey --with-grid --with-lod
            --with-transform --with-integrity --with-geodetic-metadata
            --with-quality --with-sensor-observations --compress-rle
            "${CMAKE_CURRENT_BINARY_DIR}/release-full.opx")
    set_tests_properties(opx.release_create_full_sample PROPERTIES
        FIXTURES_SETUP opx_release_full
        PASS_REGULAR_EXPRESSION "Created sample OPX file")

    add_test(
        NAME opx.release_validate_full_sample
        COMMAND opx-validate "${CMAKE_CURRENT_BINARY_DIR}/release-full.opx")
    set_tests_properties(opx.release_validate_full_sample PROPERTIES
        FIXTURES_REQUIRED opx_release_full
        PASS_REGULAR_EXPRESSION "Valid OPX file")

    add_test(
        NAME opx.release_query_full_sample
        COMMAND opx-query-box
            "${CMAKE_CURRENT_BINARY_DIR}/release-full.opx"
            0 5700000 0 2000 5702000 100
            --count-points --lod coarse --lod-level 1)
    set_tests_properties(opx.release_query_full_sample PROPERTIES
        FIXTURES_REQUIRED opx_release_full
        PASS_REGULAR_EXPRESSION "actual_point_count:")

    add_test(
        NAME opx.release_export_webapi
        COMMAND opx-export-webapi
            "${CMAKE_CURRENT_BINARY_DIR}/release-full.opx"
            "${CMAKE_CURRENT_BINARY_DIR}/release-webapi"
            --bbox 0 5700000 0 2000 5702000 100)
    set_tests_properties(opx.release_export_webapi PROPERTIES
        FIXTURES_REQUIRED opx_release_full
        PASS_REGULAR_EXPRESSION
            "summary: images=1 vectors=1 control_points=2 grids=1")

    add_test(
        NAME opx.release_info_transform_integrity
        COMMAND opx-info "${CMAKE_CURRENT_BINARY_DIR}/release-full.opx")
    set_tests_properties(opx.release_info_transform_integrity PROPERTIES
        FIXTURES_REQUIRED opx_release_full
        PASS_REGULAR_EXPRESSION
            "geodetic_metadata_block_count: 1")

    add_test(
        NAME opx.release_rewrite_full_sample
        COMMAND opx-rewrite
            "${CMAKE_CURRENT_BINARY_DIR}/release-full.opx"
            "${CMAKE_CURRENT_BINARY_DIR}/release-full-rewritten.opx")
    set_tests_properties(opx.release_rewrite_full_sample PROPERTIES
        FIXTURES_REQUIRED opx_release_full
        PASS_REGULAR_EXPRESSION "Rewritten OPX file")

    add_test(
        NAME opx.release_validate_rewritten_sample
        COMMAND opx-validate
            "${CMAKE_CURRENT_BINARY_DIR}/release-full-rewritten.opx")
    set_tests_properties(opx.release_validate_rewritten_sample PROPERTIES
        FIXTURES_REQUIRED opx_release_full
        DEPENDS opx.release_rewrite_full_sample
        PASS_REGULAR_EXPRESSION "Valid OPX file")

    add_test(
        NAME opx.release_las_generate
        COMMAND opx-test-las-smoke generate
            "${CMAKE_CURRENT_BINARY_DIR}/release-las-input.las")
    set_tests_properties(opx.release_las_generate PROPERTIES
        FIXTURES_SETUP opx_release_las_input
        PASS_REGULAR_EXPRESSION "Generated LAS smoke fixture")

    add_test(
        NAME opx.release_las_import
        COMMAND opx-import-las
            "${CMAKE_CURRENT_BINARY_DIR}/release-las-input.las"
            "${CMAKE_CURRENT_BINARY_DIR}/release-las.opx"
            --report "${CMAKE_CURRENT_BINARY_DIR}/release-las-import.json")
    set_tests_properties(opx.release_las_import PROPERTIES
        FIXTURES_REQUIRED opx_release_las_input
        FIXTURES_SETUP opx_release_las_opx
        PASS_REGULAR_EXPRESSION "points: 2")

    add_test(
        NAME opx.release_las_validate
        COMMAND opx-validate "${CMAKE_CURRENT_BINARY_DIR}/release-las.opx")
    set_tests_properties(opx.release_las_validate PROPERTIES
        FIXTURES_REQUIRED opx_release_las_opx
        PASS_REGULAR_EXPRESSION "Valid OPX file")

    add_test(
        NAME opx.release_las_export
        COMMAND opx-export-las
            "${CMAKE_CURRENT_BINARY_DIR}/release-las.opx"
            "${CMAKE_CURRENT_BINARY_DIR}/release-las-roundtrip.las"
            --write-wkt-vlr
            --report "${CMAKE_CURRENT_BINARY_DIR}/release-las-export.json")
    set_tests_properties(opx.release_las_export PROPERTIES
        FIXTURES_REQUIRED opx_release_las_opx
        FIXTURES_SETUP opx_release_las_roundtrip
        PASS_REGULAR_EXPRESSION "points: 2")

    add_test(
        NAME opx.release_las_verify
        COMMAND opx-test-las-smoke verify
            "${CMAKE_CURRENT_BINARY_DIR}/release-las-roundtrip.las"
            "${CMAKE_CURRENT_BINARY_DIR}/release-las-import.json"
            "${CMAKE_CURRENT_BINARY_DIR}/release-las-export.json")
    set_tests_properties(opx.release_las_verify PROPERTIES
        FIXTURES_REQUIRED opx_release_las_roundtrip
        DEPENDS opx.release_las_export
        PASS_REGULAR_EXPRESSION "Verified LAS smoke roundtrip")

    add_test(
        NAME opx.release_converter_las
        COMMAND opx-converter
            "${CMAKE_CURRENT_BINARY_DIR}/release-las-input.las"
            "${CMAKE_CURRENT_BINARY_DIR}/release-converter-las.opx"
            --preset exchange
            --validate
            --summary
            --report
            "${CMAKE_CURRENT_BINARY_DIR}/release-converter-las.json")
    set_tests_properties(opx.release_converter_las PROPERTIES
        FIXTURES_REQUIRED opx_release_las_input
        FIXTURES_SETUP opx_release_converter_las_opx
        PASS_REGULAR_EXPRESSION "conversion_status: ok")

    add_test(
        NAME opx.release_converter_las_validate
        COMMAND opx-validate
            "${CMAKE_CURRENT_BINARY_DIR}/release-converter-las.opx")
    set_tests_properties(opx.release_converter_las_validate PROPERTIES
        FIXTURES_REQUIRED opx_release_converter_las_opx
        PASS_REGULAR_EXPRESSION "Valid OPX file")

    add_test(
        NAME opx.release_converter_exchange_policy
        COMMAND "${CMAKE_COMMAND}"
            -DEXE=$<TARGET_FILE:opx-info>
            -DINPUT=${CMAKE_CURRENT_BINARY_DIR}/release-converter-las.opx
            "-DNEEDLES=lod_summary_block_count: 1;integrity_block_count: 0;compression: RleUInt8"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_opx_info_fields.cmake")
    set_tests_properties(opx.release_converter_exchange_policy PROPERTIES
        FIXTURES_REQUIRED opx_release_converter_las_opx)

    add_test(
        NAME opx.release_converter_archive_preset
        COMMAND opx-converter
            "${CMAKE_CURRENT_BINARY_DIR}/release-las-input.las"
            "${CMAKE_CURRENT_BINARY_DIR}/release-converter-archive.opx"
            --preset archive
            --validate
            --summary
            --report
            "${CMAKE_CURRENT_BINARY_DIR}/release-converter-archive.json")
    set_tests_properties(opx.release_converter_archive_preset PROPERTIES
        FIXTURES_REQUIRED opx_release_las_input
        FIXTURES_SETUP opx_release_converter_archive_opx
        PASS_REGULAR_EXPRESSION "conversion_status: ok")

    add_test(
        NAME opx.release_converter_archive_policy
        COMMAND "${CMAKE_COMMAND}"
            -DEXE=$<TARGET_FILE:opx-info>
            -DINPUT=${CMAKE_CURRENT_BINARY_DIR}/release-converter-archive.opx
            "-DNEEDLES=lod_summary_block_count: 0;integrity_block_count: 1;compression: None"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_opx_info_fields.cmake")
    set_tests_properties(opx.release_converter_archive_policy PROPERTIES
        FIXTURES_REQUIRED opx_release_converter_archive_opx)

    add_test(
        NAME opx.release_converter_archive_validate
        COMMAND opx-validate
            "${CMAKE_CURRENT_BINARY_DIR}/release-converter-archive.opx")
    set_tests_properties(opx.release_converter_archive_validate PROPERTIES
        FIXTURES_REQUIRED opx_release_converter_archive_opx
        PASS_REGULAR_EXPRESSION "Valid OPX file")

    add_test(
        NAME opx.release_converter_viewer_preset
        COMMAND opx-converter
            "${CMAKE_CURRENT_BINARY_DIR}/release-las-input.las"
            "${CMAKE_CURRENT_BINARY_DIR}/release-converter-viewer.opx"
            --preset viewer
            --validate
            --summary
            --report
            "${CMAKE_CURRENT_BINARY_DIR}/release-converter-viewer.json")
    set_tests_properties(opx.release_converter_viewer_preset PROPERTIES
        FIXTURES_REQUIRED opx_release_las_input
        FIXTURES_SETUP opx_release_converter_viewer_opx
        PASS_REGULAR_EXPRESSION "conversion_status: ok")

    add_test(
        NAME opx.release_converter_viewer_report_large_fields
        COMMAND "${CMAKE_COMMAND}"
            -DINPUT=${CMAKE_CURRENT_BINARY_DIR}/release-converter-viewer.json
            "-DNEEDLES=output_commit_status;largest_tile_payload_bytes;largest_tile_point_count;average_tile_point_count;viewer_overview_tile_budget;viewer_overview_payload_budget_bytes;viewer_selected_overview_tiles;viewer_selected_overview_source_points;viewer_selected_overview_payload_bytes;viewer_overview_sample_stride;viewer_estimated_overview_points;point_count_status;points_per_second;input_file_size;input_mib_per_second;output_mib_per_second;point_tile_payload_mib_per_second"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_file_contains.cmake")
    set_tests_properties(opx.release_converter_viewer_report_large_fields
        PROPERTIES
        DEPENDS opx.release_converter_viewer_preset)

    add_test(
        NAME opx.release_viewer_ready_layout
        COMMAND opx-check-layout
            --profile viewer
            "${CMAKE_CURRENT_BINARY_DIR}/release-converter-viewer.opx")
    set_tests_properties(opx.release_viewer_ready_layout PROPERTIES
        FIXTURES_REQUIRED opx_release_converter_viewer_opx
        PASS_REGULAR_EXPRESSION "viewer_ready: yes")

    add_test(
        NAME opx.release_benchmark
        COMMAND opx-benchmark
            --stream-tiles 2
            --json "${CMAKE_CURRENT_BINARY_DIR}/release-benchmark.json"
            "${CMAKE_CURRENT_BINARY_DIR}/release-converter-viewer.opx")
    set_tests_properties(opx.release_benchmark PROPERTIES
        FIXTURES_REQUIRED opx_release_converter_viewer_opx
        PASS_REGULAR_EXPRESSION "streamed_tile_count:")

    add_test(
        NAME opx.release_benchmark_json_large_container_fields
        COMMAND "${CMAKE_COMMAND}"
            -DINPUT=${CMAKE_CURRENT_BINARY_DIR}/release-benchmark.json
            "-DNEEDLES=largest_block_payload_size;lod_summary_block_count;lod_summary_payload_bytes;largest_lod_summary_payload_bytes;lod_summary_status;largest_point_tile_payload_bytes;largest_point_tile_point_count;point_tile_payload_bytes;average_point_tile_payload_bytes;int32_position_tile_count;int64_position_tile_count;position_stream_uncompressed_bytes;position_stream_int64_baseline_bytes;position_stream_bytes_saved_vs_int64;estimated_viewer_decoded_stream_bytes;estimated_viewer_gpu_buffer_bytes;estimated_viewer_memory_bytes;viewer_payload_budget_bytes;selected_viewer_overview_tiles;selected_viewer_overview_source_points;selected_viewer_overview_payload_bytes;estimated_viewer_overview_sample_stride;estimated_viewer_overview_point_count;estimated_viewer_overview_decoded_stream_bytes;estimated_viewer_overview_gpu_buffer_bytes;estimated_viewer_overview_memory_bytes;point_tile_compression_ratio;streamed_payload_bytes;stream_payload_mib_per_second;stream_points_per_second"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_file_contains.cmake")
    set_tests_properties(opx.release_benchmark_json_large_container_fields
        PROPERTIES
        DEPENDS opx.release_benchmark)

    add_test(
        NAME opx.release_viewer_layout_oversized_tile_warning
        COMMAND "${CMAKE_COMMAND}"
            -DEXE=$<TARGET_FILE:opx-check-layout>
            -DINPUT=${CMAKE_CURRENT_BINARY_DIR}/release-converter-viewer.opx
            -DOPX_VIEWER_MAX_TILE_PAYLOAD_BYTES=1
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_viewer_layout_warning.cmake")
    set_tests_properties(opx.release_viewer_layout_oversized_tile_warning
        PROPERTIES
        FIXTURES_REQUIRED opx_release_converter_viewer_opx
        PASS_REGULAR_EXPRESSION "PointTile payload exceeds the recommended viewer tile size")

    add_test(
        NAME opx.release_viewer_layout_startup_block_warning
        COMMAND "${CMAKE_COMMAND}"
            -DEXE=$<TARGET_FILE:opx-check-layout>
            -DINPUT=${CMAKE_CURRENT_BINARY_DIR}/release-converter-viewer.opx
            -DOPX_VIEWER_MAX_STARTUP_BLOCK_BYTES=1
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_viewer_startup_warning.cmake")
    set_tests_properties(opx.release_viewer_layout_startup_block_warning
        PROPERTIES
        FIXTURES_REQUIRED opx_release_converter_viewer_opx
        PASS_REGULAR_EXPRESSION "Viewer startup block exceeds the recommended viewer startup size")

    add_test(
        NAME opx.release_converter_inspect_las
        COMMAND opx-converter --inspect
            "${CMAKE_CURRENT_BINARY_DIR}/release-las-input.las")
    set_tests_properties(opx.release_converter_inspect_las PROPERTIES
        FIXTURES_REQUIRED opx_release_las_input
        PASS_REGULAR_EXPRESSION "format: LAS")

    foreach(opx_pc_format IN ITEMS xyz csv pts ptx ply)
        add_test(
            NAME "opx.release_pointcloud_${opx_pc_format}_generate"
            COMMAND opx-test-pointcloud-import generate
                "${opx_pc_format}"
                "${CMAKE_CURRENT_BINARY_DIR}/release-${opx_pc_format}.${opx_pc_format}")
        set_tests_properties(
            "opx.release_pointcloud_${opx_pc_format}_generate" PROPERTIES
            FIXTURES_SETUP "opx_release_${opx_pc_format}_input"
            PASS_REGULAR_EXPRESSION "Generated point cloud fixture")

        add_test(
            NAME "opx.release_pointcloud_${opx_pc_format}_import"
            COMMAND opx-import-pointcloud
                "${CMAKE_CURRENT_BINARY_DIR}/release-${opx_pc_format}.${opx_pc_format}"
                "${CMAKE_CURRENT_BINARY_DIR}/release-${opx_pc_format}.opx"
                --format "${opx_pc_format}"
                --report
                "${CMAKE_CURRENT_BINARY_DIR}/release-${opx_pc_format}-import.json")
        set_tests_properties(
            "opx.release_pointcloud_${opx_pc_format}_import" PROPERTIES
            FIXTURES_REQUIRED "opx_release_${opx_pc_format}_input"
            FIXTURES_SETUP "opx_release_${opx_pc_format}_opx"
            PASS_REGULAR_EXPRESSION "points:")

        add_test(
            NAME "opx.release_pointcloud_${opx_pc_format}_validate"
            COMMAND opx-validate
                "${CMAKE_CURRENT_BINARY_DIR}/release-${opx_pc_format}.opx")
        set_tests_properties(
            "opx.release_pointcloud_${opx_pc_format}_validate" PROPERTIES
            FIXTURES_REQUIRED "opx_release_${opx_pc_format}_opx"
            PASS_REGULAR_EXPRESSION "Valid OPX file")
    endforeach()

    add_test(
        NAME opx.release_converter_pts
        COMMAND opx-converter
            "${CMAKE_CURRENT_BINARY_DIR}/release-pts.pts"
            "${CMAKE_CURRENT_BINARY_DIR}/release-converter-pts.opx"
            --validate
            --summary
            --compression rle
            --with-lod)
    set_tests_properties(opx.release_converter_pts PROPERTIES
        FIXTURES_REQUIRED opx_release_pts_input
        FIXTURES_SETUP opx_release_converter_pts_opx
        PASS_REGULAR_EXPRESSION "conversion_status: ok")

    add_test(
        NAME opx.release_converter_pts_validate
        COMMAND opx-validate
            "${CMAKE_CURRENT_BINARY_DIR}/release-converter-pts.opx")
    set_tests_properties(opx.release_converter_pts_validate PROPERTIES
        FIXTURES_REQUIRED opx_release_converter_pts_opx
        PASS_REGULAR_EXPRESSION "Valid OPX file")

    add_test(
        NAME opx.release_converter_batch_prepare
        COMMAND ${CMAKE_COMMAND} -E make_directory
            "${CMAKE_CURRENT_BINARY_DIR}/release-converter-batch-input")
    set_tests_properties(opx.release_converter_batch_prepare PROPERTIES
        FIXTURES_SETUP opx_release_converter_batch_dir)

    add_test(
        NAME opx.release_converter_batch_copy_pts
        COMMAND ${CMAKE_COMMAND} -E copy
            "${CMAKE_CURRENT_BINARY_DIR}/release-pts.pts"
            "${CMAKE_CURRENT_BINARY_DIR}/release-converter-batch-input/scan1.pts")
    set_tests_properties(opx.release_converter_batch_copy_pts PROPERTIES
        FIXTURES_REQUIRED "opx_release_converter_batch_dir;opx_release_pts_input"
        FIXTURES_SETUP opx_release_converter_batch_input)

    add_test(
        NAME opx.release_converter_batch
        COMMAND opx-converter
            "${CMAKE_CURRENT_BINARY_DIR}/release-converter-batch-input"
            "${CMAKE_CURRENT_BINARY_DIR}/release-converter-batch-output"
            --validate
            --report
            "${CMAKE_CURRENT_BINARY_DIR}/release-converter-batch-summary.json")
    set_tests_properties(opx.release_converter_batch PROPERTIES
        FIXTURES_REQUIRED opx_release_converter_batch_input
        FIXTURES_SETUP opx_release_converter_batch_output
        PASS_REGULAR_EXPRESSION "converted_jobs: 1")

    add_test(
        NAME opx.release_pointcloud_ply_binary_generate
        COMMAND opx-test-pointcloud-import generate ply-binary-le
            "${CMAKE_CURRENT_BINARY_DIR}/release-ply-binary.ply")
    set_tests_properties(opx.release_pointcloud_ply_binary_generate PROPERTIES
        FIXTURES_SETUP opx_release_ply_binary_input
        PASS_REGULAR_EXPRESSION "Generated point cloud fixture")

    add_test(
        NAME opx.release_pointcloud_ply_binary_import
        COMMAND opx-import-pointcloud
            "${CMAKE_CURRENT_BINARY_DIR}/release-ply-binary.ply"
            "${CMAKE_CURRENT_BINARY_DIR}/release-ply-binary.opx"
            --format ply
            --report
            "${CMAKE_CURRENT_BINARY_DIR}/release-ply-binary-import.json")
    set_tests_properties(opx.release_pointcloud_ply_binary_import PROPERTIES
        FIXTURES_REQUIRED opx_release_ply_binary_input
        FIXTURES_SETUP opx_release_ply_binary_opx
        PASS_REGULAR_EXPRESSION "points:")

    add_test(
        NAME opx.release_pointcloud_ply_binary_validate
        COMMAND opx-validate
            "${CMAKE_CURRENT_BINARY_DIR}/release-ply-binary.opx")
    set_tests_properties(opx.release_pointcloud_ply_binary_validate PROPERTIES
        FIXTURES_REQUIRED opx_release_ply_binary_opx
        PASS_REGULAR_EXPRESSION "Valid OPX file")

    add_test(
        NAME opx.release_converter_large_csv_generate
        COMMAND opx-test-pointcloud-import generate csv-large
            "${CMAKE_CURRENT_BINARY_DIR}/release-large.csv"
            100000)
    set_tests_properties(opx.release_converter_large_csv_generate PROPERTIES
        FIXTURES_SETUP opx_release_large_csv_input
        PASS_REGULAR_EXPRESSION "Generated point cloud fixture")

    add_test(
        NAME opx.release_converter_large_csv
        COMMAND opx-converter
            "${CMAKE_CURRENT_BINARY_DIR}/release-large.csv"
            "${CMAKE_CURRENT_BINARY_DIR}/release-large.opx"
            --preset viewer
            --max-points-per-tile 10000
            --chunk-size 25000
            --validate
            --report
            "${CMAKE_CURRENT_BINARY_DIR}/release-large.json")
    set_tests_properties(opx.release_converter_large_csv PROPERTIES
        FIXTURES_REQUIRED opx_release_large_csv_input
        FIXTURES_SETUP opx_release_large_csv_opx
        PASS_REGULAR_EXPRESSION "points: 100000")

    add_test(
        NAME opx.release_converter_large_csv_validate
        COMMAND opx-validate
            "${CMAKE_CURRENT_BINARY_DIR}/release-large.opx")
    set_tests_properties(opx.release_converter_large_csv_validate PROPERTIES
        FIXTURES_REQUIRED opx_release_large_csv_opx
        PASS_REGULAR_EXPRESSION "Valid OPX file")

    add_test(
        NAME opx.release_converter_large_csv_report
        COMMAND "${CMAKE_COMMAND}"
            -DINPUT=${CMAKE_CURRENT_BINARY_DIR}/release-large.json
            "-DNEEDLES=\"point_count\":100000;\"point_count_status\":\"matched\";\"tile_strategy\":\"external_spatial_grid\";\"viewer_ready\":true;\"validation_result\":\"valid\";\"import_seconds\":;\"output_analysis_seconds\":;\"validation_seconds\":;\"output_commit_seconds\":;\"progress_update_count\":;\"incremental_report_write_count\":"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_file_contains.cmake")
    set_tests_properties(opx.release_converter_large_csv_report PROPERTIES
        FIXTURES_REQUIRED opx_release_large_csv_opx)

    add_test(
        NAME opx.release_e57_unsupported_generate
        COMMAND opx-test-pointcloud-import generate e57
            "${CMAKE_CURRENT_BINARY_DIR}/release-unsupported.e57")
    set_tests_properties(opx.release_e57_unsupported_generate PROPERTIES
        FIXTURES_SETUP opx_release_e57_input
        PASS_REGULAR_EXPRESSION "Generated point cloud fixture")

    add_test(
        NAME opx.release_e57_unsupported
        COMMAND opx-import-pointcloud
            "${CMAKE_CURRENT_BINARY_DIR}/release-unsupported.e57"
            "${CMAKE_CURRENT_BINARY_DIR}/release-unsupported-e57.opx")
    set_tests_properties(opx.release_e57_unsupported PROPERTIES
        FIXTURES_REQUIRED opx_release_e57_input
        WILL_FAIL TRUE)

    if(OPX_ENABLE_E57)
        if(OPX_E57_TEST_FILE)
            if(NOT EXISTS "${OPX_E57_TEST_FILE}")
                message(FATAL_ERROR
                    "OPX_E57_TEST_FILE does not exist: ${OPX_E57_TEST_FILE}")
            endif()
            add_test(
                NAME opx.release_e57_fixture_import
                COMMAND opx-import-pointcloud
                    "${OPX_E57_TEST_FILE}"
                    "${CMAKE_CURRENT_BINARY_DIR}/release-e57-fixture.opx"
                    --format e57
                    --report
                    "${CMAKE_CURRENT_BINARY_DIR}/release-e57-fixture-import.json")
            set_tests_properties(opx.release_e57_fixture_import PROPERTIES
                FIXTURES_SETUP opx_release_e57_fixture_opx
                PASS_REGULAR_EXPRESSION "detected_format: E57")

            add_test(
                NAME opx.release_e57_fixture_validate
                COMMAND opx-validate
                    "${CMAKE_CURRENT_BINARY_DIR}/release-e57-fixture.opx")
            set_tests_properties(opx.release_e57_fixture_validate PROPERTIES
                FIXTURES_REQUIRED opx_release_e57_fixture_opx
                PASS_REGULAR_EXPRESSION "Valid OPX file")

            add_test(
                NAME opx.release_e57_fixture_info
                COMMAND opx-info
                    "${CMAKE_CURRENT_BINARY_DIR}/release-e57-fixture.opx")
            set_tests_properties(opx.release_e57_fixture_info PROPERTIES
                FIXTURES_REQUIRED opx_release_e57_fixture_opx
                PASS_REGULAR_EXPRESSION "point_tile.point_count:")

            add_test(
                NAME opx.release_e57_fixture_report
                COMMAND ${CMAKE_COMMAND} -E cat
                    "${CMAKE_CURRENT_BINARY_DIR}/release-e57-fixture-import.json")
            set_tests_properties(opx.release_e57_fixture_report PROPERTIES
                FIXTURES_REQUIRED opx_release_e57_fixture_opx
                PASS_REGULAR_EXPRESSION "\"scan_count\"")

            add_test(
                NAME opx.release_e57_fixture_temp_cleanup
                COMMAND ${CMAKE_COMMAND}
                    "-DCHECK_PATHS=${CMAKE_CURRENT_BINARY_DIR}/release-e57-fixture.opx.e57-chunks.tmp"
                    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_paths_absent.cmake")
            set_tests_properties(
                opx.release_e57_fixture_temp_cleanup PROPERTIES
                FIXTURES_REQUIRED opx_release_e57_fixture_opx)

            if(OPX_E57_EXPECTED_POINTS)
                add_test(
                    NAME opx.release_e57_fixture_expected_points
                    COMMAND ${CMAKE_COMMAND} -E cat
                        "${CMAKE_CURRENT_BINARY_DIR}/release-e57-fixture-import.json")
                set_tests_properties(
                    opx.release_e57_fixture_expected_points PROPERTIES
                    FIXTURES_REQUIRED opx_release_e57_fixture_opx
                    PASS_REGULAR_EXPRESSION
                        "\"point_count\":${OPX_E57_EXPECTED_POINTS}")
            endif()

            if(OPX_E57_EXPECTED_SCANS)
                add_test(
                    NAME opx.release_e57_fixture_expected_scans
                    COMMAND ${CMAKE_COMMAND} -E cat
                        "${CMAKE_CURRENT_BINARY_DIR}/release-e57-fixture-import.json")
                set_tests_properties(
                    opx.release_e57_fixture_expected_scans PROPERTIES
                    FIXTURES_REQUIRED opx_release_e57_fixture_opx
                    PASS_REGULAR_EXPRESSION
                        "\"scan_count\":${OPX_E57_EXPECTED_SCANS}")
            endif()

            add_test(
                NAME opx.release_converter_e57_fixture
                COMMAND opx-converter
                    "${OPX_E57_TEST_FILE}"
                    "${CMAKE_CURRENT_BINARY_DIR}/release-converter-e57.opx"
                    --format e57
                    --preset viewer
                    --validate
                    --report
                    "${CMAKE_CURRENT_BINARY_DIR}/release-converter-e57.json")
            set_tests_properties(opx.release_converter_e57_fixture PROPERTIES
                FIXTURES_SETUP opx_release_converter_e57_opx
                PASS_REGULAR_EXPRESSION "conversion_status: ok")

            add_test(
                NAME opx.release_converter_e57_fixture_temp_cleanup
                COMMAND ${CMAKE_COMMAND}
                    "-DCHECK_PATHS=${CMAKE_CURRENT_BINARY_DIR}/release-converter-e57.opx.e57-chunks.tmp"
                    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_paths_absent.cmake")
            set_tests_properties(
                opx.release_converter_e57_fixture_temp_cleanup PROPERTIES
                FIXTURES_REQUIRED opx_release_converter_e57_opx)

            add_test(
                NAME opx.release_converter_e57_fixture_report_viewer_ready
                COMMAND ${CMAKE_COMMAND} -E cat
                    "${CMAKE_CURRENT_BINARY_DIR}/release-converter-e57.json")
            set_tests_properties(
                opx.release_converter_e57_fixture_report_viewer_ready
                PROPERTIES
                FIXTURES_REQUIRED opx_release_converter_e57_opx
                PASS_REGULAR_EXPRESSION
                    "\"viewer_ready\":true")

            add_test(
                NAME opx.release_converter_e57_fixture_report_lod_compact
                COMMAND ${CMAKE_COMMAND} -E cat
                    "${CMAKE_CURRENT_BINARY_DIR}/release-converter-e57.json")
            set_tests_properties(
                opx.release_converter_e57_fixture_report_lod_compact
                PROPERTIES
                FIXTURES_REQUIRED opx_release_converter_e57_opx
                PASS_REGULAR_EXPRESSION
                    "\"lod_summary_status\":\"compact\"")

            add_test(
                NAME opx.release_converter_e57_fixture_inspect
                COMMAND opx-converter --inspect --preset viewer --summary
                    "${OPX_E57_TEST_FILE}")
            set_tests_properties(
                opx.release_converter_e57_fixture_inspect PROPERTIES
                PASS_REGULAR_EXPRESSION "declared_points:")
        else()
            message(STATUS
                "OPX E57 fixture test: skipped (set OPX_E57_TEST_FILE to a "
                "small .e57 file to run dependency-backed import validation)")
        endif()
    endif()

    add_test(
        NAME opx.release_laz_unsupported_generate
        COMMAND opx-test-pointcloud-import generate laz
            "${CMAKE_CURRENT_BINARY_DIR}/release-unsupported.laz")
    set_tests_properties(opx.release_laz_unsupported_generate PROPERTIES
        FIXTURES_SETUP opx_release_laz_input
        PASS_REGULAR_EXPRESSION "Generated point cloud fixture")

    add_test(
        NAME opx.release_converter_inspect_laz
        COMMAND opx-converter --inspect --summary
            "${CMAKE_CURRENT_BINARY_DIR}/release-unsupported.laz")
    set_tests_properties(opx.release_converter_inspect_laz PROPERTIES
        FIXTURES_REQUIRED opx_release_laz_input
        PASS_REGULAR_EXPRESSION "declared_points: 100000000")

    add_test(
        NAME opx.release_converter_inspect_laz_memory_guard
        COMMAND opx-converter --inspect --summary
            --max-memory-mb 1
            --report
            "${CMAKE_CURRENT_BINARY_DIR}/release-laz-inspect-report.json"
            "${CMAKE_CURRENT_BINARY_DIR}/release-unsupported.laz")
    set_tests_properties(opx.release_converter_inspect_laz_memory_guard
        PROPERTIES
        FIXTURES_REQUIRED opx_release_laz_input
        PASS_REGULAR_EXPRESSION "estimated_import_memory_bytes:")

    add_test(
        NAME opx.release_converter_inspect_laz_memory_guard_report
        COMMAND "${CMAKE_COMMAND}" -E cat
            "${CMAKE_CURRENT_BINARY_DIR}/release-laz-inspect-report.json")
    set_tests_properties(
        opx.release_converter_inspect_laz_memory_guard_report PROPERTIES
        DEPENDS opx.release_converter_inspect_laz_memory_guard
        PASS_REGULAR_EXPRESSION "exceeds --max-memory-mb")

    add_test(
        NAME opx.release_laz_unsupported
        COMMAND opx-import-pointcloud
            "${CMAKE_CURRENT_BINARY_DIR}/release-unsupported.laz"
            "${CMAKE_CURRENT_BINARY_DIR}/release-unsupported-laz.opx")
    set_tests_properties(opx.release_laz_unsupported PROPERTIES
        FIXTURES_REQUIRED opx_release_laz_input
        WILL_FAIL TRUE)

    add_test(
        NAME opx.release_import_pointcloud_laz_memory_guard
        COMMAND opx-import-pointcloud
            "${CMAKE_CURRENT_BINARY_DIR}/release-unsupported.laz"
            "${CMAKE_CURRENT_BINARY_DIR}/release-unsupported-laz-guard.opx"
            --max-memory-mb 1
            --report
            "${CMAKE_CURRENT_BINARY_DIR}/release-laz-import-memory-report.json")
    set_tests_properties(opx.release_import_pointcloud_laz_memory_guard
        PROPERTIES
        FIXTURES_REQUIRED opx_release_laz_input
        WILL_FAIL TRUE)

    add_test(
        NAME opx.release_import_pointcloud_laz_memory_guard_report
        COMMAND "${CMAKE_COMMAND}" -E cat
            "${CMAKE_CURRENT_BINARY_DIR}/release-laz-import-memory-report.json")
    set_tests_properties(
        opx.release_import_pointcloud_laz_memory_guard_report PROPERTIES
        DEPENDS opx.release_import_pointcloud_laz_memory_guard
        PASS_REGULAR_EXPRESSION "estimated_import_memory_bytes")

    if(OPX_ENABLE_LAZ)
        if(OPX_LAZ_TEST_FILE)
            if(NOT EXISTS "${OPX_LAZ_TEST_FILE}")
                message(FATAL_ERROR
                    "OPX_LAZ_TEST_FILE does not exist: ${OPX_LAZ_TEST_FILE}")
            endif()
            add_test(
                NAME opx.release_laz_fixture_import
                COMMAND opx-import-pointcloud
                    "${OPX_LAZ_TEST_FILE}"
                    "${CMAKE_CURRENT_BINARY_DIR}/release-laz-fixture.opx"
                    --format laz
                    --chunk-size 10000
                    --max-memory-mb 8
                    --report
                    "${CMAKE_CURRENT_BINARY_DIR}/release-laz-fixture-import.json")
            set_tests_properties(opx.release_laz_fixture_import PROPERTIES
                FIXTURES_SETUP opx_release_laz_fixture_opx
                PASS_REGULAR_EXPRESSION "detected_format: LAZ")

            add_test(
                NAME opx.release_laz_fixture_validate
                COMMAND opx-validate
                    "${CMAKE_CURRENT_BINARY_DIR}/release-laz-fixture.opx")
            set_tests_properties(opx.release_laz_fixture_validate PROPERTIES
                FIXTURES_REQUIRED opx_release_laz_fixture_opx
                PASS_REGULAR_EXPRESSION "Valid OPX file")

            add_test(
                NAME opx.release_laz_fixture_report_streaming
                COMMAND "${CMAKE_COMMAND}" -E cat
                    "${CMAKE_CURRENT_BINARY_DIR}/release-laz-fixture-import.json")
            set_tests_properties(opx.release_laz_fixture_report_streaming
                PROPERTIES
                DEPENDS opx.release_laz_fixture_import
                PASS_REGULAR_EXPRESSION
                    "LAZ chunked staged PointTiles")

            add_test(
                NAME opx.release_laz_fixture_report_chunks
                COMMAND "${CMAKE_COMMAND}" -E cat
                    "${CMAKE_CURRENT_BINARY_DIR}/release-laz-fixture-import.json")
            set_tests_properties(opx.release_laz_fixture_report_chunks
                PROPERTIES
                DEPENDS opx.release_laz_fixture_import
                PASS_REGULAR_EXPRESSION
                    "\"point_tile_chunk_count\":[1-9][0-9]*")

            add_test(
                NAME opx.release_laz_fixture_info_chunks
                COMMAND opx-info
                    "${CMAKE_CURRENT_BINARY_DIR}/release-laz-fixture.opx"
                    --summary)
            set_tests_properties(opx.release_laz_fixture_info_chunks
                PROPERTIES
                FIXTURES_REQUIRED opx_release_laz_fixture_opx
                PASS_REGULAR_EXPRESSION "point_tile_count: [1-9][0-9]*")

            add_test(
                NAME opx.release_laz_fixture_spatial_import
                COMMAND opx-import-pointcloud
                    "${OPX_LAZ_TEST_FILE}"
                    "${CMAKE_CURRENT_BINARY_DIR}/release-laz-spatial.opx"
                    --format laz
                    --chunk-size 10000
                    --tiling fixed-grid
                    --tiles-per-axis 2
                    --report
                    "${CMAKE_CURRENT_BINARY_DIR}/release-laz-spatial.json")
            set_tests_properties(opx.release_laz_fixture_spatial_import
                PROPERTIES
                FIXTURES_SETUP opx_release_laz_spatial_opx
                PASS_REGULAR_EXPRESSION "detected_format: LAZ")

            add_test(
                NAME opx.release_laz_fixture_spatial_validate
                COMMAND opx-validate
                    "${CMAKE_CURRENT_BINARY_DIR}/release-laz-spatial.opx")
            set_tests_properties(opx.release_laz_fixture_spatial_validate
                PROPERTIES
                FIXTURES_REQUIRED opx_release_laz_spatial_opx
                PASS_REGULAR_EXPRESSION "Valid OPX file")

            add_test(
                NAME opx.release_laz_fixture_spatial_report
                COMMAND "${CMAKE_COMMAND}" -E cat
                    "${CMAKE_CURRENT_BINARY_DIR}/release-laz-spatial.json")
            set_tests_properties(opx.release_laz_fixture_spatial_report
                PROPERTIES
                DEPENDS opx.release_laz_fixture_spatial_import
                PASS_REGULAR_EXPRESSION
                    "\"tile_strategy\":\"external_spatial_grid\"")

            add_test(
                NAME opx.release_laz_fixture_spatial_counts
                COMMAND "${CMAKE_COMMAND}" -E cat
                    "${CMAKE_CURRENT_BINARY_DIR}/release-laz-spatial.json")
            set_tests_properties(opx.release_laz_fixture_spatial_counts
                PROPERTIES
                DEPENDS opx.release_laz_fixture_spatial_import
                PASS_REGULAR_EXPRESSION
                    "\"spatial_grid_non_empty_cells\":[1-9][0-9]*")
        else()
            message(STATUS
                "OPX LAZ fixture test: skipped (set OPX_LAZ_TEST_FILE to a "
                "small .laz file to run dependency-backed import validation)")
        endif()
    endif()
    endif()

    set(OPX_TEST_INSTALL_PREFIX
        "${CMAKE_CURRENT_BINARY_DIR}/package-install")
    set(OPX_TEST_CONSUMER_BUILD_DIR
        "${CMAKE_CURRENT_BINARY_DIR}/package-consumer")
    set(OPX_TEST_CONSUMER_PREFIX_PATH "${OPX_TEST_INSTALL_PREFIX}")
    if(CMAKE_PREFIX_PATH)
        list(APPEND OPX_TEST_CONSUMER_PREFIX_PATH ${CMAKE_PREFIX_PATH})
    endif()
    list(JOIN OPX_TEST_CONSUMER_PREFIX_PATH "\\;"
        OPX_TEST_CONSUMER_PREFIX_PATH_ARG)
    set(OPX_TEST_CONSUMER_CONFIGURE_COMMAND
        "${CMAKE_COMMAND}"
        -S "${CMAKE_CURRENT_SOURCE_DIR}/tests/cmake_package_consumer"
        -B "${OPX_TEST_CONSUMER_BUILD_DIR}"
        "-DCMAKE_PREFIX_PATH=${OPX_TEST_CONSUMER_PREFIX_PATH_ARG}"
        "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}")
    if(CMAKE_GENERATOR)
        list(APPEND OPX_TEST_CONSUMER_CONFIGURE_COMMAND
            -G "${CMAKE_GENERATOR}")
    endif()
    if(CMAKE_GENERATOR_PLATFORM)
        list(APPEND OPX_TEST_CONSUMER_CONFIGURE_COMMAND
            -A "${CMAKE_GENERATOR_PLATFORM}")
    endif()
    if(CMAKE_GENERATOR_TOOLSET)
        list(APPEND OPX_TEST_CONSUMER_CONFIGURE_COMMAND
            -T "${CMAKE_GENERATOR_TOOLSET}")
    endif()
    if(CMAKE_MAKE_PROGRAM)
        list(APPEND OPX_TEST_CONSUMER_CONFIGURE_COMMAND
            "-DCMAKE_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}")
    endif()

    set(OPX_TEST_CONFIG_ARGS)
    if(CMAKE_CONFIGURATION_TYPES)
        set(OPX_TEST_CONFIG_ARGS --config "$<CONFIG>")
    elseif(CMAKE_BUILD_TYPE)
        list(APPEND OPX_TEST_CONSUMER_CONFIGURE_COMMAND "-DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}")
    endif()

    add_test(
        NAME opx.package_install_clean
        COMMAND "${CMAKE_COMMAND}" -E rm -rf
            "${OPX_TEST_INSTALL_PREFIX}"
            "${OPX_TEST_CONSUMER_BUILD_DIR}")

    add_test(
        NAME opx.install_package
        COMMAND "${CMAKE_COMMAND}" --install
            "${CMAKE_CURRENT_BINARY_DIR}"
            ${OPX_TEST_CONFIG_ARGS} --prefix "${OPX_TEST_INSTALL_PREFIX}")
    set_tests_properties(opx.install_package PROPERTIES
        DEPENDS opx.package_install_clean)

    if(OPX_WINDOWS_RUNTIME_DLLS)
        list(JOIN OPX_WINDOWS_RUNTIME_DLLS ","
            OPX_WINDOWS_RUNTIME_DLLS_ARG)
        add_test(
            NAME opx.install_runtime_dlls
            COMMAND "${CMAKE_COMMAND}"
                "-DCHECK_DIR=${OPX_TEST_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}"
                "-DDLL_NAMES=${OPX_WINDOWS_RUNTIME_DLLS_ARG}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_runtime_dlls.cmake")
        set_tests_properties(opx.install_runtime_dlls PROPERTIES
            DEPENDS opx.install_package)
    endif()

    if(OPX_BUILD_TOOLS)
        set(OPX_INSTALL_SMOKE_TOOL_TARGETS ${OPX_TOOL_TARGETS})
        list(REMOVE_ITEM OPX_INSTALL_SMOKE_TOOL_TARGETS opx-converter-gui)
        list(JOIN OPX_INSTALL_SMOKE_TOOL_TARGETS ","
            OPX_INSTALL_SMOKE_TOOL_TARGETS_ARG)
        add_test(
            NAME opx.install_tool_help
            COMMAND "${CMAKE_COMMAND}"
                "-DCHECK_DIR=${OPX_TEST_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}"
                "-DTOOL_NAMES=${OPX_INSTALL_SMOKE_TOOL_TARGETS_ARG}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_installed_tool_help.cmake")
        set_tests_properties(opx.install_tool_help PROPERTIES
            DEPENDS opx.install_package)
    endif()

    add_test(
        NAME opx.package_consumer_configure
        COMMAND ${OPX_TEST_CONSUMER_CONFIGURE_COMMAND})
    set_tests_properties(opx.package_consumer_configure PROPERTIES
        DEPENDS opx.install_package)

    add_test(
        NAME opx.package_consumer_build
        COMMAND "${CMAKE_COMMAND}" --build
            "${OPX_TEST_CONSUMER_BUILD_DIR}" ${OPX_TEST_CONFIG_ARGS})
    set_tests_properties(opx.package_consumer_build PROPERTIES
        DEPENDS opx.package_consumer_configure)

    set(OPX_TEST_PDAL_OFF_BUILD_DIR
        "${CMAKE_CURRENT_BINARY_DIR}/pdal-off-build")

    set(OPX_TEST_PDAL_OFF_CONFIGURE_COMMAND
        "${CMAKE_COMMAND}"
        -S "${CMAKE_CURRENT_SOURCE_DIR}"
        -B "${OPX_TEST_PDAL_OFF_BUILD_DIR}"
        "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
        -DOPX_ENABLE_PDAL=OFF
        -DOPX_BUILD_TESTS=OFF
        -DOPX_BUILD_TOOLS=OFF
        -DOPX_BUILD_EXAMPLES=OFF)
    if(CMAKE_GENERATOR)
        list(APPEND OPX_TEST_PDAL_OFF_CONFIGURE_COMMAND
            -G "${CMAKE_GENERATOR}")
    endif()
    if(CMAKE_GENERATOR_PLATFORM)
        list(APPEND OPX_TEST_PDAL_OFF_CONFIGURE_COMMAND
            -A "${CMAKE_GENERATOR_PLATFORM}")
    endif()
    if(CMAKE_GENERATOR_TOOLSET)
        list(APPEND OPX_TEST_PDAL_OFF_CONFIGURE_COMMAND
            -T "${CMAKE_GENERATOR_TOOLSET}")
    endif()
    if(CMAKE_MAKE_PROGRAM)
        list(APPEND OPX_TEST_PDAL_OFF_CONFIGURE_COMMAND
            "-DCMAKE_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}")
    endif()

    add_test(
        NAME opx.pdal_off_clean
        COMMAND "${CMAKE_COMMAND}" -E rm -rf
            "${OPX_TEST_PDAL_OFF_BUILD_DIR}")

    add_test(
        NAME opx.pdal_off_configure
        COMMAND ${OPX_TEST_PDAL_OFF_CONFIGURE_COMMAND})
    set_tests_properties(opx.pdal_off_configure PROPERTIES
        DEPENDS opx.pdal_off_clean)

    add_test(
        NAME opx.pdal_off_build
        COMMAND "${CMAKE_COMMAND}" --build
            "${OPX_TEST_PDAL_OFF_BUILD_DIR}")
    set_tests_properties(opx.pdal_off_build PROPERTIES
        DEPENDS opx.pdal_off_configure)

    if(WIN32)
        set(OPX_TEST_RUNTIME_PATHS)

        get_filename_component(
            OPX_TEST_COMPILER_RUNTIME_DIR "${CMAKE_CXX_COMPILER}" DIRECTORY)
        if(OPX_TEST_COMPILER_RUNTIME_DIR)
            list(APPEND OPX_TEST_RUNTIME_PATHS
                "${OPX_TEST_COMPILER_RUNTIME_DIR}")
        endif()

        foreach(OPX_TEST_PREFIX IN LISTS CMAKE_PREFIX_PATH)
            if(EXISTS "${OPX_TEST_PREFIX}/bin")
                list(APPEND OPX_TEST_RUNTIME_PATHS
                    "${OPX_TEST_PREFIX}/bin")
            endif()
        endforeach()

        foreach(OPX_TEST_RUNTIME_TARGET IN ITEMS
            "${OPX_E57_TARGET}"
            "${OPX_ZSTD_TARGET}"
            "${OPX_LASZIP_TARGET}")
            if(OPX_TEST_RUNTIME_TARGET AND TARGET "${OPX_TEST_RUNTIME_TARGET}")
                foreach(OPX_TEST_RUNTIME_PROPERTY IN ITEMS
                    IMPORTED_LOCATION
                    IMPORTED_LOCATION_RELEASE
                    IMPORTED_IMPLIB
                    IMPORTED_IMPLIB_RELEASE)
                    get_target_property(
                        OPX_TEST_RUNTIME_LOCATION
                        "${OPX_TEST_RUNTIME_TARGET}"
                        "${OPX_TEST_RUNTIME_PROPERTY}")
                    if(OPX_TEST_RUNTIME_LOCATION AND
                            NOT OPX_TEST_RUNTIME_LOCATION MATCHES "-NOTFOUND$")
                        get_filename_component(
                            OPX_TEST_RUNTIME_DIR
                            "${OPX_TEST_RUNTIME_LOCATION}"
                            DIRECTORY)
                        if(IS_DIRECTORY "${OPX_TEST_RUNTIME_DIR}")
                            list(APPEND OPX_TEST_RUNTIME_PATHS
                                "${OPX_TEST_RUNTIME_DIR}")
                            get_filename_component(
                                OPX_TEST_RUNTIME_PARENT
                                "${OPX_TEST_RUNTIME_DIR}"
                                DIRECTORY)
                            if(EXISTS "${OPX_TEST_RUNTIME_PARENT}/bin")
                                list(APPEND OPX_TEST_RUNTIME_PATHS
                                    "${OPX_TEST_RUNTIME_PARENT}/bin")
                            endif()
                        endif()
                    endif()
                endforeach()
            endif()
        endforeach()

        foreach(OPX_TEST_RUNTIME_DIR IN ITEMS
            "${OPX_LASZIP_LIBRARY_DIR}")
            if(OPX_TEST_RUNTIME_DIR)
                list(APPEND OPX_TEST_RUNTIME_PATHS
                    "${OPX_TEST_RUNTIME_DIR}")
            endif()
        endforeach()

        list(REMOVE_DUPLICATES OPX_TEST_RUNTIME_PATHS)
        list(JOIN OPX_TEST_RUNTIME_PATHS "\\;" OPX_TEST_RUNTIME_PATH_PREFIX)
        string(REPLACE ";" "\\;" OPX_TEST_CURRENT_PATH "$ENV{PATH}")

        if(OPX_TEST_RUNTIME_PATH_PREFIX)
            set(OPX_TEST_PATH_ENV
                "${OPX_TEST_RUNTIME_PATH_PREFIX}\\;${OPX_TEST_CURRENT_PATH}")
        else()
            set(OPX_TEST_PATH_ENV "${OPX_TEST_CURRENT_PATH}")
        endif()

        get_property(OPX_TEST_NAMES DIRECTORY PROPERTY TESTS)
        foreach(OPX_TEST_NAME IN LISTS OPX_TEST_NAMES)
            set_tests_properties("${OPX_TEST_NAME}" PROPERTIES
                ENVIRONMENT "PATH=${OPX_TEST_PATH_ENV}")
        endforeach()
    endif()
endif()
