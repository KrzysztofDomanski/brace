brace_add_app(brace
    MAIN
        src/main.cpp
    SOURCES
        src/cli.cpp)
target_link_libraries(brace_core PUBLIC brace::bracelib CLI11::CLI11)

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
