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

# The project templates are compiled into bracelib, so brace needs no data
# files at run time. Editing, adding, renaming or removing a template
# regenerates the .cpp.
set(bracelib_template_dir ${CMAKE_CURRENT_SOURCE_DIR}/templates)
set(bracelib_embed_script ${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedTemplates.cmake)
set(bracelib_embedded_templates ${CMAKE_CURRENT_BINARY_DIR}/generated/embedded_templates.cpp)
set(bracelib_template_list ${CMAKE_CURRENT_BINARY_DIR}/generated/template_list.txt)
file(GLOB_RECURSE bracelib_template_files CONFIGURE_DEPENDS ${bracelib_template_dir}/*)
# A deleted or renamed template leaves no newer input behind, so the build tool
# would keep the old .cpp. The list file is rewritten only when the set of
# names changes, which makes it newer than the .cpp exactly then. file(CONFIGURE)
# is not used because it would expand the @@NAME@@ placeholders in the paths.
list(JOIN bracelib_template_files "\n" bracelib_template_lines)
set(bracelib_previous_template_lines "")
if(EXISTS ${bracelib_template_list})
    file(READ ${bracelib_template_list} bracelib_previous_template_lines)
endif()
if(NOT bracelib_previous_template_lines STREQUAL "${bracelib_template_lines}\n")
    file(WRITE ${bracelib_template_list} "${bracelib_template_lines}\n")
endif()
add_custom_command(
    OUTPUT ${bracelib_embedded_templates}
    COMMAND ${CMAKE_COMMAND}
        -DTEMPLATE_DIR=${bracelib_template_dir}
        -DOUTPUT_FILE=${bracelib_embedded_templates}
        -P ${bracelib_embed_script}
    DEPENDS ${bracelib_template_files} ${bracelib_template_list} ${bracelib_embed_script}
    COMMENT "Embedding project templates"
    VERBATIM)
target_sources(bracelib PRIVATE ${bracelib_embedded_templates})

brace_add_example(bracelib basic examples/basic.cpp)

if(BUILD_TESTING)
    add_subdirectory(tests)
    # The drift test compares rendered templates with brace's own root files.
    target_compile_definitions(bracelib_tests PRIVATE BRACE_SOURCE_DIR="${PROJECT_SOURCE_DIR}")

    # Renders a fresh workspace and checks that CMake accepts its presets. The cmake-script
    # label marks tests that mostly run cmake, not brace code; CI's Valgrind job skips them.
    add_executable(bracelib_write_workspace tests/tools/write_workspace.cpp)
    target_link_libraries(bracelib_write_workspace PRIVATE brace::bracelib)
    brace_member_options(bracelib_write_workspace)
    add_test(NAME bracelib.GeneratedWorkspace.ListsPresets
        COMMAND ${CMAKE_COMMAND}
            -DWRITE_WORKSPACE=$<TARGET_FILE:bracelib_write_workspace>
            -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/generated_presets_check
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/tools/list_presets_check.cmake)
    set_tests_properties(bracelib.GeneratedWorkspace.ListsPresets
        PROPERTIES LABELS "bracelib;cmake-script")

    # Configures a fresh workspace with each sanitizer value and checks the errors.
    add_test(NAME bracelib.GeneratedWorkspace.RejectsUnsupportedSanitizers
        COMMAND ${CMAKE_COMMAND}
            -DWRITE_WORKSPACE=$<TARGET_FILE:bracelib_write_workspace>
            -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/generated_sanitizer_check
            -DGENERATOR=${CMAKE_GENERATOR}
            -DCXX_COMPILER=${CMAKE_CXX_COMPILER}
            -DCXX_COMPILER_ID=${CMAKE_CXX_COMPILER_ID}
            -DCXX_FRONTEND_VARIANT=${CMAKE_CXX_COMPILER_FRONTEND_VARIANT}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/tools/sanitizer_errors_check.cmake)
    set_tests_properties(bracelib.GeneratedWorkspace.RejectsUnsupportedSanitizers
        PROPERTIES LABELS "bracelib;cmake-script")
endif()
