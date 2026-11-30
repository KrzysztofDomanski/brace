#include "bracelib/console.hpp"
#include "support/fake_environment.hpp"
#include "support/string_stream_console.hpp"

#include <gtest/gtest.h>

#include <string>

namespace {

brace::Command build_command() {
    brace::Command command;
    command.program = "cmake";
    command.args = {"--build", "--preset", "dev"};
    return command;
}

void print_one_of_each(brace::Console& console) {
    console.command(build_command());
    console.status("Created", "app `demo` in workspace `demo`");
    console.info("cd demo");
    console.warning("git not found");
    console.error("no member named `x`");
    console.table({{"check", "status"}, {"asan", "passed"}});
}

TEST(Console, EchoesCommandsOnStderr) {
    brace::StringStreamConsole output;

    output.console().command(build_command());

    EXPECT_EQ(output.err(), "> cmake --build --preset dev\n");
    EXPECT_EQ(output.out(), "");
}

TEST(Console, QuietHidesCommandEchoLines) {
    brace::StringStreamConsole output{{.color = false, .quiet = true}};

    output.console().command(build_command());

    EXPECT_EQ(output.err(), "");
}

TEST(Console, QuietStillShowsErrorsAndWarnings) {
    brace::StringStreamConsole output{{.color = false, .quiet = true}};

    output.console().warning("git not found");
    output.console().error("no member named `x`");

    EXPECT_EQ(output.err(), "warning: git not found\nerror: no member named `x`\n");
}

TEST(Console, ErrorIsOneLineWithPrefix) {
    brace::StringStreamConsole output;

    output.console().error("not inside a brace workspace");

    EXPECT_EQ(output.err(), "error: not inside a brace workspace\n");
}

TEST(Console, StatusRightAlignsTheVerbToTwelveColumns) {
    brace::StringStreamConsole output;

    output.console().status("Created", "app `demo` in workspace `demo`");

    EXPECT_EQ(output.err(), "     Created app `demo` in workspace `demo`\n");
}

TEST(Console, StatusKeepsAVerbLongerThanTheColumn) {
    brace::StringStreamConsole output;

    output.console().status("Reconfiguring", "dev");

    EXPECT_EQ(output.err(), "Reconfiguring dev\n");
}

TEST(Console, InfoWritesAPlainLineToStdout) {
    brace::StringStreamConsole output;

    output.console().info("cd demo");

    EXPECT_EQ(output.out(), "cd demo\n");
    EXPECT_EQ(output.err(), "");
}

TEST(Console, TableLeftAlignsColumnsWithoutTrailingSpaces) {
    brace::StringStreamConsole output;

    output.console().table({{"check", "status", "time"},
                            {"asan", "passed", "12.3s"},
                            {"valgrind", "skipped: valgrind not found", "-"}});

    EXPECT_EQ(output.out(), "check     status                       time\n"
                            "asan      passed                       12.3s\n"
                            "valgrind  skipped: valgrind not found  -\n");
}

TEST(Console, TableHandlesShortRows) {
    brace::StringStreamConsole output;

    output.console().table({{"name", "status"}, {"tsan"}});

    EXPECT_EQ(output.out(), "name  status\ntsan\n");
}

TEST(Console, WritesNoAnsiCodesWithoutColor) {
    brace::StringStreamConsole output{{.color = false, .quiet = false}};

    print_one_of_each(output.console());

    EXPECT_EQ(output.out().find('\x1b'), std::string::npos);
    EXPECT_EQ(output.err().find('\x1b'), std::string::npos);
}

TEST(Console, ColorsStatusWarningAndErrorPrefixes) {
    brace::StringStreamConsole output{{.color = true, .quiet = false}};

    output.console().status("Added", "static library `core` at libs/core");
    output.console().warning("git not found");
    output.console().error("bad name");

    EXPECT_EQ(output.err(), "       \x1b[1;32mAdded\x1b[0m static library `core` at libs/core\n"
                            "\x1b[1;33mwarning\x1b[0m: git not found\n"
                            "\x1b[1;31merror\x1b[0m: bad name\n");
}

TEST(ShouldUseColor, IsTrueOnATerminalWithoutNoColor) {
    const brace::FakeEnvironment env;

    EXPECT_TRUE(brace::should_use_color(true, env));
}

TEST(ShouldUseColor, IsFalseWhenStderrIsNotATerminal) {
    const brace::FakeEnvironment env;

    EXPECT_FALSE(brace::should_use_color(false, env));
}

TEST(ShouldUseColor, IsFalseWhenNoColorIsSet) {
    brace::FakeEnvironment env;
    env.set("NO_COLOR", "1");

    EXPECT_FALSE(brace::should_use_color(true, env));
}

TEST(ShouldUseColor, IsFalseWhenNoColorIsSetToAnEmptyValue) {
    brace::FakeEnvironment env;
    env.set("NO_COLOR", "");

    EXPECT_FALSE(brace::should_use_color(true, env));
}

TEST(Console, QuietKeepsStatusInfoAndTables) {
    brace::StringStreamConsole output{{.color = false, .quiet = true}};

    print_one_of_each(output.console());

    EXPECT_EQ(output.err(), "     Created app `demo` in workspace `demo`\n"
                            "warning: git not found\n"
                            "error: no member named `x`\n");
    EXPECT_EQ(output.out(), "cd demo\ncheck  status\nasan   passed\n");
}

TEST(Console, CommandEchoHasNoColorCodes) {
    brace::StringStreamConsole output{{.color = true, .quiet = false}};

    output.console().command(build_command());

    EXPECT_EQ(output.err(), "> cmake --build --preset dev\n");
}

TEST(Console, StatusWithATwelveCharacterVerbHasNoPadding) {
    brace::StringStreamConsole output;

    output.console().status("Reconfigured", "dev");

    EXPECT_EQ(output.err(), "Reconfigured dev\n");
}

TEST(Console, EmptyTablePrintsNothing) {
    brace::StringStreamConsole output;

    output.console().table({});

    EXPECT_EQ(output.out(), "");
}

TEST(Console, NoColorFromTheEnvironmentKeepsEveryLinePlain) {
    brace::FakeEnvironment env;
    env.set("NO_COLOR", "1");
    brace::StringStreamConsole output{
        {.color = brace::should_use_color(true, env), .quiet = false}};

    print_one_of_each(output.console());

    EXPECT_EQ(output.err().find('\x1b'), std::string::npos);
    EXPECT_EQ(output.out().find('\x1b'), std::string::npos);
}

TEST(Console, NotATerminalKeepsEveryLinePlain) {
    const brace::FakeEnvironment env;
    brace::StringStreamConsole output{
        {.color = brace::should_use_color(false, env), .quiet = false}};

    print_one_of_each(output.console());

    EXPECT_EQ(output.err().find('\x1b'), std::string::npos);
    EXPECT_EQ(output.out().find('\x1b'), std::string::npos);
}

TEST(ShouldUseColor, IsFalseWhenNoColorIsSetAndStderrIsNotATerminal) {
    brace::FakeEnvironment env;
    env.set("NO_COLOR", "1");

    EXPECT_FALSE(brace::should_use_color(false, env));
}

TEST(ShouldUseColor, IgnoresOtherVariables) {
    brace::FakeEnvironment env;
    env.set("NO_COLOUR", "1");
    env.set("TERM", "dumb");

    EXPECT_TRUE(brace::should_use_color(true, env));
}

// An OSC 52 sequence would write to the user's clipboard if it reached the terminal.
TEST(Console, EscapesATerminalEscapeSequenceInAnError) {
    brace::StringStreamConsole output;

    output.console().error("unknown kind `\x1b]52;c;aGk=\x07`");

    EXPECT_EQ(output.err(), R"(error: unknown kind `\x1b]52;c;aGk=\x07`)"
                            "\n");
}

TEST(Console, EscapesANewlineSoAMessageCannotFakeAnotherLine) {
    brace::StringStreamConsole output;

    output.console().error("member name `a\nerror: b` is not valid");

    EXPECT_EQ(output.err(), R"(error: member name `a\nerror: b` is not valid)"
                            "\n");
}

TEST(Console, EscapesControlCharactersInEveryKindOfLine) {
    brace::StringStreamConsole output;

    output.console().status("Added\r", "core\t1");
    output.console().warning("a\x7f");
    output.console().info("b\x1b[2J");
    output.console().table({{"c\x1b", "d"}, {"long-cell", "e"}});

    EXPECT_EQ(output.err(), R"(     Added\r core\t1)"
                            "\n"
                            R"(warning: a\x7f)"
                            "\n");
    EXPECT_EQ(output.out(), R"(b\x1b[2J)"
                            "\n"
                            R"(c\x1b      d)"
                            "\n"
                            "long-cell  e\n");
}

TEST(Console, EscapesControlCharactersInCommandEcho) {
    brace::Command command;
    command.program = "cmake";
    command.args = {"-S", "libs/a\nb", "\x1b]0;title\x07"};
    brace::StringStreamConsole output;

    output.console().command(command);

    EXPECT_EQ(output.err(), R"(> cmake -S "libs/a\nb" \x1b]0;title\x07)"
                            "\n");
}

TEST(Console, KeepsNonAsciiTextReadable) {
    brace::StringStreamConsole output;

    output.console().info("caf\xc3\xa9 \xe6\x97\xa5");

    EXPECT_EQ(output.out(), "caf\xc3\xa9 \xe6\x97\xa5\n");
}

TEST(Console, ColorCodesStayOutsideTheEscapedText) {
    brace::StringStreamConsole output{{.color = true, .quiet = false}};

    output.console().error("bad\x1b");

    EXPECT_EQ(output.err(), "\x1b[1;31merror\x1b[0m: bad\\x1b\n");
}

} // namespace
