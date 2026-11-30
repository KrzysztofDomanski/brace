# Renders a fresh workspace with bracelib_write_workspace and checks that
# `cmake --list-presets` accepts its CMakePresets.json and shows its presets.
# Usage: cmake -DWRITE_WORKSPACE=<exe> -DWORK_DIR=<folder> -P list_presets_check.cmake

foreach(required WRITE_WORKSPACE WORK_DIR)
    if(NOT ${required})
        message(FATAL_ERROR "list_presets_check.cmake needs -D${required}=<path>")
    endif()
endforeach()

file(REMOVE_RECURSE "${WORK_DIR}")
execute_process(
    COMMAND "${WRITE_WORKSPACE}" "${WORK_DIR}" presetcheck app
    RESULT_VARIABLE write_result)
if(NOT write_result EQUAL 0)
    message(FATAL_ERROR "bracelib_write_workspace failed: ${write_result}")
endif()

execute_process(
    COMMAND "${CMAKE_COMMAND}" --list-presets
    WORKING_DIRECTORY "${WORK_DIR}"
    RESULT_VARIABLE list_result
    OUTPUT_VARIABLE list_output
    ERROR_VARIABLE list_output)
if(NOT list_result EQUAL 0)
    message(FATAL_ERROR "cmake --list-presets failed in ${WORK_DIR}:\n${list_output}")
endif()
# tsan and coverage are hidden on Windows, and msan everywhere but Linux.
set(shown dev release dist asan ci)
set(hidden "")
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
    list(APPEND hidden tsan msan coverage)
elseif(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    list(APPEND shown tsan msan coverage)
else()
    list(APPEND shown tsan coverage)
    list(APPEND hidden msan)
endif()
foreach(preset IN LISTS shown)
    if(NOT list_output MATCHES "\"${preset}\"")
        message(FATAL_ERROR "cmake --list-presets did not list ${preset}:\n${list_output}")
    endif()
endforeach()
foreach(preset IN LISTS hidden)
    if(list_output MATCHES "\"${preset}\"")
        message(FATAL_ERROR "cmake --list-presets listed ${preset}, which "
            "${CMAKE_HOST_SYSTEM_NAME} should hide:\n${list_output}")
    endif()
endforeach()
message(STATUS "cmake --list-presets output:\n${list_output}")
