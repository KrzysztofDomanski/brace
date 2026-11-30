#include "bracelib/commands.hpp"
#include "bracelib/errors.hpp"
#include "bracelib/host.hpp"
#include "bracelib/requests.hpp"
#include "support/workspace_fixture.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace brace {
namespace {

using Lines = std::vector<std::string>;

// A workspace with every preset brace check uses already configured, so each step shows only
// its build and ctest commands. Table time cells vary, so the tests compare the start of those
// lines.
class CheckFixture {
public:
    CheckFixture() {
        for (const char* preset : {"asan", "tsan", "dev"}) {
            fixture.configured(preset);
        }
    }

    void with_valgrind() {
        fixture.harness.tools.add("valgrind",
                                  fixture.harness.temp.path() / "fake-bin" / "valgrind");
    }

    int check(const CheckRequest& request = {}) {
        Context ctx = fixture.context();
        return run_check(ctx, request);
    }

    // The table lines brace printed, without the column padding.
    [[nodiscard]] Lines table() const {
        Lines lines;
        std::istringstream out(fixture.harness.console.out());
        std::string line;
        while (std::getline(out, line)) {
            std::string squeezed;
            for (const char c : line) {
                if (c != ' ' || (!squeezed.empty() && squeezed.back() != ' ')) {
                    squeezed += c;
                }
            }
            lines.push_back(squeezed);
        }
        return lines;
    }

    // The programs of the recorded commands, with the preset for cmake and ctest.
    [[nodiscard]] Lines steps() const {
        Lines lines;
        for (const Command& command : fixture.harness.runner.commands()) {
            std::string line = command.program;
            for (std::size_t index = 0; index + 1 < command.args.size(); ++index) {
                if (command.args.at(index) == "--preset") {
                    line += " " + command.args.at(index + 1);
                }
            }
            lines.push_back(line);
        }
        return lines;
    }

    // The ctest command recorded for `preset`. Fails the test when there is none.
    [[nodiscard]] Command ctest_for(std::string_view preset) const {
        const std::vector<Command>& commands = fixture.harness.runner.commands();
        const auto found = std::ranges::find_if(commands, [&](const Command& command) {
            const auto preset_option = std::ranges::find(command.args, "--preset");
            return command.program == "ctest" && preset_option != command.args.end() &&
                   std::next(preset_option) != command.args.end() &&
                   *std::next(preset_option) == preset;
        });
        if (found == commands.end()) {
            ADD_FAILURE() << "no ctest command for preset " << preset;
            return {};
        }
        return *found;
    }

