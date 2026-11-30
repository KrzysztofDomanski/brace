#include "bracelib/environment.hpp"
#include "bracelib/errors.hpp"
#include "bracelib/host.hpp"
#include "bracelib/process.hpp"
#include "bracelib/tools.hpp"
#include "bracelib/utf8.hpp"
#include "support/fake_tool_finder.hpp"
#include "support/temp_dir.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

// The only unit tests that start real processes. They run CMake, which building brace requires,
// so it is always on PATH.

namespace {

namespace fs = std::filesystem;

bool is_windows_host() {
    return brace::detect_host().os == brace::HostOs::windows;
}

brace::Command make_command(std::string program, std::vector<std::string> args) {
    brace::Command command;
    command.program = std::move(program);
    command.args = std::move(args);
    return command;
}

// cmake -E echo ends its output with a line break; some platforms write it as CRLF.
std::string without_line_end(std::string text) {
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) {
        text.pop_back();
    }
    return text;
}

std::vector<std::string> lines_of(const std::string& text) {
    std::vector<std::string> lines;
    std::istringstream stream(text);
    for (std::string line; std::getline(stream, line);) {
        lines.push_back(without_line_end(line));
    }
    return lines;
}

// Lines of `cmake -E environment` output that set `name`, compared without regard to case
// because Windows variable names are case-insensitive.
std::vector<std::string> lines_setting(const std::string& output, std::string_view name) {
    const auto lower = [](std::string text) {
        for (char& c : text) {
            if (c >= 'A' && c <= 'Z') {
                c = static_cast<char>(c - 'A' + 'a');
            }
        }
        return text;
    };
    const std::string prefix = lower(std::string(name) + "=");
    std::vector<std::string> matching;
    for (const std::string& line : lines_of(output)) {
        if (lower(line).starts_with(prefix)) {
            matching.push_back(line);
        }
    }
    return matching;
}

fs::path write_file(const fs::path& file, std::string_view content) {
    std::ofstream(file, std::ios::binary) << content;
    return file;
}

// The message an Error thrown by `action` carries, or a note that nothing was thrown.
template <typename Action>
std::string error_message(Action action) {
    try {
        action();
    } catch (const brace::Error& error) {
        return error.what();
    }
    return "no error thrown";
}

class SystemProcessRunnerTest : public ::testing::Test {
protected:
    brace::SystemEnvironment env_;
    brace::PathToolFinder tools_{env_, brace::detect_host().os};
    brace::SystemProcessRunner runner_{tools_};
};

TEST_F(SystemProcessRunnerTest, PassesArgumentsWithSpacesAndQuotesUnchanged) {
    const std::vector<std::string> arguments{
        "two words",
        R"(say "hi")",
        R"(C:\folder with space\)",
        R"(back\"quote)",
        R"(back\\)",
        "",
        "tab\there",
        R"(%PATH%)",
        "a & b | c",
        R"($HOME)",
        "z\xc5\xbc\xc3\xb3\xc5\x82w",
    };
    brace::Command command = make_command("cmake", {"-E", "echo"});
    command.args.insert(command.args.end(), arguments.begin(), arguments.end());

    const brace::CapturedOutput captured = runner_.capture(command);

    EXPECT_EQ(captured.exit_code, 0);
    EXPECT_EQ(without_line_end(captured.output),
              "two words say \"hi\" C:\\folder with space\\ back\\\"quote back\\\\  tab\there "
              "%PATH% a & b | c $HOME z\xc5\xbc\xc3\xb3\xc5\x82w");
}

TEST_F(SystemProcessRunnerTest, ReturnsNonZeroWhenTheChildFails) {
    const int exit_code = runner_.run(make_command("cmake", {"-E", "false"}));

    EXPECT_NE(exit_code, 0);
}

TEST_F(SystemProcessRunnerTest, ReturnsZeroWhenTheChildSucceeds) {
    const int exit_code = runner_.run(make_command("cmake", {"-E", "true"}));

    EXPECT_EQ(exit_code, 0);
}

