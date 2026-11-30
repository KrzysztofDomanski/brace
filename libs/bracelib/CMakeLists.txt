# Sources are globbed so parallel work on separate modules never edits the
# same list. CONFIGURE_DEPENDS re-runs the glob when files are added.
file(GLOB bracelib_sources CONFIGURE_DEPENDS src/*.cpp src/commands/*.cpp)
if(WIN32)
    file(GLOB bracelib_platform_sources CONFIGURE_DEPENDS src/platform/windows/*.cpp)
else()
    file(GLOB bracelib_platform_sources CONFIGURE_DEPENDS src/platform/posix/*.cpp)
endif()

brace_add_library(bracelib STATIC
    SOURCES
        ${bracelib_sources}
        ${bracelib_platform_sources})
target_compile_definitions(bracelib PRIVATE BRACE_VERSION="${PROJECT_VERSION}")

brace_add_example(bracelib basic examples/basic.cpp)

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
