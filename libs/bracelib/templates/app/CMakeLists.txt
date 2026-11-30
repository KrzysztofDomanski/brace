brace_add_app(@@NAME@@
    MAIN
        src/main.cpp
    SOURCES
        src/greet.cpp)
@@LINK_DEPS@@

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
