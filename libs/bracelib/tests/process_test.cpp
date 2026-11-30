#include "bracelib/process.hpp"

#include <gtest/gtest.h>

#include <string>
#include <utility>
#include <vector>

namespace {

brace::Command make_command(std::string program, std::vector<std::string> args) {
    brace::Command command;
    command.program = std::move(program);
    command.args = std::move(args);
    return command;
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

TEST(DisplayCommand, QuotesEmptyArguments) {
    const brace::Command command = make_command("app", {""});

    EXPECT_EQ(brace::display_command(command), "app \"\"");
}

TEST(DisplayCommand, EscapesQuotesInsideArguments) {
    const brace::Command command = make_command("app", {R"(say "hi")"});

    EXPECT_EQ(brace::display_command(command), R"(app "say \"hi\"")");
}

TEST(DisplayCommand, LeavesBackslashesAlone) {
    const brace::Command command = make_command("app", {R"(C:\work\x)"});

    EXPECT_EQ(brace::display_command(command), R"(app C:\work\x)");
}

TEST(DisplayCommand, ShowsOnlyTheProgramWhenThereAreNoArguments) {
    EXPECT_EQ(brace::display_command(make_command("ninja", {})), "ninja");
}

} // namespace
