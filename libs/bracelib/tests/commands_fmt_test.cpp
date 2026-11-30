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

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace brace {
namespace {

using Lines = std::vector<std::string>;

// The source files of the `demo` app that `brace new demo` writes, relative to the root.
const Lines demo_sources{"apps/demo/include/demo/greet.hpp", "apps/demo/src/greet.cpp",
                         "apps/demo/src/main.cpp", "apps/demo/tests/greet_test.cpp"};

constexpr const char* violation_output =
    "apps/demo/src/main.cpp:3:5: error: code should be clang-formatted "
    "[-Wclang-format-violations]\n";

class FmtFixture {
public:
    FmtFixture() { fixture.harness.tools.add("clang-format", "/usr/bin/clang-format"); }

    // The argument brace passes for a file given relative to the root: its absolute path.
    [[nodiscard]] std::string absolute(const std::string& relative) const {
        return generic_utf8_from_path(fixture.root / relative);
    }

    [[nodiscard]] Lines absolute(const Lines& relative) const {
        Lines paths;
        for (const std::string& file : relative) {
            paths.push_back(absolute(file));
        }
        return paths;
    }

    int fmt(const FmtRequest& request = {}) {
        Context ctx = fixture.context();
        return run_fmt(ctx, request);
    }

    [[nodiscard]] static FmtRequest check() {
        FmtRequest request;
        request.check = true;
        return request;
    }

    WorkspaceFixture fixture;
};

std::string error_of(FmtFixture& test, const FmtRequest& request) {
    try {
        (void)test.fmt(request);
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

TEST(FmtCommand, FormatsEveryMemberSourceInPlaceFromTheRoot) {
    FmtFixture test;

    const int code = test.fmt();

    EXPECT_EQ(code, 0);
    const std::vector<Command>& commands = test.fixture.harness.runner.commands();
    ASSERT_EQ(commands.size(), 1U);
    EXPECT_EQ(commands.front().program, "clang-format");
    Lines expected{"-i"};
    const Lines files = test.absolute(demo_sources);
    expected.insert(expected.end(), files.begin(), files.end());
    EXPECT_EQ(commands.front().args, expected);
    EXPECT_EQ(commands.front().working_dir, test.fixture.root);
    EXPECT_NE(test.fixture.harness.console.err().find("Formatted 4 files"), std::string::npos);
}

TEST(FmtCommand, SplitsLongFileListsIntoBatchesUnderTheLimit) {
    FmtFixture test;
    const std::string long_name(60, 'x');
    for (int index = 0; index < 300; ++index) {
        write_file(
            test.fixture.root / "apps/demo/src" / (long_name + std::to_string(index) + ".cpp"), "");
    }

    (void)test.fmt();

    const std::vector<Command>& commands = test.fixture.harness.runner.commands();
    EXPECT_GT(commands.size(), 1U);
    std::size_t files = 0;
    for (const Command& command : commands) {
        EXPECT_EQ(command.args.front(), "-i");
        std::size_t length = command.args.size() - 2;
        for (std::size_t index = 1; index < command.args.size(); ++index) {
            length += command.args.at(index).size();
        }
        EXPECT_LE(length, max_batch_length);
        files += command.args.size() - 1;
    }
    EXPECT_EQ(files, 304U);
}

TEST(FmtCommand, ReturnsClangFormatsExitCode) {
    FmtFixture test;
    test.fixture.harness.runner.script_exit_code("clang-format", 3);

    EXPECT_EQ(test.fmt(), 3);
}

TEST(FmtCommand, MemberLimitsTheFiles) {
    FmtFixture test;
    test.fixture.add("core", MemberKind::static_library);
    FmtRequest request;
    request.member = "core";

    (void)test.fmt(request);

    EXPECT_EQ(test.fixture.harness.runner.commands().front().args,
              (Lines{"-i", test.absolute("libs/core/examples/basic.cpp"),
                     test.absolute("libs/core/include/core/core.hpp"),
                     test.absolute("libs/core/src/core.cpp"),
                     test.absolute("libs/core/tests/core_test.cpp")}));
}

TEST(FmtCommand, AnUnknownMemberIsAUsageError) {
    FmtFixture test;
    FmtRequest request;
    request.member = "nothing";

    EXPECT_THROW((void)test.fmt(request), UsageError);
    EXPECT_TRUE(test.fixture.harness.runner.commands().empty());
}

TEST(FmtCommand, CheckRunsClangFormatOncePerFileWithoutChangingIt) {
    FmtFixture test;

    const int code = test.fmt(FmtFixture::check());

    EXPECT_EQ(code, 0);
    std::vector<Lines> args;
    for (const Command& command : test.fixture.harness.runner.commands()) {
        EXPECT_EQ(command.program, "clang-format");
        args.push_back(command.args);
    }
    std::vector<Lines> expected;
    for (const std::string& file : demo_sources) {
        expected.push_back({"--dry-run", "--Werror", test.absolute(file)});
    }
    EXPECT_EQ(args, expected);
    EXPECT_NE(test.fixture.harness.console.err().find("Checked 4 files, all formatted"),
              std::string::npos);
}

TEST(FmtCommand, CheckListsUnformattedFilesAndFails) {
    FmtFixture test;
    test.fixture.add("core", MemberKind::static_library);
    test.fixture.harness.runner.script_exit_code("clang-format", 1);
    test.fixture.harness.runner.script_output("clang-format", violation_output);
    FmtRequest request = FmtFixture::check();
    request.member = "core";

    const int code = test.fmt(request);

    EXPECT_EQ(code, 1);
    EXPECT_EQ(test.fixture.harness.console.out(), "not formatted: libs/core/examples/basic.cpp\n"
                                                  "not formatted: libs/core/include/core/core.hpp\n"
                                                  "not formatted: libs/core/src/core.cpp\n"
                                                  "not formatted: libs/core/tests/core_test.cpp\n");
    EXPECT_NE(test.fixture.harness.console.err().find(
                  "error: 4 of 4 files are not formatted; run `brace fmt` to format them"),
              std::string::npos);
}

TEST(FmtCommand, CheckReportsAClangFormatFailureThatIsNotAboutFormatting) {
    FmtFixture test;
    test.fixture.harness.runner.script_exit_code("clang-format", 1);
    test.fixture.harness.runner.script_output("clang-format",
                                              "Error reading .clang-format: Invalid argument\n"
                                              "more detail\n");

    EXPECT_EQ(error_of(test, FmtFixture::check()),
              "clang-format could not check apps/demo/include/demo/greet.hpp (exit code 1): "
              "Error reading .clang-format: Invalid argument");
}

TEST(FmtCommand, ADryRunClaimsNothingWasFormattedOrChecked) {
    FmtFixture test;
    test.fixture.dry_run = true;

    (void)test.fmt();
    (void)test.fmt(FmtFixture::check());

    EXPECT_EQ(test.fixture.harness.runner.commands().size(), 5U);
    EXPECT_EQ(test.fixture.harness.console.err().find("Formatted"), std::string::npos);
    EXPECT_EQ(test.fixture.harness.console.err().find("Checked"), std::string::npos);
}

TEST(FmtCommand, MissingClangFormatSaysWhatToInstallOrSet) {
    WorkspaceFixture fixture;
    Context ctx = fixture.context();

    try {
        (void)run_fmt(ctx, FmtRequest{});
        ADD_FAILURE() << "expected an error";
    } catch (const Error& error) {
        EXPECT_STREQ(error.what(), "clang-format not found; install LLVM or set BRACE_CLANG_FORMAT "
                                   "to the path of clang-format");
    }
}

TEST(FmtCommand, BraceClangFormatPicksTheProgram) {
    FmtFixture test;
    test.fixture.harness.env.set("BRACE_CLANG_FORMAT", "/opt/llvm-22/bin/clang-format");
    test.fixture.harness.tools.add("/opt/llvm-22/bin/clang-format",
                                   "/opt/llvm-22/bin/clang-format");

    (void)test.fmt();

    EXPECT_EQ(test.fixture.harness.runner.commands().front().program,
              "/opt/llvm-22/bin/clang-format");
}

TEST(FmtCommand, ABraceClangFormatThatDoesNotExistIsNamedInTheError) {
    FmtFixture test;
    test.fixture.harness.env.set("BRACE_CLANG_FORMAT", "clang-format-99");

    EXPECT_EQ(error_of(test, FmtRequest{}),
              "clang-format-99 not found; BRACE_CLANG_FORMAT names it; correct that path, or "
              "unset BRACE_CLANG_FORMAT to use clang-format from PATH");
}

TEST(FmtCommand, AnEmptyBraceClangFormatCountsAsUnset) {
    WorkspaceFixture fixture;
    fixture.harness.env.set("BRACE_CLANG_FORMAT", "");
    Context ctx = fixture.context();

    try {
        (void)run_fmt(ctx, FmtRequest{});
        ADD_FAILURE() << "expected an error";
    } catch (const Error& error) {
        EXPECT_STREQ(error.what(), "clang-format not found; install LLVM or set BRACE_CLANG_FORMAT "
                                   "to the path of clang-format");
    }
}

TEST(FmtCommand, AWorkspaceWithoutSourcesRunsNoClangFormat) {
    FmtFixture test;
    for (const char* folder : {"src", "include", "tests"}) {
        std::filesystem::remove_all(test.fixture.root / "apps/demo" / folder);
    }

    const int code = test.fmt(FmtFixture::check());

    EXPECT_EQ(code, 0);
    EXPECT_TRUE(test.fixture.harness.runner.commands().empty());
    EXPECT_EQ(test.fixture.harness.console.out(), "no source files to format\n");
}

TEST(FmtCommand, FromAFolderInsideAMemberNamesFilesFromTheRoot) {
    FmtFixture test;
    Context ctx = test.fixture.harness.context(test.fixture.root / "apps/demo/src");
    ctx.set_host(test.fixture.host);

    const int code = run_fmt(ctx, FmtFixture::check());

    EXPECT_EQ(code, 0);
    const std::vector<Command>& commands = test.fixture.harness.runner.commands();
    ASSERT_EQ(commands.size(), demo_sources.size());
    for (std::size_t index = 0; index < commands.size(); ++index) {
        EXPECT_EQ(commands.at(index).working_dir, test.fixture.root);
        EXPECT_EQ(commands.at(index).args.back(), test.absolute(demo_sources.at(index)));
    }
}

TEST(FmtCommand, NoFileArgumentCanBeReadAsAnOption) {
    FmtFixture test;
    test.fixture.add("core", MemberKind::static_library);

    (void)test.fmt();
    (void)test.fmt(FmtFixture::check());

    for (const Command& command : test.fixture.harness.runner.commands()) {
        const std::string& file = command.args.back();
        EXPECT_TRUE(std::filesystem::path(file).is_absolute()) << file;
        EXPECT_FALSE(file.starts_with("-") || file.starts_with("@")) << file;
    }
}

TEST(FmtCommand, CheckNeverPassesInPlace) {
    FmtFixture test;
    test.fixture.harness.runner.script_exit_code("clang-format", 1);
    test.fixture.harness.runner.script_output("clang-format", violation_output);

    (void)test.fmt(FmtFixture::check());

    for (const Command& command : test.fixture.harness.runner.commands()) {
        EXPECT_EQ(std::ranges::find(command.args, "-i"), command.args.end())
            << display_command(command);
    }
}

// Regression for T7 security H1: a member folder starting with `-` made `brace fmt` pass
// `--files=n/src/a.cpp` to clang-format, which read it as an option. The manifest is now refused
// before any tool runs.
TEST(FmtCommand, AMemberFolderStartingWithADashNeverBecomesAnOption) {
    FmtFixture test;
    add_member_named_like_an_option(test.fixture.root);

    const std::string error = error_of(test, FmtRequest{});

    EXPECT_TRUE(error.starts_with("brace.toml:")) << error;
    EXPECT_NE(error.find("member path `--files=n`"), std::string::npos) << error;
    EXPECT_NE(error.find("no name starting with `-` or `@`"), std::string::npos) << error;
    EXPECT_TRUE(test.fixture.harness.runner.commands().empty());
}

} // namespace
} // namespace brace