// cmake_language(EXIT) needs CMake 3.29; older versions print a marker and the test skips.
class ExitCodeTest : public SystemProcessRunnerTest {
protected:
    static constexpr int scripted_exit_code = 7;

    void SetUp() override {
        script_ = write_file(temp_.path() / "exit.cmake", "if(CMAKE_VERSION VERSION_LESS 3.29)\n"
                                                          "  message(\"cmake too old\")\n"
                                                          "  return()\n"
                                                          "endif()\n"
                                                          "cmake_language(EXIT 7)\n");
        const brace::CapturedOutput probe = runner_.capture(command());
        if (probe.output.find("cmake too old") != std::string::npos) {
            GTEST_SKIP() << "cmake_language(EXIT) needs CMake 3.29 or newer";
        }
    }

    [[nodiscard]] brace::Command command() const {
        return make_command("cmake", {"-P", brace::utf8_from_path(script_)});
    }

    brace::TempDir temp_;
    fs::path script_;
};

TEST_F(ExitCodeTest, RunReturnsTheChildExitCodeUnchanged) {
    EXPECT_EQ(runner_.run(command()), scripted_exit_code);
}

TEST_F(ExitCodeTest, CaptureReturnsTheChildExitCodeUnchanged) {
    EXPECT_EQ(runner_.capture(command()).exit_code, scripted_exit_code);
}

TEST_F(SystemProcessRunnerTest, ReportsADeathBySignalAs128PlusTheSignal) {
    if (is_windows_host()) {
        GTEST_SKIP() << "Windows has no signals";
    }
    constexpr int sigterm = 15;

    const int exit_code = runner_.run(make_command("sh", {"-c", "kill -TERM $$"}));

    EXPECT_EQ(exit_code, 128 + sigterm);
}

TEST_F(SystemProcessRunnerTest, CaptureMergesStderrIntoTheOutput) {
    const brace::CapturedOutput captured =
        runner_.capture(make_command("cmake", {"-E", "cat", "brace-missing-file.txt"}));

    EXPECT_NE(captured.exit_code, 0);
    EXPECT_NE(captured.output.find("brace-missing-file.txt"), std::string::npos) << captured.output;
}

TEST_F(SystemProcessRunnerTest, RunsInTheGivenWorkingDirectory) {
    const brace::TempDir temp;
    write_file(temp.path() / "message.txt", "from the working directory");
    brace::Command command = make_command("cmake", {"-E", "cat", "message.txt"});
    command.working_dir = temp.path();

    const brace::CapturedOutput captured = runner_.capture(command);

    EXPECT_EQ(captured.exit_code, 0);
    EXPECT_EQ(captured.output, "from the working directory");
}

TEST_F(SystemProcessRunnerTest, PassesEnvironmentOverridesToTheChildOnly) {
    brace::Command command = make_command("cmake", {"-E", "environment"});
    command.env = {{"BRACE_TEST_VARIABLE", "two words = one value"}};

    const brace::CapturedOutput captured = runner_.capture(command);

    EXPECT_EQ(captured.exit_code, 0);
    EXPECT_EQ(lines_setting(captured.output, "BRACE_TEST_VARIABLE"),
              std::vector<std::string>{"BRACE_TEST_VARIABLE=two words = one value"});
    EXPECT_EQ(env_.get("BRACE_TEST_VARIABLE"), std::nullopt);
}

TEST_F(SystemProcessRunnerTest, KeepsTheRestOfTheEnvironment) {
    ASSERT_TRUE(env_.get("PATH").has_value());
    brace::Command command = make_command("cmake", {"-E", "environment"});
    command.env = {{"BRACE_TEST_VARIABLE", "1"}};

    const brace::CapturedOutput captured = runner_.capture(command);

    EXPECT_EQ(lines_setting(captured.output, "PATH").size(), 1U) << captured.output;
}

