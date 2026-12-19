if(NOT DEFINED CHECK_DIR)
    message(FATAL_ERROR "CHECK_DIR is required")
endif()

if(NOT DEFINED TOOL_NAMES)
    message(FATAL_ERROR "TOOL_NAMES is required")
endif()

string(REPLACE "," ";" OPX_INSTALLED_TOOL_NAMES "${TOOL_NAMES}")

# Keep the smoke environment intentionally narrow. Windows should resolve the
# MinGW/backend DLLs from the installed tool directory itself; SystemRoot is
# kept so the process can still load OS DLLs. This catches packages that only
# work from a developer shell with compiler runtime paths already in PATH.
if(WIN32)
    set(OPX_TOOL_SMOKE_PATH "$ENV{SystemRoot}\\System32;$ENV{SystemRoot};${CHECK_DIR}")
else()
    set(OPX_TOOL_SMOKE_PATH "${CHECK_DIR}:/usr/bin:/bin")
endif()

set(ENV{PATH} "${OPX_TOOL_SMOKE_PATH}")

foreach(OPX_TOOL IN LISTS OPX_INSTALLED_TOOL_NAMES)
    set(OPX_TOOL_PATH "${CHECK_DIR}/${OPX_TOOL}")
    if(WIN32)
        set(OPX_TOOL_PATH "${OPX_TOOL_PATH}.exe")
    endif()

    if(NOT EXISTS "${OPX_TOOL_PATH}")
        message(FATAL_ERROR "Expected tool is missing: ${OPX_TOOL_PATH}")
    endif()

    execute_process(
        COMMAND "${OPX_TOOL_PATH}" --help
        WORKING_DIRECTORY "${CHECK_DIR}"
        RESULT_VARIABLE OPX_TOOL_RESULT
        OUTPUT_VARIABLE OPX_TOOL_STDOUT
        ERROR_VARIABLE OPX_TOOL_STDERR)

    if(NOT OPX_TOOL_RESULT EQUAL 0)
        message(FATAL_ERROR
            "Tool smoke test failed for ${OPX_TOOL_PATH}\n"
            "exit code: ${OPX_TOOL_RESULT}\n"
            "stdout:\n${OPX_TOOL_STDOUT}\n"
            "stderr:\n${OPX_TOOL_STDERR}")
    endif()

    message(STATUS "Tool smoke test passed: ${OPX_TOOL}")
endforeach()
