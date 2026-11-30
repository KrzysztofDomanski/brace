#include "bracelib/commands.hpp"
#include "bracelib/errors.hpp"
#include "bracelib/host.hpp"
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

using Args = std::vector<std::string>;
using Lines = std::vector<std::string>;

int run(WorkspaceFixture& fixture, const RunRequest& request) {
    Context ctx = fixture.context();
    return run_run(ctx, request);
}

std::string usage_message(WorkspaceFixture& fixture, const RunRequest& request) {
    try {
        (void)run(fixture, request);
    } catch (const UsageError& error) {
        return error.what();
    }
    return "no usage error";
}

TEST(RunCommand, BuildsAndRunsTheOnlyApp) {
    WorkspaceFixture fixture;
    fixture.configured("dev");
    const fs::path executable = fixture.built("dev", "demo.exe");

    const int code = run(fixture, RunRequest{});

    EXPECT_EQ(code, 0);
    const std::vector<Command>& commands = fixture.harness.runner.commands();
    ASSERT_EQ(commands.size(), 2U);
    EXPECT_EQ(display_command(commands.at(0)), "cmake --build --preset dev --target demo");
    EXPECT_EQ(commands.at(1).program, utf8_from_path(executable));
    EXPECT_TRUE(commands.at(1).args.empty());
    EXPECT_TRUE(commands.at(1).working_dir.empty());
}

TEST(RunCommand, ConfiguresFirstWhenNeeded) {
    WorkspaceFixture fixture;
    (void)fixture.built("dev", "demo");

    (void)run(fixture, RunRequest{});

    const Lines shown = fixture.shown_commands();
    ASSERT_EQ(shown.size(), 3U);
    EXPECT_EQ(shown.at(0), "cmake --preset dev");
    EXPECT_EQ(shown.at(1), "cmake --build --preset dev --target demo");
}

TEST(RunCommand, PassesArgumentsUnchanged) {
    WorkspaceFixture fixture;
    fixture.configured("dev");
    (void)fixture.built("dev", "demo.exe");
    RunRequest request;
    request.args = {"a", "b c", "--", "-q", "", "\"quoted\""};

    (void)run(fixture, request);

    EXPECT_EQ(fixture.harness.runner.commands().back().args,
              (Args{"a", "b c", "--", "-q", "", "\"quoted\""}));
}

TEST(RunCommand, ReturnsTheProgramsExitCode) {
    WorkspaceFixture fixture;
    fixture.configured("dev");
    const fs::path executable = fixture.built("dev", "demo.exe");
    fixture.harness.runner.script_exit_code(utf8_from_path(executable), 42);

    EXPECT_EQ(run(fixture, RunRequest{}), 42);
}

TEST(RunCommand, DoesNotRunWhenTheBuildFails) {
    WorkspaceFixture fixture;
    fixture.configured("dev");
    (void)fixture.built("dev", "demo.exe");
    fixture.harness.runner.script_exit_code("cmake", 1);

    const int code = run(fixture, RunRequest{});

    EXPECT_EQ(code, 1);
    EXPECT_EQ(fixture.shown_commands(), (Lines{"cmake --build --preset dev --target demo"}));
}

TEST(RunCommand, SeveralAppsWithoutMemberIsAUsageErrorListingThem) {
    WorkspaceFixture fixture;
    fixture.add("server", MemberKind::app);

    const std::string message = usage_message(fixture, RunRequest{});

    EXPECT_EQ(message, "the workspace has several apps; choose one with -p: demo, server");
    EXPECT_TRUE(fixture.harness.runner.commands().empty());
}

TEST(RunCommand, MemberChoosesTheApp) {
    WorkspaceFixture fixture;
    fixture.add("server", MemberKind::app);
    fixture.configured("release");
    const fs::path executable = fixture.built("release", "server");
    RunRequest request;
    request.member = "server";
    request.profile.release = true;

    (void)run(fixture, request);

    const std::vector<Command>& commands = fixture.harness.runner.commands();
    ASSERT_EQ(commands.size(), 2U);
    EXPECT_EQ(display_command(commands.at(0)), "cmake --build --preset release --target server");
    EXPECT_EQ(commands.at(1).program, utf8_from_path(executable));
}