TEST_F(SystemProcessRunnerTest, AnOverrideReplacesTheInheritedVariable) {
    brace::Command command = make_command("cmake", {"-E", "environment"});
    command.env = {{"PATH", "replaced"}};

    const brace::CapturedOutput captured = runner_.capture(command);

    EXPECT_EQ(lines_setting(captured.output, "PATH"), std::vector<std::string>{"PATH=replaced"});
}

TEST_F(SystemProcessRunnerTest, RemovesAnUnsetVariableFromTheChildOnly) {
    ASSERT_TRUE(env_.get("PATH").has_value());
    brace::Command command = make_command("cmake", {"-E", "environment"});
    command.unset_env = {"PATH"};

    const brace::CapturedOutput captured = runner_.capture(command);

    EXPECT_EQ(captured.exit_code, 0);
    EXPECT_TRUE(lines_setting(captured.output, "PATH").empty()) << captured.output;
    EXPECT_TRUE(env_.get("PATH").has_value());
}

TEST_F(SystemProcessRunnerTest, AnOverrideWinsOverAnUnsetOfTheSameVariable) {
    brace::Command command = make_command("cmake", {"-E", "environment"});
    command.unset_env = {"BRACE_TEST_VARIABLE"};
    command.env = {{"BRACE_TEST_VARIABLE", "kept"}};

    const brace::CapturedOutput captured = runner_.capture(command);

    EXPECT_EQ(lines_setting(captured.output, "BRACE_TEST_VARIABLE"),
              std::vector<std::string>{"BRACE_TEST_VARIABLE=kept"});
}

TEST_F(SystemProcessRunnerTest, ThrowsWhenTheProgramIsNotFound) {
    EXPECT_THROW(runner_.run(make_command("brace-no-such-program", {})), brace::Error);
}

TEST(SystemProcessRunner, NeverRunsABatchFileOnWindows) {
    if (!is_windows_host()) {
        GTEST_SKIP() << "batch files exist only on Windows";
    }
    const brace::TempDir temp;
    const fs::path marker = temp.path() / "ran.txt";
    const fs::path batch = write_file(temp.path() / "tool.bat",
                                      "echo ran > \"" + brace::utf8_from_path(marker) + "\"\r\n");
    brace::FakeToolFinder tools;
    tools.add("tool", batch);
    brace::SystemProcessRunner runner(tools);

    const std::string message =
        error_message([&] { static_cast<void>(runner.run(make_command("tool", {}))); });

    EXPECT_EQ(message, "cannot start `" + brace::utf8_from_path(batch) +
                           "`: brace runs only .exe and .com files, not batch files or scripts; "
                           "use the path of the program's .exe");
    EXPECT_FALSE(fs::exists(marker));
}

TEST(SystemProcessRunner, NeverRunsACmdFileOrABatchFileWithOddSpellingOnWindows) {
    if (!is_windows_host()) {
        GTEST_SKIP() << "batch files exist only on Windows";
    }
    const brace::TempDir temp;
    const fs::path marker = temp.path() / "ran.txt";
    const std::string script = "echo ran > \"" + brace::utf8_from_path(marker) + "\"\r\n";
    const fs::path cmd = write_file(temp.path() / "tool.cmd", script);
    const fs::path upper = write_file(temp.path() / "TOOL2.BAT", script);
    write_file(temp.path() / "tool3.bat", script);
    // Win32 drops a trailing dot, so "tool3.bat." opens tool3.bat.
    const fs::path trailing_dot = temp.path() / "tool3.bat.";
    brace::FakeToolFinder tools;
    tools.add("cmd-tool", cmd);
    tools.add("upper-tool", upper);
    tools.add("dot-tool", trailing_dot);
    brace::SystemProcessRunner runner(tools);

    EXPECT_THROW(runner.run(make_command("cmd-tool", {})), brace::Error);
    EXPECT_THROW(runner.capture(make_command("upper-tool", {})), brace::Error);
    EXPECT_THROW(runner.run(make_command("dot-tool", {})), brace::Error);
    EXPECT_FALSE(fs::exists(marker));
}

