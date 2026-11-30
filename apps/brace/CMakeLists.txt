# The release archive packages only this component (see cmake/Packaging.cmake).
set(CMAKE_INSTALL_DEFAULT_COMPONENT_NAME brace)

brace_add_app(brace
    MAIN
        src/main.cpp
    SOURCES
        src/cli.cpp)
target_link_libraries(brace_core PUBLIC brace::bracelib CLI11::CLI11)
# main.cpp reads the UTF-16 command line with CommandLineToArgvW. The manifest marks brace.exe
# as long-path aware, so a workspace with long member names can be written past MAX_PATH where
# Windows has long paths enabled.
if(WIN32)
    target_link_libraries(brace PRIVATE shell32)
    target_sources(brace PRIVATE brace.manifest)
endif()

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