TEST(RunCommand, ExampleRunsTheOnlyLibrarysExample) {
    WorkspaceFixture fixture(MemberKind::static_library);
    fixture.configured("dev");
    const fs::path executable = fixture.built("dev", "demo_example_basic.exe");
    RunRequest request;
    request.example = "basic";

    (void)run(fixture, request);

    const std::vector<Command>& commands = fixture.harness.runner.commands();
    ASSERT_EQ(commands.size(), 2U);
    EXPECT_EQ(display_command(commands.at(0)),
              "cmake --build --preset dev --target demo_example_basic");
    EXPECT_EQ(commands.at(1).program, utf8_from_path(executable));
}

TEST(RunCommand, ExampleWithSeveralLibrariesNeedsMember) {
    WorkspaceFixture fixture(MemberKind::static_library);
    fixture.add("plug", MemberKind::shared_library);
    RunRequest request;
    request.example = "basic";

    EXPECT_EQ(usage_message(fixture, request),
              "the workspace has several libraries; choose one with -p: demo, plug");
}

TEST(RunCommand, ExampleWhoseBuildFailsListsTheExamplesTheLibraryAdds) {
    WorkspaceFixture fixture(MemberKind::static_library);
    fixture.configured("dev");
    fixture.harness.runner.script_exit_code("cmake", 1);
    RunRequest request;
    request.example = "stress";

    const int code = run(fixture, request);

    EXPECT_EQ(code, 1);
    EXPECT_EQ(fixture.shown_commands(),
              (Lines{"cmake --build --preset dev --target demo_example_stress"}));
    EXPECT_NE(fixture.harness.console.err().find(
                  "warning: libs/demo/CMakeLists.txt adds no example named `stress`; the "
                  "examples it adds: basic\n"),
              std::string::npos)
        << fixture.harness.console.err();
}

TEST(RunCommand, ExampleWhoseBuildFailsInALibraryWithoutExamplesSaysHowToAddOne) {
    WorkspaceFixture fixture(MemberKind::static_library);
    write_file(fixture.root / "libs" / "demo" / "CMakeLists.txt",
               "brace_add_library(demo STATIC SOURCES src/demo.cpp)\n");
    fixture.configured("dev");
    fixture.harness.runner.script_exit_code("cmake", 1);
    RunRequest request;
    request.example = "basic";

    const int code = run(fixture, request);

    EXPECT_EQ(code, 1);
    EXPECT_NE(fixture.harness.console.err().find(
                  "warning: libs/demo/CMakeLists.txt adds no examples for `demo`; add one there "
                  "with brace_add_example()\n"),
              std::string::npos)
        << fixture.harness.console.err();
}

TEST(RunCommand, FailedBuildOfAnExampleTheLibraryAddsGetsNoNote) {
    WorkspaceFixture fixture(MemberKind::static_library);
    fixture.configured("dev");
    fixture.harness.runner.script_exit_code("cmake", 2);
    RunRequest request;
    request.example = "basic";

    const int code = run(fixture, request);

    EXPECT_EQ(code, 2);
    EXPECT_EQ(fixture.harness.console.err().find("warning:"), std::string::npos)
        << fixture.harness.console.err();
}

TEST(RunCommand, RunsAnExampleAddedFromASubfolder) {
    WorkspaceFixture fixture(MemberKind::static_library);
    write_file(fixture.root / "libs" / "demo" / "CMakeLists.txt",
               "brace_add_library(demo STATIC SOURCES src/demo.cpp)\n"
               "add_subdirectory(examples)\n");
    write_file(fixture.root / "libs" / "demo" / "examples" / "CMakeLists.txt",
               "brace_add_example(demo stress stress.cpp)\n");
    fixture.configured("dev");
    const fs::path executable = fixture.built("dev", "demo_example_stress.exe");
    RunRequest request;
    request.example = "stress";

    const int code = run(fixture, request);

    EXPECT_EQ(code, 0);
    const std::vector<Command>& commands = fixture.harness.runner.commands();
    ASSERT_EQ(commands.size(), 2U);
    EXPECT_EQ(display_command(commands.at(0)),
              "cmake --build --preset dev --target demo_example_stress");
    EXPECT_EQ(commands.at(1).program, utf8_from_path(executable));
}