TEST(SystemProcessRunner, ThrowsWhenAnExeFileIsNotAProgram) {
    if (!is_windows_host()) {
        GTEST_SKIP() << "the .exe check exists only on Windows";
    }
    const brace::TempDir temp;
    const fs::path fake = write_file(temp.path() / "fake.exe", "echo not a program\r\n");
    brace::FakeToolFinder tools;
    tools.add("fake", fake);
    brace::SystemProcessRunner runner(tools);

    EXPECT_THROW(runner.run(make_command("fake", {})), brace::Error);
}

TEST(SystemProcessRunner, AMissingBareNameSaysToInstallItOrFixPath) {
    const brace::FakeToolFinder tools;
    brace::SystemProcessRunner runner(tools);

    const std::string message = error_message(
        [&] { static_cast<void>(runner.capture(make_command("brace-no-such-program", {"x"}))); });

    EXPECT_EQ(message, "brace-no-such-program not found; install it or add its folder to PATH");
}

TEST(SystemProcessRunner, AMissingPathSaysToGiveAnExistingExecutable) {
    const brace::TempDir temp;
    const std::string program = brace::utf8_from_path(temp.path() / "clang-format.cmd");
    const brace::FakeToolFinder tools;
    brace::SystemProcessRunner runner(tools);

    const std::string message =
        error_message([&] { static_cast<void>(runner.run(make_command(program, {}))); });

    EXPECT_EQ(message, "`" + program +
                           "` is not a program brace can run; give the absolute path of an "
                           "existing executable (on Windows an .exe or .com file)");
}

TEST(SystemProcessRunner, ARelativePathIsReportedAsAPathNotAsMissingFromPath) {
    const brace::FakeToolFinder tools;
    brace::SystemProcessRunner runner(tools);

    const std::string message =
        error_message([&] { static_cast<void>(runner.run(make_command("tools/cmake", {}))); });

    EXPECT_TRUE(message.starts_with("`tools/cmake` is not a program brace can run")) << message;
}

TEST_F(SystemProcessRunnerTest, RunsAProgramGivenByAbsolutePath) {
    const std::optional<fs::path> cmake = tools_.find("cmake");
    ASSERT_TRUE(cmake.has_value());

    const brace::CapturedOutput captured =
        runner_.capture(make_command(brace::utf8_from_path(*cmake), {"-E", "echo", "absolute"}));

    EXPECT_EQ(captured.exit_code, 0);
    EXPECT_EQ(without_line_end(captured.output), "absolute");
}

TEST_F(SystemProcessRunnerTest, CaptureOfASilentChildIsEmpty) {
    const brace::CapturedOutput captured = runner_.capture(make_command("cmake", {"-E", "true"}));

    EXPECT_EQ(captured.exit_code, 0);
    EXPECT_EQ(captured.output, "");
}

// Far more than a pipe buffer holds, so the runner must read while the child writes.
TEST_F(SystemProcessRunnerTest, CapturesOutputLargerThanThePipeBufferExactly) {
    constexpr std::size_t size = 3U * 1024U * 1024U;
    std::string content;
    content.reserve(size);
    for (std::size_t i = 0; content.size() < size; ++i) {
        content += "line " + std::to_string(i) + "\n";
    }
    const brace::TempDir temp;
    const fs::path file = write_file(temp.path() / "big.txt", content);

    const brace::CapturedOutput captured =
        runner_.capture(make_command("cmake", {"-E", "cat", brace::utf8_from_path(file)}));

    EXPECT_EQ(captured.exit_code, 0);
    EXPECT_EQ(captured.output.size(), content.size());
    EXPECT_TRUE(captured.output == content);
}

