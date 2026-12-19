if(NOT DEFINED CHECK_DIR)
    message(FATAL_ERROR "CHECK_DIR is required")
endif()

if(NOT DEFINED DLL_NAMES)
    message(FATAL_ERROR "DLL_NAMES is required")
endif()

string(REPLACE "," ";" OPX_RUNTIME_DLL_NAMES "${DLL_NAMES}")

foreach(OPX_RUNTIME_DLL IN LISTS OPX_RUNTIME_DLL_NAMES)
    set(OPX_RUNTIME_DLL_PATH "${CHECK_DIR}/${OPX_RUNTIME_DLL}")
    if(NOT EXISTS "${OPX_RUNTIME_DLL_PATH}")
        message(FATAL_ERROR
            "Expected runtime DLL is missing: ${OPX_RUNTIME_DLL_PATH}")
    endif()
    message(STATUS "Found runtime DLL: ${OPX_RUNTIME_DLL_PATH}")
endforeach()