TEST(RunCommand, RunsAnExampleMadeWithAPlainAddExecutable) {
    WorkspaceFixture fixture(MemberKind::static_library);
    write_file(fixture.root / "libs" / "demo" / "CMakeLists.txt",
               "brace_add_library(demo STATIC SOURCES src/demo.cpp)\n"
               "add_executable(demo_example_stress examples/stress.cpp)\n"
               "target_link_libraries(demo_example_stress PRIVATE demo)\n");
    fixture.configured("dev");
    const fs::path executable = fixture.built("dev", "demo_example_stress.exe");
    RunRequest request;
    request.example = "stress";

    const int code = run(fixture, request);

    EXPECT_EQ(code, 0);
    const std::vector<Command>& commands = fixture.harness.runner.commands();
    ASSERT_EQ(commands.size(), 2U);
    EXPECT_EQ(display_command(commands.at(0)),
              "cmake --build --preset dev --target demo_example_stress");
    EXPECT_EQ(commands.at(1).program, utf8_from_path(executable));
}

TEST(RunCommand, ExampleAddedInAWayBraceCannotReadIsLeftToTheBuild) {
    WorkspaceFixture fixture(MemberKind::static_library);
    write_file(fixture.root / "libs" / "demo" / "CMakeLists.txt",
               "brace_add_example(${name} stress examples/stress.cpp)\n");
    fixture.configured("dev");
    (void)fixture.built("dev", "demo_example_stress.exe");
    RunRequest request;
    request.example = "stress";

    (void)run(fixture, request);

    EXPECT_EQ(display_command(fixture.harness.runner.commands().front()),
              "cmake --build --preset dev --target demo_example_stress");
}

TEST(RunCommand, FindsTheExecutableOfAMultiConfigBuild) {
    WorkspaceFixture fixture;
    fixture.configured("dev", "CMAKE_BUILD_TYPE:STRING=Debug\n"
                              "CMAKE_CONFIGURATION_TYPES:STRING=Debug;Release\n");
    const fs::path executable = fixture.built("dev", fs::path("Debug") / "demo.exe");

    (void)run(fixture, RunRequest{});

    const std::vector<Command>& commands = fixture.harness.runner.commands();
    ASSERT_EQ(commands.size(), 2U);
    EXPECT_EQ(display_command(commands.at(0)),
              "cmake --build --preset dev --config Debug --target demo");
    EXPECT_EQ(commands.at(1).program, utf8_from_path(executable));
}

TEST(RunCommand, MissingExecutableAfterTheBuildIsAnError) {
    WorkspaceFixture fixture;
    fixture.configured("dev");

    try {
        (void)run(fixture, RunRequest{});
        ADD_FAILURE() << "expected an error";
    } catch (const Error& error) {
        EXPECT_STREQ(error.what(), "built `demo` but found no executable for it in build/dev/bin; "
                                   "check that the target is an executable");
    }
}

TEST(RunCommand, DryRunShowsWhereTheExecutableWouldBe) {
    WorkspaceFixture fixture;
    fixture.dry_run = true;
    fixture.host = HostInfo{.os = HostOs::windows, .arm64 = false};
    RunRequest request;
    request.args = {"x"};

    (void)run(fixture, request);

    const std::vector<Command>& commands = fixture.harness.runner.commands();
    ASSERT_EQ(commands.size(), 3U);
    EXPECT_EQ(commands.at(2).program,
              utf8_from_path(fixture.root / "build" / "dev" / "bin" / "demo.exe"));
    EXPECT_EQ(commands.at(2).args, (Args{"x"}));
}

TEST(RunCommand, MemberChoosesTheLibraryWhoseExampleRuns) {
    WorkspaceFixture fixture(MemberKind::static_library);
    fixture.add("plug", MemberKind::shared_library);
    fixture.configured("dev");
    const fs::path executable = fixture.built("dev", "plug_example_basic.exe");
    RunRequest request;
    request.member = "plug";
    request.example = "basic";
    request.args = {"x y"};

    (void)run(fixture, request);

    const std::vector<Command>& commands = fixture.harness.runner.commands();
    ASSERT_EQ(commands.size(), 2U);
    EXPECT_EQ(display_command(commands.at(0)),
              "cmake --build --preset dev --target plug_example_basic");
    EXPECT_EQ(commands.at(1).program, utf8_from_path(executable));
    EXPECT_EQ(commands.at(1).args, (Args{"x y"}));
}

} // namespace
} // namespace brace
