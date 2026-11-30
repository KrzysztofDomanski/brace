#include "bracelib/errors.hpp"
#include "bracelib/process.hpp"
#include "bracelib/windows_args.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace std::string_literals;

using brace::make_command;

TEST(MakeCommand, InheritsTheEnvironmentUnchanged) {
    const brace::Command command = make_command("ctest", {"--preset", "dev"}, "/w");

    EXPECT_EQ(command.program, "ctest");
    EXPECT_EQ(command.args, (std::vector<std::string>{"--preset", "dev"}));
    EXPECT_EQ(command.working_dir, std::filesystem::path("/w"));
    EXPECT_TRUE(command.env.empty());
    EXPECT_TRUE(command.unset_env.empty());
}

TEST(DisplayCommand, JoinsProgramAndArgumentsWithSpaces) {
    const brace::Command command = make_command("cmake", {"--build", "--preset", "dev"});

    EXPECT_EQ(brace::display_command(command), "cmake --build --preset dev");
}

TEST(DisplayCommand, QuotesArgumentsWithWhitespace) {
    const brace::Command command =
        make_command("C:/Program Files/CMake/bin/cmake.exe", {"-S", "my project", "tab\there"});

    EXPECT_EQ(brace::display_command(command),
              "\"C:/Program Files/CMake/bin/cmake.exe\" -S \"my project\" \"tab\there\"");
}

TEST(DisplayCommand, QuotesTheSameCharactersAsTheWindowsCommandLine) {
    const brace::Command command = make_command("app", {"a\nb", "a\vb", "a\rb"});

    EXPECT_EQ(brace::display_command(command), "app \"a\nb\" \"a\vb\" \"a\rb\"");
}

// Regression: the display quoting and the Windows quoting once used different character sets, so
// the echoed command could show different argument boundaries from the real command line.
TEST(DisplayCommand, QuotesAnArgumentExactlyWhenTheWindowsCommandLineDoes) {
    for (int code = 1; code < 128; ++code) {
        const std::string argument = "a"s + static_cast<char>(code) + "b";

        const bool display_quotes =
            brace::display_command(make_command("app", {argument})) != "app " + argument;
        const bool windows_quotes = brace::quote_windows_argument(argument) != argument;

        EXPECT_EQ(display_quotes, windows_quotes) << "character code " << code;
    }
}

TEST(DisplayCommand, QuotesEmptyArguments) {
    const brace::Command command = make_command("app", {""});

    EXPECT_EQ(brace::display_command(command), "app \"\"");
}

TEST(DisplayCommand, EscapesQuotesInsideArguments) {
    const brace::Command command = make_command("app", {R"(say "hi")"});
    // Outside EXPECT_EQ: MSVC misreads a raw string holding quotes inside a macro argument.
    const std::string expected = R"(app "say \"hi\"")";

    EXPECT_EQ(brace::display_command(command), expected);
}

TEST(DisplayCommand, LeavesBackslashesAlone) {
    const brace::Command command = make_command("app", {R"(C:\work\x)"});

    EXPECT_EQ(brace::display_command(command), R"(app C:\work\x)");
}

TEST(DisplayCommand, ShowsOnlyTheProgramWhenThereAreNoArguments) {
    EXPECT_EQ(brace::display_command(make_command("ninja", {})), "ninja");
}

TEST(ValidateCommand, AcceptsEmptyArgumentsAndEmptyEnvironmentValues) {
    brace::Command command = make_command("cmake", {"--build", "--preset", "dev", ""});
    command.env = {{"ASAN_OPTIONS", "halt_on_error=1"}, {"EMPTY", ""}};

    EXPECT_NO_THROW(brace::validate_command(command));
}

TEST(ValidateCommand, RejectsAnEmptyProgram) {
    EXPECT_THROW(brace::validate_command(make_command("", {"x"})), brace::Error);
}

TEST(ValidateCommand, RejectsANulInTheProgram) {
    EXPECT_THROW(brace::validate_command(make_command("cm\0ake"s, {})), brace::Error);
}

TEST(ValidateCommand, RejectsANulInAnArgument) {
    EXPECT_THROW(brace::validate_command(make_command("cmake", {"a\0b"s})), brace::Error);
}

TEST(ValidateCommand, RejectsEnvironmentNamesTheOsCannotStore) {
    for (const std::string& name : {""s, "A=B"s, "A\0B"s}) {
        brace::Command command = make_command("cmake", {});
        command.env = {{name, "value"}};

        EXPECT_THROW(brace::validate_command(command), brace::Error) << name;
    }
}

TEST(ValidateCommand, RejectsANulInTheWorkingDirectory) {
    brace::Command command = make_command("cmake", {});
    const std::filesystem::path::string_type with_nul{'w', 'o', 'r', 'k', '\0', 'x'};
    command.working_dir = std::filesystem::path(with_nul);

    EXPECT_THROW(brace::validate_command(command), brace::Error);
}

TEST(ValidateCommand, NamesTheProgramWhenTheWorkingDirectoryHasANul) {
    brace::Command command = make_command("cmake", {});
    const std::filesystem::path::string_type with_nul{'w', 'o', 'r', 'k', '\0', 'x'};
    command.working_dir = std::filesystem::path(with_nul);

    try {
        brace::validate_command(command);
        FAIL() << "expected brace::Error";
    } catch (const brace::Error& error) {
        EXPECT_STREQ(error.what(), "the working directory for `cmake` contains a NUL character");
    }
}

TEST(ValidateCommand, AcceptsAnEmptyWorkingDirectory) {
    const brace::Command command = make_command("cmake", {"--version"});

    EXPECT_NO_THROW(brace::validate_command(command));
}

