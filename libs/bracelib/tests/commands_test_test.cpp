#include "bracelib/commands.hpp"
#include "bracelib/errors.hpp"
#include "bracelib/host.hpp"
#include "bracelib/member.hpp"
#include "bracelib/process.hpp"
#include "bracelib/requests.hpp"
#include "support/workspace_fixture.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace brace {
namespace {

using Lines = std::vector<std::string>;
using Variables = std::vector<std::pair<std::string, std::string>>;

int test(WorkspaceFixture& fixture, const TestRequest& request) {
    Context ctx = fixture.context();
    return run_test(ctx, request);
}

TestRequest sanitized(Sanitizer sanitizer) {
    TestRequest request;
    request.sanitize = sanitizer;
    return request;
}

const Command& ctest_run(const WorkspaceFixture& fixture) {
    return fixture.harness.runner.commands().back();
}

TEST(TestCommand, ConfiguresBuildsThenRunsCtest) {
    WorkspaceFixture fixture;

    const int code = test(fixture, TestRequest{});

    EXPECT_EQ(code, 0);
    EXPECT_EQ(fixture.shown_commands(),
              (Lines{"cmake --preset dev", "cmake --build --preset dev", "ctest --preset dev"}));
    EXPECT_EQ(ctest_run(fixture).working_dir, fixture.root);
    EXPECT_TRUE(ctest_run(fixture).env.empty());
}

TEST(TestCommand, MemberBuildsItsTargetsAndSelectsItsLabel) {
    WorkspaceFixture fixture;
    fixture.add("core", MemberKind::static_library);
    fixture.configured("dev");
    TestRequest request;
    request.member = "core";

    (void)test(fixture, request);

    EXPECT_EQ(fixture.shown_commands(),
              (Lines{"cmake --build --preset dev --target core core_tests core_example_basic",
                     "ctest --preset dev -L ^core$"}));
}

TEST(TestCommand, FilterAndExtraArgumentsGoToCtest) {
    WorkspaceFixture fixture;
    fixture.configured("release");
    TestRequest request;
    request.profile.release = true;
    request.filter = "Greet.*";
    request.ctest_args = {"--repeat", "until-fail:3", "-j", "2"};

    (void)test(fixture, request);

    EXPECT_EQ(
        fixture.harness.runner.commands().at(1).args,
        (Lines{"--preset", "release", "-R", "Greet.*", "--repeat", "until-fail:3", "-j", "2"}));
}

TEST(TestCommand, WarnsWhenTheFilterMatchesNoTests) {
    WorkspaceFixture fixture;
    fixture.configured("dev");
    fixture.harness.runner.script_output("ctest", "Test project /w/build/dev\n\nTotal Tests: 0\n");
    TestRequest request;
    request.filter = "Nothing.*";

    const int code = test(fixture, request);

    EXPECT_EQ(code, 0);
    EXPECT_EQ(fixture.shown_commands(),
              (Lines{"cmake --build --preset dev", "ctest --preset dev -R Nothing.*",
                     "ctest --preset dev -R Nothing.* -N"}));
    EXPECT_NE(fixture.harness.console.err().find(
                  "warning: no test name matches `Nothing.*`, so no tests ran; list the names "
                  "with `brace test -- -N`\n"),
              std::string::npos)
        << fixture.harness.console.err();
}

TEST(TestCommand, DoesNotWarnWhenTheFilterMatchesTests) {
    WorkspaceFixture fixture;
    fixture.configured("dev");
    fixture.harness.runner.script_output("ctest", "  Test #1: demo.Greet.SaysHello\n\n"
                                                  "Total Tests: 1\n");
    TestRequest request;
    request.filter = "Greet.*";

    (void)test(fixture, request);

    EXPECT_EQ(fixture.harness.console.err().find("warning:"), std::string::npos)
        << fixture.harness.console.err();
}

// ctest writes the JUnit file even with -N, so a second run carrying the user's
// `--output-junit` replaces the real report with one that lists no tests.
TEST(TestCommand, CountingTheFilteredTestsLeavesTheUsersReportFilesAlone) {
    WorkspaceFixture fixture;
    fixture.configured("dev");
    fixture.harness.runner.script_output("ctest", "Test project /w/build/dev\n\nTotal Tests: 2\n");
    TestRequest request;
    request.filter = "Greet.*";
    request.ctest_args = {"--output-junit", "report.xml", "--output-log", "ctest.log"};

    (void)test(fixture, request);

    const std::vector<brace::Command>& commands = fixture.harness.runner.commands();
    ASSERT_GE(commands.size(), 2U);
    EXPECT_EQ(commands.at(1).args, (Lines{"--preset", "dev", "-R", "Greet.*", "--output-junit",
                                          "report.xml", "--output-log", "ctest.log"}));
    for (std::size_t index = 2; index < commands.size(); ++index) {
        const Lines& args = commands.at(index).args;
        EXPECT_EQ(std::find(args.begin(), args.end(), "--output-junit"), args.end())
            << brace::display_command(commands.at(index));
        EXPECT_EQ(std::find(args.begin(), args.end(), "--output-log"), args.end())
            << brace::display_command(commands.at(index));
    }
}

TEST(TestCommand, CountingTheFilteredTestsKeepsTheArgumentsThatChooseTests) {
    WorkspaceFixture fixture;
    fixture.configured("dev");
    fixture.harness.runner.script_output("ctest", "Test project /w/build/dev\n\nTotal Tests: 2\n");
    TestRequest request;
    request.filter = "Greet.*";
    request.ctest_args = {"-j",  "4",     "-E", "Slow", "--output-on-failure",
                          "-LE", "flaky", "-U", "-O",   "ctest.log"};

    (void)test(fixture, request);

    EXPECT_EQ(
        fixture.harness.runner.commands().back().args,
        (Lines{"--preset", "dev", "-R", "Greet.*", "-E", "Slow", "-LE", "flaky", "-U", "-N"}));
}

TEST(TestCommand, CountingTheFilteredTestsKeepsSelectingOptionsWrittenWithAnEqualsSign) {
    WorkspaceFixture fixture;
    fixture.configured("dev");
    fixture.harness.runner.script_output("ctest", "Test project /w/build/dev\n\nTotal Tests: 2\n");
    TestRequest request;
    request.filter = "Greet.*";
    request.ctest_args = {"--exclude-regex=Slow", "-LE=flaky", "--output-junit=report.xml",
                          "--union"};

    (void)test(fixture, request);

    EXPECT_EQ(fixture.harness.runner.commands().back().args,
              (Lines{"--preset", "dev", "-R", "Greet.*", "--exclude-regex=Slow", "-LE=flaky",
                     "--union", "-N"}));
}

TEST(TestCommand, CountingTheFilteredTestsDropsOptionsThatOnlyStartLikeASelectingOne) {
    WorkspaceFixture fixture;
    fixture.configured("dev");
    fixture.harness.runner.script_output("ctest", "Test project /w/build/dev\n\nTotal Tests: 2\n");
    TestRequest request;
    request.filter = "Greet.*";
    request.ctest_args = {"-R=Fast",  "--tests-regexp=x",  "-Rx", "-Lx=y", "-O=ctest.log",
                          "-C=Debug", "--label-regex=core"};

    (void)test(fixture, request);

    EXPECT_EQ(fixture.harness.runner.commands().back().args,
              (Lines{"--preset", "dev", "-R", "Greet.*", "-R=Fast", "-C=Debug",
                     "--label-regex=core", "-N"}));
}

TEST(TestCommand, WarningForAMemberSaysNoTestOfThatMemberMatches) {
    WorkspaceFixture fixture;
    fixture.add("core", MemberKind::static_library);
    fixture.configured("dev");
    fixture.harness.runner.script_output("ctest", "Test project /w/build/dev\n\nTotal Tests: 0\n");
    TestRequest request;
    request.member = "core";
    request.filter = "Greet";

    (void)test(fixture, request);

    EXPECT_NE(fixture.harness.console.err().find(
                  "warning: no test of `core` matches `Greet`, so no tests ran; list the names "
                  "with `brace test -p core -- -N`\n"),
              std::string::npos)
        << fixture.harness.console.err();
}

TEST(TestCommand, DoesNotCountTestsAfterAFailedRun) {
    WorkspaceFixture fixture;
    fixture.configured("dev");
    fixture.harness.runner.script_exit_code("ctest", 8);
    TestRequest request;
    request.filter = "Greet.*";

    const int code = test(fixture, request);

    EXPECT_EQ(code, 8);
    EXPECT_EQ(fixture.shown_commands(),
              (Lines{"cmake --build --preset dev", "ctest --preset dev -R Greet.*"}));
}

TEST(TestCommand, PassesTheConfigurationToMultiConfigGenerators) {
    WorkspaceFixture fixture;
    fixture.configured("dev", "CMAKE_BUILD_TYPE:STRING=Debug\n"
                              "CMAKE_CONFIGURATION_TYPES:STRING=Debug;Release\n");

    (void)test(fixture, TestRequest{});

    EXPECT_EQ(fixture.shown_commands(),
              (Lines{"cmake --build --preset dev --config Debug", "ctest --preset dev -C Debug"}));
}

TEST(TestCommand, AddressAndUndefinedUseTheAsanPreset) {
    for (const Sanitizer sanitizer : {Sanitizer::address, Sanitizer::undefined}) {
        WorkspaceFixture fixture;

        (void)test(fixture, sanitized(sanitizer));

        EXPECT_EQ(
            fixture.shown_commands(),
            (Lines{"cmake --preset asan", "cmake --build --preset asan", "ctest --preset asan"}));
    }
}

TEST(TestCommand, ThreadUsesTsanAndMemoryUsesMsanOnLinux) {
    WorkspaceFixture thread_fixture;
    WorkspaceFixture memory_fixture;
    thread_fixture.configured("tsan");
    memory_fixture.configured("msan");

    (void)test(thread_fixture, sanitized(Sanitizer::thread));
    (void)test(memory_fixture, sanitized(Sanitizer::memory));

    EXPECT_EQ(thread_fixture.shown_commands(),
              (Lines{"cmake --build --preset tsan", "ctest --preset tsan"}));
    EXPECT_EQ(memory_fixture.shown_commands(),
              (Lines{"cmake --build --preset msan", "ctest --preset msan"}));
}

TEST(TestCommand, SanitizeTakesPrecedenceOverProfileFlags) {
    WorkspaceFixture fixture;
    fixture.configured("asan");
    TestRequest request = sanitized(Sanitizer::address);
    request.profile.release = true;

    (void)test(fixture, request);

    EXPECT_EQ(ctest_run(fixture).args, (Lines{"--preset", "asan"}));
}

TEST(TestCommand, SanitizerUnavailableOnTheHostIsAnErrorNamingTheReason) {
    WorkspaceFixture fixture;
    fixture.host = HostInfo{.os = HostOs::macos, .arm64 = true};

    try {
        (void)test(fixture, sanitized(Sanitizer::memory));
        ADD_FAILURE() << "expected an error";
    } catch (const Error& error) {
        EXPECT_STREQ(error.what(),
                     "MemorySanitizer needs Clang on Linux and is not available on macOS; use the "
                     "`asan` preset (`brace test --sanitize address`) instead");
    }
    EXPECT_TRUE(fixture.harness.runner.commands().empty());
}

TEST(TestCommand, SetsSanitizerOptionsForTheTestRun) {
    WorkspaceFixture fixture;
    fixture.configured("asan");

    (void)test(fixture, sanitized(Sanitizer::address));

    EXPECT_EQ(ctest_run(fixture).env,
              (Variables{{"ASAN_OPTIONS", "halt_on_error=1:print_stacktrace=1:detect_leaks=1"},
                         {"UBSAN_OPTIONS", "halt_on_error=1:print_stacktrace=1"}}));
    EXPECT_TRUE(fixture.harness.runner.commands().front().env.empty());
}

TEST(TestCommand, KeepsSanitizerOptionsTheUserSet) {
    WorkspaceFixture fixture;
    fixture.configured("asan");
    fixture.harness.env.set("ASAN_OPTIONS", "detect_leaks=0");
    fixture.harness.env.set("UBSAN_OPTIONS", "print_stacktrace=0");

    (void)test(fixture, sanitized(Sanitizer::address));

    EXPECT_TRUE(ctest_run(fixture).env.empty());
}

TEST(TestCommand, ASanitizerProfileAlsoGetsSanitizerOptions) {
    WorkspaceFixture fixture;
    fixture.configured("asan");
    TestRequest request;
    request.profile.profile = "asan";

    (void)test(fixture, request);

    EXPECT_EQ(ctest_run(fixture).env.size(), 2U);
}

TEST(TestCommand, DoesNotRunCtestWhenTheBuildFails) {
    WorkspaceFixture fixture;
    fixture.configured("dev");
    fixture.harness.runner.script_exit_code("cmake", 1);

    const int code = test(fixture, TestRequest{});

    EXPECT_EQ(code, 1);
    EXPECT_EQ(fixture.shown_commands(), (Lines{"cmake --build --preset dev"}));
}

TEST(TestCommand, ReturnsCtestsExitCode) {
    WorkspaceFixture fixture;
    fixture.configured("dev");
    fixture.harness.runner.script_exit_code("ctest", 8);

    EXPECT_EQ(test(fixture, TestRequest{}), 8);
}

TEST(TestCommand, MissingCtestIsAnError) {
    WorkspaceFixture fixture;
    fixture.configured("dev");
    fixture.harness.tools = FakeToolFinder{};
    fixture.harness.tools.add("cmake", fixture.harness.temp.path() / "fake-bin" / "cmake");

    try {
        (void)test(fixture, TestRequest{});
        ADD_FAILURE() << "expected an error";
    } catch (const Error& error) {
        EXPECT_STREQ(error.what(),
                     "ctest not found; install CMake 3.25 or newer and add it to PATH");
    }
}

} // namespace
} // namespace brace
