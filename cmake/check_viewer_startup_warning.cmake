if(NOT DEFINED EXE)
    message(FATAL_ERROR "EXE is required")
endif()

if(NOT DEFINED INPUT)
    message(FATAL_ERROR "INPUT is required")
endif()

if(NOT DEFINED OPX_VIEWER_MAX_STARTUP_BLOCK_BYTES)
    set(OPX_VIEWER_MAX_STARTUP_BLOCK_BYTES 1)
endif()

execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env
        "OPX_VIEWER_MAX_STARTUP_BLOCK_BYTES=${OPX_VIEWER_MAX_STARTUP_BLOCK_BYTES}"
        "${EXE}" --profile viewer "${INPUT}"
    RESULT_VARIABLE RESULT
    OUTPUT_VARIABLE OUTPUT
    ERROR_VARIABLE ERROR)

set(COMBINED "${OUTPUT}${ERROR}")
string(FIND "${COMBINED}" "Viewer startup block exceeds the recommended viewer startup size" POSITION)
if(POSITION EQUAL -1)
    message(FATAL_ERROR "Expected viewer startup-block warning was not emitted.\n${COMBINED}")
endif()

if(RESULT EQUAL 0)
    message(FATAL_ERROR "Expected viewer layout check to fail under tiny startup-block threshold.\n${COMBINED}")
endif()

message("${COMBINED}")