TEST_F(SystemProcessRunnerTest, CapturesBinaryOutputByteForByte) {
    std::string content;
    for (int i = 0; i < 256; ++i) {
        content += static_cast<char>(i);
    }
    content += "\r\n\n\r\x1a end";
    const brace::TempDir temp;
    const fs::path file = write_file(temp.path() / "bytes.bin", content);

    const brace::CapturedOutput captured =
        runner_.capture(make_command("cmake", {"-E", "cat", brace::utf8_from_path(file)}));

    EXPECT_EQ(captured.exit_code, 0);
    EXPECT_TRUE(captured.output == content) << "captured " << captured.output.size() << " bytes";
}

TEST_F(SystemProcessRunnerTest, CaptureKeepsWhatTheChildWritesToBothStreams) {
    const brace::TempDir temp;
    const fs::path script =
        write_file(temp.path() / "both.cmake", "message(STATUS \"to stdout\")\n"
                                               "message(NOTICE \"to stderr\")\n");

    const brace::CapturedOutput captured =
        runner_.capture(make_command("cmake", {"-P", brace::utf8_from_path(script)}));

    EXPECT_EQ(captured.exit_code, 0);
    EXPECT_NE(captured.output.find("-- to stdout"), std::string::npos) << captured.output;
    EXPECT_NE(captured.output.find("to stderr"), std::string::npos) << captured.output;
}

TEST_F(SystemProcessRunnerTest, RunsInAWorkingDirectoryWithSpacesAndNonAsciiCharacters) {
    const brace::TempDir temp;
    const fs::path directory =
        temp.path() / brace::path_from_utf8("dir with space za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87");
    fs::create_directories(directory);
    write_file(directory / "message.txt", "found");
    brace::Command command = make_command("cmake", {"-E", "cat", "message.txt"});
    command.working_dir = directory;

    const brace::CapturedOutput captured = runner_.capture(command);

    EXPECT_EQ(captured.exit_code, 0);
    EXPECT_EQ(captured.output, "found");
}

TEST_F(SystemProcessRunnerTest, AMissingWorkingDirectoryIsReportedAsSuch) {
    const brace::TempDir temp;
    const fs::path missing = temp.path() / "missing";
    brace::Command command = make_command("cmake", {"-E", "true"});
    command.working_dir = missing;

    const std::string message = error_message([&] { static_cast<void>(runner_.run(command)); });

    EXPECT_EQ(message, "cannot run `cmake` in `" + brace::utf8_from_path(missing) +
                           "`: it is not an existing folder brace can use");
}

TEST_F(SystemProcessRunnerTest, CaptureRefusesAWorkingDirectoryThatIsAFileLikeRun) {
    const brace::TempDir temp;
    const fs::path file = write_file(temp.path() / "file.txt", "not a folder");
    brace::Command command = make_command("cmake", {"-E", "true"});
    command.working_dir = file;

    const std::string message = error_message([&] { static_cast<void>(runner_.capture(command)); });

    EXPECT_EQ(message, "cannot run `cmake` in `" + brace::utf8_from_path(file) +
                           "`: it is not an existing folder brace can use");
}

TEST_F(SystemProcessRunnerTest, PassesNonAsciiEnvironmentValues) {
    brace::Command command = make_command("cmake", {"-E", "environment"});
    command.env = {{"BRACE_TEST_VARIABLE", "za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87"}};

    const brace::CapturedOutput captured = runner_.capture(command);

    EXPECT_EQ(lines_setting(captured.output, "BRACE_TEST_VARIABLE"),
              std::vector<std::string>{"BRACE_TEST_VARIABLE=za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87"});
}

TEST_F(SystemProcessRunnerTest, PassesAnEmptyEnvironmentValue) {
    brace::Command command = make_command("cmake", {"-E", "environment"});
    command.env = {{"BRACE_TEST_VARIABLE", ""}};

    const brace::CapturedOutput captured = runner_.capture(command);

    EXPECT_EQ(lines_setting(captured.output, "BRACE_TEST_VARIABLE"),
              std::vector<std::string>{"BRACE_TEST_VARIABLE="});
}

