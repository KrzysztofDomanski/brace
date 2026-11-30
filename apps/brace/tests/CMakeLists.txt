file(GLOB brace_test_sources CONFIGURE_DEPENDS *_test.cpp)

brace_add_tests(brace
    SOURCES
        ${brace_test_sources}
    LINK
        brace_core)

add_subdirectory(integration)
