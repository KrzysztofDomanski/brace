file(GLOB bracelib_test_sources CONFIGURE_DEPENDS *_test.cpp support/*.cpp)

brace_add_tests(bracelib
    SOURCES
        ${bracelib_test_sources}
    LINK
        brace::bracelib)
target_include_directories(bracelib_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
