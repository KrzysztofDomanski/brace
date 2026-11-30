# Fakes and helpers shared by bracelib's unit tests and brace's integration tests.
# Support sources compile into each test executable that links this target.
file(GLOB bracelib_test_support_sources CONFIGURE_DEPENDS support/*.cpp)
add_library(bracelib_test_support INTERFACE)
target_sources(bracelib_test_support INTERFACE ${bracelib_test_support_sources})
target_include_directories(bracelib_test_support INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bracelib_test_support INTERFACE brace::bracelib)

file(GLOB bracelib_test_sources CONFIGURE_DEPENDS *_test.cpp)

brace_add_tests(bracelib
    SOURCES
        ${bracelib_test_sources}
    LINK
        brace::bracelib
        bracelib_test_support)
