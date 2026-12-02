cmake_minimum_required(VERSION 3.25)
project(brace VERSION 0.1.2 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake)

option(BRACE_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

include(GNUInstallDirs)
include(CompilerWarnings)
include(Sanitizers)
include(Coverage)
include(BraceMember)

if(PROJECT_IS_TOP_LEVEL)
    # Keeps ctest -T memcheck working without adding CTest's dashboard targets.
    set_property(GLOBAL PROPERTY CTEST_TARGETS_ADDED 1)
    set(MEMORYCHECK_COMMAND_OPTIONS
        "--error-exitcode=1 --leak-check=full --errors-for-leak-kinds=definite")
    include(CTest)
endif()

include(FetchContent)
if(BUILD_TESTING)
    # GoogleTest defaults to the static CRT on MSVC; match the /MD runtime the members use.
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(googletest
        URL https://github.com/google/googletest/releases/download/v1.18.0/googletest-1.18.0.tar.gz
        URL_HASH SHA256=6e3191c1455468b3fc35a417fb565c1c5071aee1b7e7f85e30cf48a98d37d8b5
        SYSTEM)
    FetchContent_MakeAvailable(googletest)
    include(GoogleTest)
endif()

FetchContent_Declare(cli11
    URL https://github.com/CLIUtils/CLI11/releases/download/v2.7.2/CLI11-2.7.2-Source.tar.gz
    URL_HASH SHA256=0cb0ef44c4c7129ea972505ee81e6d09c71b2e7fe59ca3a13c47d8a994d682b2
    SYSTEM)
FetchContent_MakeAvailable(cli11)

# brace:members:begin
add_subdirectory(libs/bracelib)
add_subdirectory(apps/brace)
# brace:members:end

brace_install_package()
include(Packaging)