TEST_F(SystemProcessRunnerTest, AnOverrideInDifferentCaseReplacesTheVariableOnWindows) {
    if (!is_windows_host()) {
        GTEST_SKIP() << "only Windows matches variable names without regard to case";
    }
    brace::Command command = make_command("cmake", {"-E", "environment"});
    command.env = {{"pAtH", "replaced"}};

    const brace::CapturedOutput captured = runner_.capture(command);

    EXPECT_EQ(lines_setting(captured.output, "PATH"), std::vector<std::string>{"pAtH=replaced"});
}

TEST_F(SystemProcessRunnerTest, AnUnsetInDifferentCaseRemovesTheVariableOnWindows) {
    if (!is_windows_host()) {
        GTEST_SKIP() << "only Windows matches variable names without regard to case";
    }
    brace::Command command = make_command("cmake", {"-E", "environment"});
    command.unset_env = {"pAtH"};

    const brace::CapturedOutput captured = runner_.capture(command);

    EXPECT_TRUE(lines_setting(captured.output, "PATH").empty()) << captured.output;
}

TEST_F(SystemProcessRunnerTest, TheLastOverrideOfAVariableWins) {
    brace::Command command = make_command("cmake", {"-E", "environment"});
    command.env = {{"BRACE_TEST_VARIABLE", "first"}, {"BRACE_TEST_VARIABLE", "second"}};

    const brace::CapturedOutput captured = runner_.capture(command);

    EXPECT_EQ(lines_setting(captured.output, "BRACE_TEST_VARIABLE"),
              std::vector<std::string>{"BRACE_TEST_VARIABLE=second"});
}

// Each capture must see the end of its own output even while other children hold pipes, which
// fails if a child inherits another capture's write end.
TEST_F(SystemProcessRunnerTest, ParallelCapturesEachGetTheirOwnOutput) {
    constexpr int thread_count = 4;
    std::vector<std::string> outputs(thread_count);
    std::vector<std::thread> threads;

    for (int i = 0; i < thread_count; ++i) {
        threads.emplace_back([this, i, &outputs] {
            const brace::CapturedOutput captured = runner_.capture(
                make_command("cmake", {"-E", "echo", "thread " + std::to_string(i)}));
            outputs.at(static_cast<std::size_t>(i)) = without_line_end(captured.output);
        });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }

    for (int i = 0; i < thread_count; ++i) {
        EXPECT_EQ(outputs.at(static_cast<std::size_t>(i)), "thread " + std::to_string(i));
    }
}

TEST(SystemProcessRunner, ThrowsInsteadOfRunningACommandItCannotPass) {
    brace::FakeToolFinder tools;
    brace::SystemProcessRunner runner(tools);
    brace::Command command = make_command("cmake", {});
    command.env = {{"BAD=NAME", "x"}};

    EXPECT_THROW(runner.run(command), brace::Error);
}

TEST_F(SystemProcessRunnerTest, CaptureReportsAMissingWorkingDirectoryLikeRun) {
    const brace::TempDir temp;
    const fs::path missing = temp.path() / "missing";
    brace::Command command = make_command("cmake", {"-E", "true"});
    command.working_dir = missing;

    const std::string message = error_message([&] { static_cast<void>(runner_.capture(command)); });

    EXPECT_EQ(message, "cannot run `cmake` in `" + brace::utf8_from_path(missing) +
                           "`: it is not an existing folder brace can use");
}

TEST_F(SystemProcessRunnerTest, RefusesAWorkingDirectoryWithANulBeforeStarting) {
    const brace::TempDir temp;
    fs::path::string_type with_nul = temp.path().native();
    with_nul.push_back(fs::path::value_type{});
    with_nul.push_back(fs::path::value_type{'x'});
    brace::Command command = make_command("cmake", {"-E", "touch", "started"});
    command.working_dir = fs::path(with_nul);

    const std::string message = error_message([&] { static_cast<void>(runner_.run(command)); });

    EXPECT_EQ(message, "the working directory for `cmake` contains a NUL character");
    EXPECT_FALSE(fs::exists(temp.path() / "started"));
}

