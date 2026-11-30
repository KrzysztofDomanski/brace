# Coverage instrumentation for member targets. GCC writes gcov data for gcovr;
# Clang uses source-based coverage read by llvm-profdata and llvm-cov.

option(@@WS_UPPER@@_COVERAGE "Build member targets with coverage instrumentation" OFF)

if(@@WS_UPPER@@_COVERAGE AND MSVC)
    message(FATAL_ERROR "@@WS_UPPER@@_COVERAGE is not supported with MSVC. "
                        "Use GCC or Clang, or configure with -D@@WS_UPPER@@_COVERAGE=OFF.")
endif()

function(brace_enable_coverage target)
    if(NOT @@WS_UPPER@@_COVERAGE)
        return()
    endif()
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(${target} PRIVATE -fprofile-instr-generate -fcoverage-mapping)
        target_link_options(${target} PRIVATE -fprofile-instr-generate)
    else()
        target_compile_options(${target} PRIVATE --coverage -O0)
        target_link_options(${target} PRIVATE --coverage)
    endif()
endfunction()