TEST(ValidateCommand, RejectsANulInAnEnvironmentValue) {
    brace::Command command = make_command("cmake", {});
    command.env = {{"NAME", "a\0b"s}};

    EXPECT_THROW(brace::validate_command(command), brace::Error);
}

TEST(RecordingProcessRunner, RecordsArgvWorkingDirAndEnvironment) {
    brace::RecordingProcessRunner runner;
    brace::Command command = make_command("ctest", {"--preset", "asan"});
    command.working_dir = std::filesystem::path("work") / "demo";
    command.env = {{"ASAN_OPTIONS", "halt_on_error=1"}};

    const int exit_code = runner.run(command);

    EXPECT_EQ(exit_code, 0);
    ASSERT_EQ(runner.commands().size(), 1U);
    const brace::Command& recorded = runner.commands().front();
    EXPECT_EQ(recorded.program, "ctest");
    EXPECT_EQ(recorded.args, (std::vector<std::string>{"--preset", "asan"}));
    EXPECT_EQ(recorded.working_dir, std::filesystem::path("work") / "demo");
    EXPECT_EQ(recorded.env, (std::vector<std::pair<std::string, std::string>>{
                                {"ASAN_OPTIONS", "halt_on_error=1"}}));
}

TEST(RecordingProcessRunner, KeepsCommandsInTheOrderTheyRan) {
    brace::RecordingProcessRunner runner;

    runner.run(make_command("cmake", {"--preset", "dev"}));
    runner.capture(make_command("git", {"--version"}));
    runner.run(make_command("ctest", {}));

    ASSERT_EQ(runner.commands().size(), 3U);
    EXPECT_EQ(runner.commands().at(0).program, "cmake");
    EXPECT_EQ(runner.commands().at(1).program, "git");
    EXPECT_EQ(runner.commands().at(2).program, "ctest");
}

TEST(RecordingProcessRunner, ReturnsTheScriptedExitCodeForThatProgramOnly) {
    brace::RecordingProcessRunner runner;
    runner.script_exit_code("ctest", 8);

    const int ctest_exit = runner.run(make_command("ctest", {}));
    const int cmake_exit = runner.run(make_command("cmake", {}));

    EXPECT_EQ(ctest_exit, 8);
    EXPECT_EQ(cmake_exit, 0);
}

TEST(RecordingProcessRunner, CaptureReturnsScriptedOutputAndExitCode) {
    brace::RecordingProcessRunner runner;
    runner.script_output("git", "git version 2.47.0\n");
    runner.script_exit_code("git", 3);

    const brace::CapturedOutput captured = runner.capture(make_command("git", {"--version"}));

    EXPECT_EQ(captured.exit_code, 3);
    EXPECT_EQ(captured.output, "git version 2.47.0\n");
}

TEST(RecordingProcessRunner, CaptureOfAnUnscriptedProgramIsEmptyAndSucceeds) {
    brace::RecordingProcessRunner runner;

    const brace::CapturedOutput captured = runner.capture(make_command("ninja", {"--version"}));

    EXPECT_EQ(captured.exit_code, 0);
    EXPECT_EQ(captured.output, "");
}

TEST(RecordingProcessRunner, LaterScriptsReplaceEarlierOnes) {
    brace::RecordingProcessRunner runner;
    runner.script_exit_code("ctest", 8);
    runner.script_exit_code("ctest", 2);
    runner.script_output("ctest", "old");
    runner.script_output("ctest", "new");

    const brace::CapturedOutput captured = runner.capture(make_command("ctest", {}));

    EXPECT_EQ(captured.exit_code, 2);
    EXPECT_EQ(captured.output, "new");
}

TEST(RecordingProcessRunner, ScriptsMatchTheProgramExactly) {
    brace::RecordingProcessRunner runner;
    runner.script_exit_code("cmake", 1);

    const int exit_code = runner.run(make_command("/usr/bin/cmake", {}));

    EXPECT_EQ(exit_code, 0);
}

TEST(RecordingProcessRunner, PassesNegativeAndLargeExitCodesThrough) {
    brace::RecordingProcessRunner runner;
    runner.script_exit_code("crash", -1073741819);
    runner.script_exit_code("signal", 137);

    EXPECT_EQ(runner.run(make_command("crash", {})), -1073741819);
    EXPECT_EQ(runner.run(make_command("signal", {})), 137);
}

TEST(RecordingProcessRunner, CaptureRejectsACommandARealRunnerWouldReject) {
    brace::RecordingProcessRunner runner;
    brace::Command command = make_command("cmake", {});
    command.env = {{"A=B", "x"}};

    EXPECT_THROW(static_cast<void>(runner.capture(command)), brace::Error);
    EXPECT_TRUE(runner.commands().empty());
}

TEST(ValidateCommand, RejectsAnUnsetNameTheOperatingSystemCannotCarry) {
    for (const std::string& name : {std::string(), std::string("A=B")}) {
        brace::Command command = make_command("cmake", {});
        command.unset_env = {name};

        EXPECT_THROW(brace::validate_command(command), brace::Error) << name;
    }
}

TEST(RecordingProcessRunner, KeepsArgumentsWithShellCharactersAsSeparateArguments) {
    brace::RecordingProcessRunner runner;
    const std::vector<std::string> args{"a; rm -rf /", "$(whoami)", "x && y", "%PATH%", ""};

    runner.run(make_command("app", args));

    ASSERT_EQ(runner.commands().size(), 1U);
    EXPECT_EQ(runner.commands().front().args, args);
}

TEST(RecordingProcessRunner, RejectsACommandARealRunnerWouldReject) {
    brace::RecordingProcessRunner runner;

    EXPECT_THROW(runner.run(make_command("", {})), brace::Error);
    EXPECT_TRUE(runner.commands().empty());
}

} // namespace
