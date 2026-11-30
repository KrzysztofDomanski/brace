# Helpers used by every member's CMakeLists.txt. They give each member the
# same warnings, coverage, test and install setup.

include(GenerateExportHeader)
include(CMakePackageConfigHelpers)

function(brace_member_options target)
    target_compile_features(${target} PUBLIC cxx_std_${CMAKE_CXX_STANDARD})
    brace_set_warnings(${target})
    brace_enable_coverage(${target})
endfunction()

# brace_add_library(<name> STATIC|SHARED SOURCES <files>...)
# Creates <name> with its public headers in include/, the alias
# ${PROJECT_NAME}::<name>, and install rules that export it.
function(brace_add_library name type)
    cmake_parse_arguments(PARSE_ARGV 2 arg "" "" "SOURCES")
    add_library(${name} ${type} ${arg_SOURCES})
    add_library(${PROJECT_NAME}::${name} ALIAS ${name})
    target_include_directories(${name} PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
    if(type STREQUAL "SHARED")
        _brace_add_export_header(${name})
    endif()
    brace_member_options(${name})
    install(TARGETS ${name} EXPORT ${PROJECT_NAME}Targets
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
    _brace_set_install_rpath(${name})
    install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    set_property(GLOBAL APPEND PROPERTY BRACE_EXPORTED_TARGETS ${name})
endfunction()

# Hidden symbols by default; <NAME>_EXPORT marks the public API so the
# library also works as a Windows DLL.
function(_brace_add_export_header name)
    string(MAKE_C_IDENTIFIER "${name}" id)
    string(TOUPPER "${id}" upper)
    set(header "${CMAKE_CURRENT_BINARY_DIR}/include/${name}/${id}_export.hpp")
    set_target_properties(${name} PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON)
    generate_export_header(${name} BASE_NAME ${upper} EXPORT_FILE_NAME "${header}")
    target_include_directories(${name} PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>)
    install(FILES "${header}" DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/${name})
endfunction()

# brace_add_app(<name> MAIN <main.cpp> SOURCES <files>...)
# Everything except main goes into the static target <name>_core so tests can
# link it; the executable <name> is main plus <name>_core.
function(brace_add_app name)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "MAIN" "SOURCES")
    add_library(${name}_core STATIC ${arg_SOURCES})
    target_include_directories(${name}_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
    brace_member_options(${name}_core)
    add_executable(${name} ${arg_MAIN})
    target_link_libraries(${name} PRIVATE ${name}_core)
    brace_member_options(${name})
    _brace_set_install_rpath(${name})
    install(TARGETS ${name} RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endfunction()

# CMake drops the build RPATH on install, and installed apps go to bin/ while
# shared libraries go to lib/. Without this, an unpacked package's app could
# not find the workspace's own shared libraries on Linux or macOS. Windows
# needs nothing: DLLs are installed to bin/ next to the app.
function(_brace_set_install_rpath target)
    if(APPLE)
        set(origin "@loader_path")
    elseif(UNIX)
        set(origin "$ORIGIN")
    else()
        return()
    endif()
    set_target_properties(${target} PROPERTIES
        INSTALL_RPATH "${origin}/../${CMAKE_INSTALL_LIBDIR}")
endfunction()

# brace_add_tests(<member> SOURCES <files>... LINK <targets>...)
# Builds <member>_tests and registers each test case as <member>.<Suite>.<Test>
# with the label <member>, so `ctest -L ^<member>$` runs one member's tests and
# two members may use the same suite and test names.
function(brace_add_tests member)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "SOURCES;LINK")
    add_executable(${member}_tests ${arg_SOURCES})
    target_link_libraries(${member}_tests PRIVATE ${arg_LINK} GTest::gtest_main)
    brace_member_options(${member}_tests)
    gtest_discover_tests(${member}_tests
        DISCOVERY_MODE PRE_TEST
        TEST_PREFIX "${member}."
        PROPERTIES LABELS ${member})
endfunction()

# brace_add_example(<member> <example> <source>)
# Builds <member>_example_<example>, linked to the library. Not installed.
function(brace_add_example member example source)
    add_executable(${member}_example_${example} ${source})
    target_link_libraries(${member}_example_${example} PRIVATE ${member})
    brace_member_options(${member}_example_${example})
endfunction()

# Writes and installs ${PROJECT_NAME}Config.cmake so other projects can
# find_package(${PROJECT_NAME}) and link ${PROJECT_NAME}::<library>.
# Call once from the root, after all members are added.
function(brace_install_package)
    get_property(exported GLOBAL PROPERTY BRACE_EXPORTED_TARGETS)
    if(NOT exported)
        return()
    endif()
    set(config_dir ${CMAKE_INSTALL_LIBDIR}/cmake/${PROJECT_NAME})
    set(config_in "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}Config.cmake.in")
    file(WRITE "${config_in}" [=[
@PACKAGE_INIT@
include("${CMAKE_CURRENT_LIST_DIR}/@PROJECT_NAME@Targets.cmake")
check_required_components(@PROJECT_NAME@)
]=])
    configure_package_config_file("${config_in}"
        "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}Config.cmake"
        INSTALL_DESTINATION ${config_dir})
    write_basic_package_version_file(
        "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}ConfigVersion.cmake"
        COMPATIBILITY SameMajorVersion)
    install(EXPORT ${PROJECT_NAME}Targets
        NAMESPACE ${PROJECT_NAME}::
        DESTINATION ${config_dir})
    install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}Config.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}ConfigVersion.cmake"
        DESTINATION ${config_dir})
endfunction()
