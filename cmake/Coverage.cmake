# Coverage instrumentation for member targets. GCC writes gcov data for gcovr;
# Clang uses source-based coverage read by llvm-profdata and llvm-cov.

option(BRACE_COVERAGE "Build member targets with coverage instrumentation" OFF)

if(BRACE_COVERAGE AND MSVC)
    message(FATAL_ERROR "BRACE_COVERAGE is not supported with MSVC. "
                        "Use GCC or Clang, or configure with -DBRACE_COVERAGE=OFF.")
endif()

function(brace_enable_coverage target)
    if(NOT BRACE_COVERAGE)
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