    WorkspaceFixture fixture;
};

TEST(CheckCommand, RunsAsanTsanAndValgrindInOrderAndPasses) {
    CheckFixture test;
    test.with_valgrind();

    const int code = test.check();

    EXPECT_EQ(code, 0);
    EXPECT_EQ(test.steps(), (Lines{"cmake asan", "ctest asan", "cmake tsan", "ctest tsan",
                                   "cmake dev", "ctest dev"}));
    const Lines table = test.table();
    ASSERT_EQ(table.size(), 4U);
    EXPECT_EQ(table.at(0), "check status time");
    EXPECT_TRUE(table.at(1).starts_with("asan passed ")) << table.at(1);
    EXPECT_TRUE(table.at(2).starts_with("tsan passed ")) << table.at(2);
    EXPECT_TRUE(table.at(3).starts_with("valgrind passed ")) << table.at(3);
    EXPECT_TRUE(table.at(1).ends_with("s"));
}

TEST(CheckCommand, RunsTheAsanStepWithSanitizerOptionsAndValgrindUnderMemcheck) {
    CheckFixture test;
    test.with_valgrind();

    (void)test.check();

    EXPECT_EQ(test.ctest_for("asan").env.size(), 2U);
    const Command memcheck = test.ctest_for("dev");
    EXPECT_NE(std::ranges::search(memcheck.args, Lines{"-T", "memcheck"}).begin(),
              memcheck.args.end());
}

TEST(CheckCommand, SkipsWhatTheHostCannotRunWithTheReason) {
    CheckFixture test;
    test.fixture.host = HostInfo{.os = HostOs::windows, .arm64 = false};

    const int code = test.check();

    EXPECT_EQ(code, 0);
    EXPECT_EQ(test.steps(), (Lines{"cmake asan", "ctest asan"}));
    const Lines table = test.table();
    ASSERT_EQ(table.size(), 4U);
    EXPECT_EQ(table.at(2), "tsan skipped: ThreadSanitizer is not available on Windows -");
    EXPECT_EQ(table.at(3), "valgrind skipped: valgrind not found; it runs on Linux and Intel "
                           "macOS -");
}

TEST(CheckCommand, AFailedStepFailsTheRunButTheOthersStillRun) {
    CheckFixture test;
    test.with_valgrind();
    test.fixture.harness.runner.script_exit_code("ctest", 8);

    const int code = test.check();

    EXPECT_EQ(code, 1);
    EXPECT_EQ(test.steps().size(), 6U);
    const Lines table = test.table();
    EXPECT_TRUE(table.at(1).starts_with("asan failed (exit code 8) ")) << table.at(1);
    EXPECT_TRUE(table.at(3).starts_with("valgrind failed (exit code 8) ")) << table.at(3);
}

TEST(CheckCommand, AStepThatCannotRunFailsWithItsMessageAndTheOthersStillRun) {
    CheckFixture test;
    test.with_valgrind();
    test.fixture.configured("asan", "CMAKE_CONFIGURATION_TYPES:STRING=Debug\n"
                                    "CMAKE_BUILD_TYPE:STRING=../outside\n");

    const int code = test.check();

    EXPECT_EQ(code, 1);
    EXPECT_EQ(test.steps(), (Lines{"cmake tsan", "ctest tsan", "cmake dev", "ctest dev"}));
    const Lines table = test.table();
    ASSERT_EQ(table.size(), 4U);
    EXPECT_TRUE(table.at(1).starts_with("asan failed (")) << table.at(1);
    EXPECT_NE(table.at(1).find("sets CMAKE_BUILD_TYPE to `../outside`"), std::string::npos)
        << table.at(1);
    EXPECT_TRUE(table.at(2).starts_with("tsan passed ")) << table.at(2);
    EXPECT_TRUE(table.at(3).starts_with("valgrind passed ")) << table.at(3);
}

TEST(CheckCommand, OnlyNarrowsTheSteps) {
    CheckFixture test;
    test.with_valgrind();
    CheckRequest request;
    request.only = {"valgrind"};

    (void)test.check(request);

    EXPECT_EQ(test.steps(), (Lines{"cmake dev", "ctest dev"}));
    EXPECT_EQ(test.table().size(), 2U);
}

TEST(CheckCommand, AnUnknownNameInOnlyIsAUsageErrorBeforeAnythingRuns) {
    CheckFixture test;
    CheckRequest request;
    request.only = {"asan", "leaks"};

    EXPECT_THROW((void)test.check(request), UsageError);
    EXPECT_TRUE(test.fixture.harness.runner.commands().empty());
}

TEST(CheckCommand, AnnouncesEachStep) {
    CheckFixture test;
    test.fixture.host = HostInfo{.os = HostOs::windows, .arm64 = false};

    (void)test.check();

    EXPECT_NE(test.fixture.harness.console.err().find("Checking asan"), std::string::npos);
    EXPECT_EQ(test.fixture.harness.console.err().find("Checking tsan"), std::string::npos);
}

TEST(CheckCommand, ADryRunShowsTheCommandsAndClaimsNoResult) {
    CheckFixture test;
    test.fixture.dry_run = true;
    test.fixture.host = HostInfo{.os = HostOs::windows, .arm64 = false};

    const int code = test.check();

    EXPECT_EQ(code, 0);
    EXPECT_EQ(test.steps(), (Lines{"cmake asan", "ctest asan"}));
    EXPECT_EQ(test.table().at(1), "asan would run -");
}

TEST(CheckCommand, OutsideAWorkspaceIsAnError) {
    WorkspaceFixture fixture;
    Context ctx = fixture.harness.context(fixture.harness.temp.path());

    EXPECT_THROW((void)run_check(ctx, CheckRequest{}), Error);
}

TEST(CheckCommand, TheAsanStepGetsTheLinuxSanitizerOptions) {
    CheckFixture test;

    (void)test.check();

    const Command asan_tests = test.ctest_for("asan");
    EXPECT_EQ(display_command(asan_tests), "ctest --preset asan");
    EXPECT_EQ(asan_tests.env,
              (std::vector<std::pair<std::string, std::string>>{
                  {"ASAN_OPTIONS", "halt_on_error=1:print_stacktrace=1:detect_leaks=1"},
                  {"UBSAN_OPTIONS", "halt_on_error=1:print_stacktrace=1"}}));
}

TEST(CheckCommand, OnMacosRunsTsanAndSkipsAMissingValgrind) {
    CheckFixture test;
    test.fixture.host = HostInfo{.os = HostOs::macos, .arm64 = true};

    const int code = test.check();

    EXPECT_EQ(code, 0);
    EXPECT_EQ(test.steps(), (Lines{"cmake asan", "ctest asan", "cmake tsan", "ctest tsan"}));
    const Lines table = test.table();
    ASSERT_EQ(table.size(), 4U);
    EXPECT_EQ(table.at(3), "valgrind skipped: valgrind not found; it runs on Linux and Intel "
                           "macOS -");
}

TEST(CheckCommand, OnlyKeepsTheFixedOrderWhateverOrderItIsGiven) {
    CheckFixture test;
    test.with_valgrind();
    CheckRequest request;
    request.only = {"valgrind", "asan"};

    (void)test.check(request);

    EXPECT_EQ(test.steps(), (Lines{"cmake asan", "ctest asan", "cmake dev", "ctest dev"}));
}

TEST(CheckCommand, OnlySkippedStepsExitZero) {
    CheckFixture test;
    test.fixture.host = HostInfo{.os = HostOs::windows, .arm64 = false};
    CheckRequest request;
    request.only = {"tsan", "valgrind"};

    const int code = test.check(request);

    EXPECT_EQ(code, 0);
    EXPECT_TRUE(test.fixture.harness.runner.commands().empty());
    EXPECT_EQ(test.table().size(), 3U);
}

TEST(CheckCommand, AFailedBuildFailsTheStep) {
    CheckFixture test;
    test.fixture.harness.runner.script_exit_code("cmake", 2);
    CheckRequest request;
    request.only = {"asan"};

    const int code = test.check(request);

    EXPECT_EQ(code, 1);
    EXPECT_EQ(test.steps(), (Lines{"cmake asan"}));
    EXPECT_TRUE(test.table().at(1).starts_with("asan failed (exit code 2) ")) << test.table().at(1);
}

} // namespace
} // namespace brace