TEST_F(SystemProcessRunnerTest, AnExistingBatchFilePathIsReportedAsNotRunnable) {
    if (!is_windows_host()) {
        GTEST_SKIP() << "batch files exist only on Windows";
    }
    const brace::TempDir temp;
    const fs::path marker = temp.path() / "ran.txt";
    const fs::path batch =
        write_file(temp.path() / "clang-format.cmd", "@echo ran> \"" + marker.string() + "\"\r\n");
    const std::string program = brace::utf8_from_path(batch);

    const std::string message =
        error_message([&] { static_cast<void>(runner_.run(make_command(program, {}))); });

    EXPECT_EQ(message, "`" + program +
                           "` is not a program brace can run; give the absolute path of an "
                           "existing executable (on Windows an .exe or .com file)");
    EXPECT_FALSE(fs::exists(marker));
}

TEST_F(SystemProcessRunnerTest, AMissingBareNameOnTheRealPathSaysToInstallIt) {
    const std::string message = error_message(
        [&] { static_cast<void>(runner_.run(make_command("brace-no-such-program-xyz", {}))); });

    EXPECT_EQ(message, "brace-no-such-program-xyz not found; install it or add its folder to PATH");
}

TEST_F(SystemProcessRunnerTest, AWorkingDirectoryThatIsAFileIsNotCalledMissing) {
    const brace::TempDir temp;
    const fs::path file = write_file(temp.path() / "file.txt", "not a folder");
    brace::Command command = make_command("cmake", {"-E", "true"});
    command.working_dir = file;

    const std::string message = error_message([&] { static_cast<void>(runner_.run(command)); });

    EXPECT_EQ(message, "cannot run `cmake` in `" + brace::utf8_from_path(file) +
                           "`: it is not an existing folder brace can use");
}

TEST(SystemProcessRunner, AnExeThatIsNotAProgramIsNamedInsteadOfAWindowsPlaceholder) {
    if (!is_windows_host()) {
        GTEST_SKIP() << "the .exe check exists only on Windows";
    }
    const brace::TempDir temp;
    const fs::path fake = write_file(temp.path() / "fake.exe", "echo not a program\r\n");
    brace::FakeToolFinder tools;
    tools.add("fake", fake);
    brace::SystemProcessRunner runner(tools);

    const std::string message =
        error_message([&] { static_cast<void>(runner.run(make_command("fake", {}))); });

    EXPECT_EQ(message.find("%1"), std::string::npos) << message;
    EXPECT_NE(message.find(brace::utf8_from_path(fake)), std::string::npos) << message;
}

// The path fills the marker once and is not scanned again, so a `%1` inside it stays as it is.
TEST(SystemProcessRunner, APercentSignInTheProgramPathIsKeptInTheMessage) {
    if (!is_windows_host()) {
        GTEST_SKIP() << "the .exe check exists only on Windows";
    }
    const brace::TempDir temp;
    const fs::path folder = temp.path() / "odd %1 folder";
    fs::create_directories(folder);
    const fs::path fake = write_file(folder / "fake.exe", "echo not a program\r\n");
    const std::string path = brace::utf8_from_path(fake);
    brace::FakeToolFinder tools;
    tools.add("fake", fake);
    brace::SystemProcessRunner runner(tools);

    const std::string message =
        error_message([&] { static_cast<void>(runner.capture(make_command("fake", {}))); });

    const std::size_t first = message.find(path);
    ASSERT_NE(first, std::string::npos) << message;
    EXPECT_EQ(message.find(path, first + 1), std::string::npos) << message;
}

} // namespace
