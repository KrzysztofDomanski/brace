# End-to-end scenarios: run the built brace executable on fresh workspaces in the
# system temp folder and build, test, run, lint and package them. Slow, so they
# carry the `integration` label and the unit test gate excludes them.
add_executable(brace_integration_tests
    brace_executable_fixture.cpp
    workspace_scenarios_test.cpp)
# bracelib_test_support provides TempDir and the file helpers.
target_link_libraries(brace_integration_tests PRIVATE
    brace::bracelib bracelib_test_support GTest::gtest_main)
# Generated workspaces take GoogleTest from brace's own build instead of downloading it.
target_compile_definitions(brace_integration_tests PRIVATE
    BRACE_EXE="$<TARGET_FILE:brace>"
    BRACE_GTEST_SOURCE_DIR="${googletest_SOURCE_DIR}")
add_dependencies(brace_integration_tests brace)
brace_member_options(brace_integration_tests)

# A list value inside gtest_discover_tests(PROPERTIES) would be split into
# separate arguments, so the `;` between the two labels is escaped for the
# generated script.
gtest_discover_tests(brace_integration_tests
    DISCOVERY_MODE PRE_TEST
    TEST_PREFIX "integration."
    PROPERTIES
        LABELS "brace\\;integration"
        TIMEOUT 900)
