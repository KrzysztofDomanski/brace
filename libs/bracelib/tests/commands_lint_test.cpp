#include "bracelib/commands.hpp"
#include "bracelib/errors.hpp"
#include "bracelib/member.hpp"
#include "bracelib/process.hpp"
#include "bracelib/requests.hpp"
#include "bracelib/sources.hpp"
#include "bracelib/utf8.hpp"
#include "support/tree_snapshot.hpp"
#include "support/workspace_fixture.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace brace {
namespace {

using Lines = std::vector<std::string>;

// A workspace whose dev folder has a compilation database, with clang-tidy on the fake PATH.
class LintFixture {
public:
    LintFixture() {
        fixture.harness.tools.add("clang-tidy", "/usr/bin/clang-tidy");
        write_file(fixture.root / "build/dev/compile_commands.json", "[]");
    }

    // The argument brace passes for a file given relative to the root: its absolute path.
    [[nodiscard]] std::string absolute(const std::string& relative) const {
        return generic_utf8_from_path(fixture.root / relative);
    }

    int lint(const LintRequest& request = {}) {
        Context ctx = fixture.context();
        return run_lint(ctx, request);
    }

    WorkspaceFixture fixture;
};

std::string error_of(LintFixture& test) {
    try {
        (void)test.lint();
    } catch (const Error& error) {
        return error.what();
    }
    return "no error";
}

// Adds a member whose folder name starts with `--`, written by hand into brace.toml (brace add
// would not create it). Its files must never reach clang-format or clang-tidy as options.
void add_member_named_like_an_option(const std::filesystem::path& root) {
    const std::filesystem::path manifest = root / "brace.toml";
    std::string text = read_file(manifest);
    const std::string members = "members = [\"apps/demo\"]";
    const std::size_t at = text.find(members);
    ASSERT_NE(at, std::string::npos) << text;
    text.replace(at, members.size(), "members = [\"apps/demo\", \"--files=n\"]");
    write_file(manifest, text);
    write_file(root / "--files=n/brace.toml", "[package]\nname = \"optlike\"\nkind = \"static\"\n");
    write_file(root / "--files=n/src/a.cpp", "int a() { return 1; }\n");
}

TEST(LintCommand, ConfiguresDevThenRunsClangTidyOverTheTranslationUnits) {
    LintFixture test;

    const int code = test.lint();

    EXPECT_EQ(code, 0);
    EXPECT_EQ(test.fixture.shown_commands(),
              (Lines{"cmake --preset dev", "clang-tidy -p build/dev " +
                                               test.absolute("apps/demo/src/greet.cpp") + " " +
                                               test.absolute("apps/demo/src/main.cpp") + " " +
                                               test.absolute("apps/demo/tests/greet_test.cpp")}));
    EXPECT_EQ(test.fixture.harness.runner.commands().back().working_dir, test.fixture.root);
}

TEST(LintCommand, SkipsConfiguringWhenDevIsConfigured) {
    LintFixture test;
    test.fixture.configured("dev");

    (void)test.lint();

    EXPECT_EQ(test.fixture.harness.runner.commands().size(), 1U);
    EXPECT_EQ(test.fixture.harness.runner.commands().front().program, "clang-tidy");
}

TEST(LintCommand, FixIsPassedThrough) {
    LintFixture test;
    test.fixture.configured("dev");
    LintRequest request;
    request.fix = true;

    (void)test.lint(request);

    EXPECT_EQ(test.fixture.harness.runner.commands().front().args,
              (Lines{"-p", "build/dev", "--fix", test.absolute("apps/demo/src/greet.cpp"),
                     test.absolute("apps/demo/src/main.cpp"),
                     test.absolute("apps/demo/tests/greet_test.cpp")}));
}

TEST(LintCommand, MemberLimitsTheFiles) {
    LintFixture test;
    test.fixture.configured("dev");
    test.fixture.add("core", MemberKind::static_library);
    LintRequest request;
    request.member = "core";

    (void)test.lint(request);

    EXPECT_EQ(test.fixture.harness.runner.commands().front().args,
              (Lines{"-p", "build/dev", test.absolute("libs/core/examples/basic.cpp"),
                     test.absolute("libs/core/src/core.cpp"),
                     test.absolute("libs/core/tests/core_test.cpp")}));
}

TEST(LintCommand, AFailedConfigureStopsBeforeClangTidy) {
    LintFixture test;
    test.fixture.harness.runner.script_exit_code("cmake", 1);

    const int code = test.lint();

    EXPECT_EQ(code, 1);
    EXPECT_EQ(test.fixture.shown_commands(), (Lines{"cmake --preset dev"}));
}

TEST(LintCommand, ReturnsClangTidysExitCode) {
    LintFixture test;
    test.fixture.configured("dev");
    test.fixture.harness.runner.script_exit_code("clang-tidy", 1);

    EXPECT_EQ(test.lint(), 1);
}

TEST(LintCommand, AMissingCompilationDatabaseSaysHowToGetOne) {
    LintFixture test;
    test.fixture.configured("dev");
    std::filesystem::remove(test.fixture.root / "build/dev/compile_commands.json");

    EXPECT_EQ(error_of(test),
              "build/dev has no compile_commands.json, which CMake writes only for the Ninja and "
              "Makefile generators; install Ninja, then run `brace clean --profile dev` and "
              "`brace lint` again");
}

TEST(LintCommand, MissingClangTidySaysWhatToInstallOrSet) {
    WorkspaceFixture fixture;
    Context ctx = fixture.context();

    try {
        (void)run_lint(ctx, LintRequest{});
        ADD_FAILURE() << "expected an error";
    } catch (const Error& error) {
        EXPECT_STREQ(error.what(), "clang-tidy not found; install LLVM or set BRACE_CLANG_TIDY to "
                                   "the path of clang-tidy");
    }
    EXPECT_TRUE(fixture.harness.runner.commands().empty());
}

TEST(LintCommand, BraceClangTidyPicksTheProgram) {
    LintFixture test;
    test.fixture.configured("dev");
    test.fixture.harness.env.set("BRACE_CLANG_TIDY", "clang-tidy-18");
    test.fixture.harness.tools.add("clang-tidy-18", "/usr/bin/clang-tidy-18");

    (void)test.lint();

    EXPECT_EQ(test.fixture.harness.runner.commands().front().program, "clang-tidy-18");
}

TEST(LintCommand, SplitsLongFileListsIntoBatchesThatEachKeepFix) {
    LintFixture test;
    test.fixture.configured("dev");
    const std::string long_name(60, 'x');
    for (int index = 0; index < 300; ++index) {
        write_file(
            test.fixture.root / "apps/demo/src" / (long_name + std::to_string(index) + ".cpp"), "");
    }
    LintRequest request;
    request.fix = true;

    (void)test.lint(request);

    const std::vector<Command>& commands = test.fixture.harness.runner.commands();
    EXPECT_GT(commands.size(), 1U);
    std::size_t files = 0;
    for (const Command& command : commands) {
        ASSERT_GE(command.args.size(), 4U);
        EXPECT_EQ(command.args.at(0), "-p");
        EXPECT_EQ(command.args.at(1), "build/dev");
        EXPECT_EQ(command.args.at(2), "--fix");
        std::size_t length = command.args.size() - 4;
        for (std::size_t index = 3; index < command.args.size(); ++index) {
            length += command.args.at(index).size();
        }
        EXPECT_LE(length, max_batch_length);
        files += command.args.size() - 3;
    }
    EXPECT_EQ(files, 303U);
}

TEST(LintCommand, EveryBatchRunsAndTheFirstFailureIsReturned) {
    LintFixture test;
    test.fixture.configured("dev");
    const std::string long_name(60, 'y');
    for (int index = 0; index < 300; ++index) {
        write_file(
            test.fixture.root / "apps/demo/src" / (long_name + std::to_string(index) + ".cpp"), "");
    }
    test.fixture.harness.runner.script_exit_code("clang-tidy", 1);

    const int code = test.lint();

    EXPECT_EQ(code, 1);
    EXPECT_GT(test.fixture.harness.runner.commands().size(), 1U);
    EXPECT_EQ(test.fixture.harness.console.err().find("Linted"), std::string::npos);
}

TEST(LintCommand, LeavesHeadersOffTheCommandLine) {
    LintFixture test;
    test.fixture.configured("dev");
    write_file(test.fixture.root / "apps/demo/src/extra.hpp", "");

    (void)test.lint();

    for (const std::string& arg : test.fixture.harness.runner.commands().front().args) {
        EXPECT_FALSE(arg.ends_with(".hpp")) << arg;
    }
}

TEST(LintCommand, AMemberWithoutTranslationUnitsRunsNoClangTidy) {
    LintFixture test;
    test.fixture.configured("dev");
    std::filesystem::remove_all(test.fixture.root / "apps/demo/src");
    std::filesystem::remove_all(test.fixture.root / "apps/demo/tests");

    const int code = test.lint();

    EXPECT_EQ(code, 0);
    EXPECT_TRUE(test.fixture.harness.runner.commands().empty());
    EXPECT_EQ(test.fixture.harness.console.out(), "no .c, .cc, .cpp or .cxx files to lint\n");
}

TEST(LintCommand, AnUnknownMemberIsAUsageErrorBeforeAnythingRuns) {
    LintFixture test;
    LintRequest request;
    request.member = "nosuch";

    EXPECT_THROW((void)test.lint(request), UsageError);
    EXPECT_TRUE(test.fixture.harness.runner.commands().empty());
}

TEST(LintCommand, ABraceClangTidyPathThatDoesNotExistIsNamedInTheError) {
    LintFixture test;
    test.fixture.harness.env.set("BRACE_CLANG_TIDY", "/opt/llvm/bin/clang-tidy");

    EXPECT_EQ(error_of(test), "/opt/llvm/bin/clang-tidy not found; BRACE_CLANG_TIDY names it; "
                              "correct that path, or unset BRACE_CLANG_TIDY to use clang-tidy "
                              "from PATH");
    EXPECT_TRUE(test.fixture.harness.runner.commands().empty());
}

// Regression for T7 security H1: with a member folder named `--load=n`, clang-tidy would load a
// file as a plugin. The manifest is now refused before any tool runs.
TEST(LintCommand, AMemberFolderStartingWithADashNeverBecomesAnOption) {
    LintFixture test;
    test.fixture.configured("dev");
    add_member_named_like_an_option(test.fixture.root);

    const std::string error = error_of(test);

    EXPECT_TRUE(error.starts_with("brace.toml:")) << error;
    EXPECT_NE(error.find("member path `--files=n`"), std::string::npos) << error;
    EXPECT_NE(error.find("no name starting with `-` or `@`"), std::string::npos) << error;
    EXPECT_TRUE(test.fixture.harness.runner.commands().empty());
}

TEST(LintCommand, ABraceClangTidyProgramThatDoesNotExistSaysToCorrectOrUnsetIt) {
    LintFixture test;
    test.fixture.harness.env.set("BRACE_CLANG_TIDY", "clang-tidy-99");

    EXPECT_EQ(error_of(test), "clang-tidy-99 not found; BRACE_CLANG_TIDY names it; correct that "
                              "path, or unset BRACE_CLANG_TIDY to use clang-tidy from PATH");
}

TEST(LintCommand, NoFileArgumentCanBeReadAsAnOption) {
    LintFixture test;
    test.fixture.configured("dev");
    test.fixture.add("core", MemberKind::static_library);

    (void)test.lint();

    const Lines& args = test.fixture.harness.runner.commands().front().args;
    ASSERT_GT(args.size(), 2U);
    for (std::size_t index = 2; index < args.size(); ++index) {
        EXPECT_TRUE(std::filesystem::path(args.at(index)).is_absolute()) << args.at(index);
        EXPECT_FALSE(args.at(index).starts_with("-") || args.at(index).starts_with("@"))
            << args.at(index);
    }
}

} // namespace
} // namespace brace
