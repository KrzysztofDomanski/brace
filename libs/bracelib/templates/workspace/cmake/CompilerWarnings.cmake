# Warning flags for workspace member targets. Third-party targets such as
# GoogleTest never get these, so their warnings cannot break the build.

function(brace_set_warnings target)
    if(MSVC)
        set(warnings /W4 /permissive-)
        if(@@WS_UPPER@@_WARNINGS_AS_ERRORS)
            list(APPEND warnings /WX)
        endif()
    else()
        set(warnings
            -Wall
            -Wextra
            -Wpedantic
            -Wshadow
            -Wconversion
            -Wsign-conversion
            -Wnon-virtual-dtor
            -Wold-style-cast
            -Woverloaded-virtual)
        if(@@WS_UPPER@@_WARNINGS_AS_ERRORS)
            list(APPEND warnings -Werror)
        endif()
    endif()
    target_compile_options(${target} PRIVATE ${warnings})
endfunction()
