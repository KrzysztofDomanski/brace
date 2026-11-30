brace_add_library(@@NAME@@ @@LIB_TYPE@@
    SOURCES
        src/@@NAME@@.cpp)
@@LINK_DEPS@@

brace_add_example(@@NAME@@ basic examples/basic.cpp)

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
