if(NOT DEFINED INPUT)
    message(FATAL_ERROR "INPUT is required")
endif()

if(NOT DEFINED NEEDLES)
    message(FATAL_ERROR "NEEDLES is required")
endif()

file(READ "${INPUT}" CONTENT)

foreach(NEEDLE IN LISTS NEEDLES)
    string(FIND "${CONTENT}" "${NEEDLE}" POSITION)
    if(POSITION EQUAL -1)
        message(FATAL_ERROR "File ${INPUT} does not contain required text: ${NEEDLE}")
    endif()
endforeach()
