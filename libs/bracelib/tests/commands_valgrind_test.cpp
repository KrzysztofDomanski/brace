#include "bracelib/commands.hpp"
#include "bracelib/errors.hpp"
#include "bracelib/member.hpp"
#include "bracelib/process.hpp"
#include "bracelib/requests.hpp"
#include "bracelib/utf8.hpp"
#include "support/workspace_fixture.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <vector>

namespace brace {
namespace {

namespace fs = std::filesystem;

using Lines = std::vector<std::string>;

// A workspace whose dev folder is configured and whose fake PATH has valgrind.
class ValgrindFixture {
public:
    ValgrindFixture() {
        fixture.configured("dev");
        fixture.harness.tools.add("valgrind", valgrind);
    }

    int valgrind_run(const ValgrindRequest& request) {
        Context ctx = fixture.context();
        return run_valgrind(ctx, request);
    }

    WorkspaceFixture fixture;
    fs::path valgrind = fixture.harness.temp.path() / "fake-bin" / "valgrind";
};

Lines memcheck_ctest_args(const fs::path& root, const fs::path& valgrind) {
    return {"--preset",
            "dev",
            "--test-dir",
            utf8_from_path(root / "build" / "dev"),
            "-T",
            "memcheck",
            "--overwrite",
            "MemoryCheckCommand=" + utf8_from_path(valgrind),
            "--overwrite",
            "MemoryCheckCommandOptions=--error-exitcode=1 --leak-check=full "
            "--errors-for-leak-kinds=definite"};
}

TEST(ValgrindCommand, MissingValgrindSaysWhereItRunsAndRunsNothing) {
    WorkspaceFixture fixture;
    Context ctx = fixture.context();

    try {
        (void)run_valgrind(ctx, ValgrindRequest{});
        ADD_FAILURE() << "expected an error";
    } catch (const Error& error) {
        EXPECT_STREQ(error.what(), "valgrind not found; it runs on Linux and Intel macOS");
    }
    EXPECT_TRUE(fixture.harness.runner.commands().empty());
}

TEST(ValgrindCommand, BuildsDevThenRunsTheTestsUnderMemcheck) {
    ValgrindFixture test;

    const int code = test.valgrind_run(ValgrindRequest{});

    EXPECT_EQ(code, 0);
    const std::vector<Command>& commands = test.fixture.harness.runner.commands();
    ASSERT_EQ(commands.size(), 2U);
    EXPECT_EQ(display_command(commands.at(0)), "cmake --build --preset dev");
    EXPECT_EQ(commands.at(1).program, "ctest");
    EXPECT_EQ(commands.at(1).args, memcheck_ctest_args(test.fixture.root, test.valgrind));
    EXPECT_EQ(commands.at(1).working_dir, test.fixture.root);
}

TEST(ValgrindCommand, ConfiguresDevWhenNeeded) {
    WorkspaceFixture fixture;
    fixture.harness.tools.add("valgrind", "/usr/bin/valgrind");
    Context ctx = fixture.context();

    (void)run_valgrind(ctx, ValgrindRequest{});

    EXPECT_EQ(fixture.shown_commands().at(0), "cmake --preset dev");
}

TEST(ValgrindCommand, MemberLimitsTheBuildAndTestsAndArgumentsGoToCtest) {
    ValgrindFixture test;
    test.fixture.add("core", MemberKind::static_library);
    ValgrindRequest request;
    request.member = "core";
    request.args = {"-R", "Add"};

    (void)test.valgrind_run(request);

    const std::vector<Command>& commands = test.fixture.harness.runner.commands();
    ASSERT_EQ(commands.size(), 2U);
    EXPECT_EQ(display_command(commands.at(0)),
              "cmake --build --preset dev --target core core_tests core_example_basic");
    Lines expected = memcheck_ctest_args(test.fixture.root, test.valgrind);
    expected.insert(expected.begin() + 2, {"-L", "^core$"});
    expected.insert(expected.end(), {"-R", "Add"});
    EXPECT_EQ(commands.at(1).args, expected);
}

TEST(ValgrindCommand, ReturnsCtestsExitCode) {
    ValgrindFixture test;
    test.fixture.harness.runner.script_exit_code("ctest", 8);

    EXPECT_EQ(test.valgrind_run(ValgrindRequest{}), 8);
}

TEST(ValgrindCommand, DoesNotRunTheTestsWhenTheBuildFails) {
    ValgrindFixture test;
    test.fixture.harness.runner.script_exit_code("cmake", 2);

    const int code = test.valgrind_run(ValgrindRequest{});

    EXPECT_EQ(code, 2);
    EXPECT_EQ(test.fixture.shown_commands(), (Lines{"cmake --build --preset dev"}));
}

TEST(ValgrindCommand, RunBuildsTheAppAndRunsItUnderValgrindWithItsArguments) {
    ValgrindFixture test;
    const fs::path executable = test.fixture.built("dev", "demo");
    ValgrindRequest request;
    request.run_app = true;
    request.args = {"--port", "8080"};

    const int code = test.valgrind_run(request);

    EXPECT_EQ(code, 0);
    const std::vector<Command>& commands = test.fixture.harness.runner.commands();
    ASSERT_EQ(commands.size(), 2U);
    EXPECT_EQ(display_command(commands.at(0)), "cmake --build --preset dev --target demo");
    EXPECT_EQ(commands.at(1).program, utf8_from_path(test.valgrind));
    EXPECT_EQ(commands.at(1).args,
              (Lines{"--error-exitcode=1", "--leak-check=full", "--errors-for-leak-kinds=definite",
                     utf8_from_path(executable), "--port", "8080"}));
}

TEST(ValgrindCommand, RunReturnsTheProgramsExitCode) {
    ValgrindFixture test;
    (void)test.fixture.built("dev", "demo");
    test.fixture.harness.runner.script_exit_code(utf8_from_path(test.valgrind), 1);
    ValgrindRequest request;
    request.run_app = true;

    EXPECT_EQ(test.valgrind_run(request), 1);
}

TEST(ValgrindCommand, RunWithALibraryMemberIsAUsageError) {
    ValgrindFixture test;
    test.fixture.add("core", MemberKind::static_library);
    ValgrindRequest request;
    request.run_app = true;
    request.member = "core";

    EXPECT_THROW((void)test.valgrind_run(request), UsageError);
    EXPECT_TRUE(test.fixture.harness.runner.commands().empty());
}

TEST(ValgrindCommand, RunWithSeveralAppsAndNoMemberIsAUsageError) {
    ValgrindFixture test;
    test.fixture.add("server", MemberKind::app);
    ValgrindRequest request;
    request.run_app = true;

    EXPECT_THROW((void)test.valgrind_run(request), UsageError);
    EXPECT_TRUE(test.fixture.harness.runner.commands().empty());
}

TEST(ValgrindCommand, MissingValgrindFailsBeforeAnythingInADryRunToo) {
    WorkspaceFixture fixture;
    fixture.dry_run = true;
    Context ctx = fixture.context();
    ValgrindRequest request;
    request.run_app = true;

    EXPECT_THROW((void)run_valgrind(ctx, request), Error);
    EXPECT_TRUE(fixture.harness.runner.commands().empty());
}

TEST(ValgrindCommand, OutsideAWorkspaceIsAnError) {
    WorkspaceFixture fixture;
    fixture.harness.tools.add("valgrind", "/usr/bin/valgrind");
    Context ctx = fixture.harness.context(fixture.harness.temp.path());

    EXPECT_THROW((void)run_valgrind(ctx, ValgrindRequest{}), Error);
    EXPECT_TRUE(fixture.harness.runner.commands().empty());
}

} // namespace
} // namespace brace
