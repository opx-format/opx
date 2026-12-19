if(NOT DEFINED EXE OR NOT DEFINED INPUT OR NOT DEFINED NEEDLES)
    message(FATAL_ERROR "EXE, INPUT, and NEEDLES are required")
endif()

execute_process(
    COMMAND "${EXE}" "${INPUT}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE error)

if(NOT result EQUAL 0)
    message(FATAL_ERROR
        "opx-info failed with exit code ${result}:\n${output}${error}")
endif()

foreach(needle IN LISTS NEEDLES)
    string(FIND "${output}" "${needle}" position)
    if(position EQUAL -1)
        message(FATAL_ERROR
            "opx-info output did not contain '${needle}'")
    endif()
endforeach()

message(STATUS "Verified OPX info fields: ${NEEDLES}")
