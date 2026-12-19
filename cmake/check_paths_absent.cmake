if(NOT DEFINED CHECK_PATHS)
    message(FATAL_ERROR "CHECK_PATHS is required")
endif()

foreach(CHECK_PATH IN LISTS CHECK_PATHS)
    if(EXISTS "${CHECK_PATH}")
        message(FATAL_ERROR "Unexpected leftover path exists: ${CHECK_PATH}")
    endif()
endforeach()
