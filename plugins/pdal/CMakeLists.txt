find_package(PDAL CONFIG QUIET)
if(NOT PDAL_FOUND)
    find_package(PDAL QUIET)
endif()

if(NOT PDAL_FOUND)
    message(FATAL_ERROR
        "OPX_ENABLE_PDAL=ON requires PDAL development files")
endif()

set(OPX_PDAL_LINK_TARGETS)
if(TARGET PDAL::PDAL)
    list(APPEND OPX_PDAL_LINK_TARGETS PDAL::PDAL)
elseif(TARGET PDAL::pdalcpp)
    list(APPEND OPX_PDAL_LINK_TARGETS PDAL::pdalcpp)
elseif(TARGET pdalcpp)
    list(APPEND OPX_PDAL_LINK_TARGETS pdalcpp)
elseif(PDAL_LIBRARIES)
    list(APPEND OPX_PDAL_LINK_TARGETS ${PDAL_LIBRARIES})
endif()

if(NOT OPX_PDAL_LINK_TARGETS)
    message(FATAL_ERROR
        "OPX_ENABLE_PDAL=ON requires PDAL development files")
endif()

function(opx_add_pdal_plugin target output_name source header)
    add_library(${target} MODULE
        ${source}
        ${header}
        OPXDimMapping.cpp
        OPXDimMapping.hpp)
    target_link_libraries(${target}
        PRIVATE
            OPX::opx
            ${OPX_PDAL_LINK_TARGETS})
    if(PDAL_INCLUDE_DIRS)
        target_include_directories(${target} PRIVATE ${PDAL_INCLUDE_DIRS})
    endif()
    target_compile_features(${target} PRIVATE cxx_std_20)
    target_compile_definitions(${target} PRIVATE OPX_ENABLE_PDAL=1)
    set_target_properties(${target} PROPERTIES
        CXX_EXTENSIONS OFF
        PREFIX ""
        OUTPUT_NAME "${output_name}")
    opx_apply_warnings(${target})
endfunction()

opx_add_pdal_plugin(
    opx_pdal_reader
    "readers.opx"
    OPXReader.cpp
    OPXReader.hpp)

opx_add_pdal_plugin(
    opx_pdal_writer
    "writers.opx"
    OPXWriter.cpp
    OPXWriter.hpp)

install(TARGETS opx_pdal_reader opx_pdal_writer
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}/pdal"
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
