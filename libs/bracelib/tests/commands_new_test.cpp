#include "bracelib/commands.hpp"
#include "bracelib/errors.hpp"
#include "bracelib/generator.hpp"
#include "bracelib/member.hpp"
#include "bracelib/process.hpp"
#include "bracelib/requests.hpp"
#include "bracelib/utf8.hpp"
#include "support/command_harness.hpp"
#include "support/failing_file_writer.hpp"
#include "support/tree_snapshot.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <climits>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace brace {
namespace {

namespace fs = std::filesystem;

using Tree = std::map<std::string, std::string>;

// Fails the git step whose first argument is `failing_step`; every other command exits 0.
class GitStepFailingRunner final : public ProcessRunner {
public:
    explicit GitStepFailingRunner(std::string failing_step)
        : failing_step_(std::move(failing_step)) {}

    int run(const Command& command) override {
        commands_.push_back(command);
        return !command.args.empty() && command.args.front() == failing_step_ ? 1 : 0;
    }
    CapturedOutput capture(const Command& command) override {
        return {.exit_code = run(command), .output = {}};
    }

    [[nodiscard]] const std::vector<Command>& commands() const { return commands_; }

private:
    std::string failing_step_;
    std::vector<Command> commands_;
};

// Throws the way SystemProcessRunner does when it cannot start the program.
class UnstartableRunner final : public ProcessRunner {
public:
    int run(const Command& command) override {
        throw Error("could not start `" + command.program + "`: access is denied");
    }
    CapturedOutput capture(const Command& command) override {
        return {.exit_code = run(command), .output = {}};
    }
};

std::vector<std::string> file_paths(const Tree& tree) {
    std::vector<std::string> paths;
    for (const auto& [path, content] : tree) {
        if (content != "<dir>") {
            paths.push_back(path);
        }
    }
    return paths;
}

std::vector<std::string> command_lines(const std::vector<Command>& commands) {
    std::vector<std::string> lines;
    for (const Command& command : commands) {
        lines.push_back(display_command(command));
    }
    return lines;
}

NewRequest new_request(std::string name) {
    NewRequest request;
    request.name = std::move(name);
    return request;
}

TEST(NewCommand, CreatesTheAppWorkspaceLayout) {
    CommandHarness harness;
    Context ctx = harness.context();

    const int exit_code = run_new(ctx, new_request("demo"));

    EXPECT_EQ(exit_code, 0);
    EXPECT_EQ(file_paths(snapshot_tree(harness.temp.path() / "demo")),
              (std::vector<std::string>{
                  ".clang-format",
                  ".clang-tidy",
                  ".editorconfig",
                  ".github/workflows/ci.yml",
                  ".gitignore",
                  "CMakeLists.txt",
                  "CMakePresets.json",
                  "README.md",
                  "apps/demo/CMakeLists.txt",
                  "apps/demo/brace.toml",
                  "apps/demo/include/demo/greet.hpp",
                  "apps/demo/src/greet.cpp",
                  "apps/demo/src/main.cpp",
                  "apps/demo/tests/CMakeLists.txt",
                  "apps/demo/tests/greet_test.cpp",
                  "brace.toml",
                  "cmake/BraceMember.cmake",
                  "cmake/CompilerWarnings.cmake",
                  "cmake/Coverage.cmake",
                  "cmake/Packaging.cmake",
                  "cmake/Sanitizers.cmake",
              }));
}

TEST(NewCommand, WritesExactlyTheGeneratedFiles) {
    CommandHarness harness;
    Context ctx = harness.context();
    const Member member{.name = "demo", .kind = MemberKind::app, .path = "apps/demo", .deps = {}};

    (void)run_new(ctx, new_request("demo"));

    const Tree written = snapshot_tree(harness.temp.path() / "demo");
    for (const GeneratedFile& file : generate_workspace({.name = "demo"}, member)) {
        const auto found = written.find(file.relative_path.generic_string());
        ASSERT_NE(found, written.end()) << file.relative_path;
        EXPECT_EQ(found->second, file.content) << file.relative_path;
    }
    EXPECT_EQ(read_file(harness.temp.path() / "demo" / "brace.toml"), R"([workspace]
name = "demo"
version = "0.1.0"
std = 20
members = ["apps/demo"]

[profile]
default = "dev"
)");
}

TEST(NewCommand, CreatesALibraryWorkspaceWithTheChosenOptions) {
    CommandHarness harness;
    Context ctx = harness.context();
    NewRequest request = new_request("mathkit");
    request.kind = MemberKind::static_library;
    request.cxx_std = 17;
    request.ci = false;

    (void)run_new(ctx, request);

    const fs::path root = harness.temp.path() / "mathkit";
    EXPECT_TRUE(fs::is_regular_file(root / "libs/mathkit/include/mathkit/mathkit.hpp"));
    EXPECT_TRUE(fs::is_regular_file(root / "libs/mathkit/examples/basic.cpp"));
    EXPECT_FALSE(fs::exists(root / "apps"));
    EXPECT_FALSE(fs::exists(root / ".github"));
    EXPECT_NE(read_file(root / "brace.toml").find("std = 17\nmembers = [\"libs/mathkit\"]"),
              std::string::npos);
}

TEST(NewCommand, PrintsTheCreatedLineAndNextSteps) {
    CommandHarness harness;
    Context ctx = harness.context();

    (void)run_new(ctx, new_request("demo"));

    EXPECT_NE(harness.console.err().find("     Created app `demo` in workspace `demo`\n"),
              std::string::npos)
        << harness.console.err();
    EXPECT_EQ(harness.console.out(), "next steps:\n  cd demo\n  brace run\n");
}

TEST(NewCommand, SuggestsTestsForALibrary) {
    CommandHarness harness;
    Context ctx = harness.context();
    NewRequest request = new_request("plug");
    request.kind = MemberKind::shared_library;

    (void)run_new(ctx, request);

    EXPECT_NE(harness.console.err().find("Created shared library `plug` in workspace `plug`"),
              std::string::npos);
    EXPECT_EQ(harness.console.out(), "next steps:\n  cd plug\n  brace test\n");
}

TEST(NewCommand, MakesAGitRepositoryWithOneCommit) {
    CommandHarness harness;
    Context ctx = harness.context();

    (void)run_new(ctx, new_request("demo"));

    const std::vector<Command>& commands = harness.runner.commands();
    ASSERT_EQ(commands.size(), 3U);
    EXPECT_EQ(commands.at(0).args, (std::vector<std::string>{"init", "-q"}));
    EXPECT_EQ(command_lines(commands).at(2), "git commit -q -m \"Initial commit from brace\"");
    for (const Command& command : commands) {
        EXPECT_EQ(command.working_dir, harness.temp.path() / "demo");
    }
    EXPECT_NE(harness.console.err().find("> git commit -q -m \"Initial commit from brace\"\n"),
              std::string::npos);
}

TEST(NewCommand, StagesExactlyTheFilesItWrote) {
    CommandHarness harness;
    Context ctx = harness.context();

    (void)run_new(ctx, new_request("demo"));

    const std::vector<std::string>& args = harness.runner.commands().at(1).args;
    ASSERT_GE(args.size(), 4U);
    EXPECT_EQ(std::vector<std::string>(args.begin(), args.begin() + 4),
              (std::vector<std::string>{"-c", "core.safecrlf=false", "add", "--"}));
    std::vector<std::string> staged(args.begin() + 4, args.end());
    std::ranges::sort(staged);
    EXPECT_EQ(staged, file_paths(snapshot_tree(harness.temp.path() / "demo")));
}

TEST(NewCommand, RunsNoGitWithVcsNone) {
    CommandHarness harness;
    Context ctx = harness.context();
    NewRequest request = new_request("demo");
    request.vcs = Vcs::none;

    (void)run_new(ctx, request);

    EXPECT_TRUE(harness.runner.commands().empty());
}

TEST(NewCommand, WarnsAndSucceedsWithoutGit) {
    CommandHarness harness;
    FakeToolFinder no_tools;
    Context ctx(harness.console.console(), harness.runner, harness.disk, no_tools, harness.env);
    ctx.set_cwd(harness.temp.path());

    const int exit_code = run_new(ctx, new_request("demo"));

    EXPECT_EQ(exit_code, 0);
    EXPECT_TRUE(harness.runner.commands().empty());
    EXPECT_NE(harness.console.err().find(
                  "warning: git not found; created the workspace without a repository\n"),
              std::string::npos);
    EXPECT_TRUE(fs::is_regular_file(harness.temp.path() / "demo" / "brace.toml"));
}

TEST(NewCommand, WarnsAndSucceedsWhenTheCommitFails) {
    CommandHarness harness;
    GitStepFailingRunner runner("commit");
    Context ctx(harness.console.console(), runner, harness.disk, harness.tools, harness.env);
    ctx.set_cwd(harness.temp.path());

    const int exit_code = run_new(ctx, new_request("demo"));

    EXPECT_EQ(exit_code, 0);
    EXPECT_EQ(runner.commands().size(), 3U);
    EXPECT_NE(harness.console.err().find(
                  "warning: git commit failed; the files are staged, so fix what git reported "
                  "(often a missing user.name or user.email) and run `git commit`\n"),
              std::string::npos)
        << harness.console.err();
    EXPECT_NE(harness.console.err().find("Created app `demo`"), std::string::npos);
}

TEST(NewCommand, StopsAtAFailingGitInit) {
    CommandHarness harness;
    GitStepFailingRunner runner("init");
    Context ctx(harness.console.console(), runner, harness.disk, harness.tools, harness.env);
    ctx.set_cwd(harness.temp.path());

    const int exit_code = run_new(ctx, new_request("demo"));

    EXPECT_EQ(exit_code, 0);
    EXPECT_EQ(runner.commands().size(), 1U);
    EXPECT_NE(harness.console.err().find(
                  "warning: git init failed; created the workspace without a repository\n"),
              std::string::npos);
}

TEST(NewCommand, WarnsWhenGitCannotStart) {
    CommandHarness harness;
    UnstartableRunner runner;
    Context ctx(harness.console.console(), runner, harness.disk, harness.tools, harness.env);
    ctx.set_cwd(harness.temp.path());

    const int exit_code = run_new(ctx, new_request("demo"));

    EXPECT_EQ(exit_code, 0);
    EXPECT_NE(harness.console.err().find("warning: could not start `git`: access is denied; "
                                         "created the workspace without a repository\n"),
              std::string::npos)
        << harness.console.err();
}

TEST(NewCommand, UsesAnEmptyExistingFolder) {
    CommandHarness harness;
    fs::create_directory(harness.temp.path() / "demo");
    Context ctx = harness.context();

    (void)run_new(ctx, new_request("demo"));

    EXPECT_TRUE(fs::is_regular_file(harness.temp.path() / "demo" / "brace.toml"));
}

TEST(NewCommand, RefusesAFolderThatIsNotEmpty) {
    CommandHarness harness;
    write_file(harness.temp.path() / "demo" / "notes.txt", "mine");
    const Tree before = snapshot_tree(harness.temp.path());
    Context ctx = harness.context();

    try {
        (void)run_new(ctx, new_request("demo"));
        FAIL() << "a folder with files in it was accepted";
    } catch (const UsageError&) {
        FAIL() << "an existing folder is not a usage error";
    } catch (const Error& error) {
        EXPECT_STREQ(error.what(), "folder `demo` already exists and is not empty; choose "
                                   "another name or pass --path");
    }

    EXPECT_EQ(snapshot_tree(harness.temp.path()), before);
    EXPECT_TRUE(harness.runner.commands().empty());
}

TEST(NewCommand, RefusesAFileInThePlaceOfTheFolder) {
    CommandHarness harness;
    write_file(harness.temp.path() / "demo", "a file");
    Context ctx = harness.context();

    EXPECT_THROW((void)run_new(ctx, new_request("demo")), Error);

    EXPECT_EQ(read_file(harness.temp.path() / "demo"), "a file");
}

TEST(NewCommand, RefusesAFolderInsideTheLibsFolderOfAWorkspace) {
    CommandHarness harness;
    Context outer_ctx = harness.context();
    NewRequest outer = new_request("outer");
    outer.vcs = Vcs::none;
    (void)run_new(outer_ctx, outer);
    const fs::path root = harness.temp.path() / "outer";
    const Tree before = snapshot_tree(harness.temp.path());
    Context ctx = harness.context(root);
    NewRequest request = new_request("inner");
    request.path = fs::path("libs") / "inner";

    try {
        (void)run_new(ctx, request);
        FAIL() << "a workspace inside libs/ of another was accepted";
    } catch (const Error& error) {
        EXPECT_EQ(std::string(error.what()),
                  "folder `libs/inner` is inside libs/ of the workspace at `" +
                      root.generic_string() +
                      "`; choose a folder outside its apps/, libs/ and build/, or add a member "
                      "with `brace add <name>` in that workspace");
    }

    EXPECT_EQ(snapshot_tree(harness.temp.path()), before);
}

TEST(NewCommand, RefusesAFolderInsideTheBuildFolderOfAWorkspace) {
    CommandHarness harness;
    Context outer_ctx = harness.context();
    NewRequest outer = new_request("outer");
    outer.vcs = Vcs::none;
    (void)run_new(outer_ctx, outer);
    const fs::path root = harness.temp.path() / "outer";
    Context ctx = harness.context(root / "apps" / "outer");
    NewRequest request = new_request("inner");
    request.path = fs::path("..") / ".." / "Build" / "x" / "inner";

    EXPECT_THROW((void)run_new(ctx, request), Error);

    EXPECT_FALSE(fs::exists(root / "Build"));
}

TEST(NewCommand, AcceptsAFolderNextToTheMembersOfAWorkspace) {
    CommandHarness harness;
    Context outer_ctx = harness.context();
    NewRequest outer = new_request("outer");
    outer.vcs = Vcs::none;
    (void)run_new(outer_ctx, outer);
    Context ctx = harness.context(harness.temp.path() / "outer");
    NewRequest request = new_request("tools");
    request.vcs = Vcs::none;

    (void)run_new(ctx, request);

    EXPECT_TRUE(fs::is_regular_file(harness.temp.path() / "outer" / "tools" / "brace.toml"));
}

TEST(NewCommand, IgnoresAnUnrelatedBraceTomlAboveThatDoesNotParse) {
    CommandHarness harness;
    write_file(harness.temp.path() / "brace.toml", "this is = = not toml\n");
    Context ctx = harness.context();
    NewRequest request = new_request("demo");
    request.vcs = Vcs::none;

    const int exit_code = run_new(ctx, request);

    EXPECT_EQ(exit_code, 0);
    EXPECT_TRUE(fs::is_regular_file(harness.temp.path() / "demo" / "brace.toml"));
}

TEST(NewCommand, QuotesAFolderWithASpaceInTheNextSteps) {
    CommandHarness harness;
    Context ctx = harness.context();
    NewRequest request = new_request("demo");
    request.path = "my projects";

    (void)run_new(ctx, request);

    EXPECT_EQ(harness.console.out(), "next steps:\n  cd \"my projects\"\n  brace run\n");
}

TEST(NewCommand, RejectsInvalidNamesBeforeTouchingTheDisk) {
    for (const std::string_view name : {"1abc", "class", "a b", "../x", "test", ""}) {
        CommandHarness harness;
        Context ctx = harness.context();

        EXPECT_THROW((void)run_new(ctx, new_request(std::string(name))), UsageError) << name;

        EXPECT_EQ(snapshot_tree(harness.temp.path()), Tree{}) << name;
    }
}

TEST(NewCommand, CreatesTheWorkspaceAtTheGivenPath) {
    CommandHarness harness;
    Context ctx = harness.context();
    NewRequest request = new_request("demo");
    request.path = fs::path("projects") / "my-demo";

    (void)run_new(ctx, request);

    EXPECT_TRUE(
        fs::is_regular_file(harness.temp.path() / "projects/my-demo/apps/demo/src/main.cpp"));
    EXPECT_EQ(harness.console.out(), "next steps:\n  cd projects/my-demo\n  brace run\n");
}

TEST(NewCommand, DryRunPrintsThePlanAndWritesNothing) {
    CommandHarness harness;
    Context ctx = harness.context();
    ctx.set_dry_run(true);

    const int exit_code = run_new(ctx, new_request("demo"));

    EXPECT_EQ(exit_code, 0);
    EXPECT_EQ(snapshot_tree(harness.temp.path()), Tree{});
    EXPECT_NE(harness.console.out().find("would create demo/brace.toml\n"), std::string::npos);
    EXPECT_NE(harness.console.out().find("would create demo/apps/demo/src/main.cpp\n"),
              std::string::npos);
    EXPECT_EQ(harness.console.out().find("next steps"), std::string::npos);
    EXPECT_NE(harness.console.err().find("> git init -q\n"), std::string::npos);
}

TEST(NewCommand, RemovesTheWorkspaceWhenAWriteFails) {
    const std::vector<int> failing_calls{1, 2, 5, 20, 30};
    for (const int failing_call : failing_calls) {
        CommandHarness harness;
        FailingFileWriter failing{harness.disk, failing_call};
        Context ctx = harness.context(failing, harness.temp.path());

        EXPECT_THROW((void)run_new(ctx, new_request("demo")), Error) << failing_call;

        EXPECT_EQ(snapshot_tree(harness.temp.path()), Tree{}) << failing_call;
        EXPECT_TRUE(harness.runner.commands().empty()) << failing_call;
    }
}

// "żółw" (turtle) in UTF-8, written as bytes so the test does not depend on the source encoding.
constexpr std::string_view non_ascii_folder = "\xc5\xbc\xc3\xb3\xc5\x82w";

int calls_of_creating_a_workspace() {
    CommandHarness harness;
    FailingFileWriter counting{harness.disk, INT_MAX};
    Context ctx = harness.context(counting, harness.temp.path());
    (void)run_new(ctx, new_request("demo"));
    return counting.calls();
}

TEST(NewCommand, RemovesTheWorkspaceWhenAnyWriteFails) {
    const int total_calls = calls_of_creating_a_workspace();
    ASSERT_GT(total_calls, 20);
    for (int failing_call = 1; failing_call <= total_calls; ++failing_call) {
        CommandHarness harness;
        FailingFileWriter failing{harness.disk, failing_call};
        Context ctx = harness.context(failing, harness.temp.path());

        EXPECT_THROW((void)run_new(ctx, new_request("demo")), Error) << failing_call;

        EXPECT_EQ(snapshot_tree(harness.temp.path()), Tree{}) << failing_call;
        EXPECT_TRUE(harness.runner.commands().empty()) << failing_call;
    }
}

TEST(NewCommand, KeepsTheEmptyFolderItWasGivenWhenAWriteFails) {
    CommandHarness harness;
    fs::create_directory(harness.temp.path() / "demo");
    FailingFileWriter failing{harness.disk, 6};
    Context ctx = harness.context(failing, harness.temp.path());

    EXPECT_THROW((void)run_new(ctx, new_request("demo")), Error);

    EXPECT_EQ(snapshot_tree(harness.temp.path()), (Tree{{"demo", "<dir>"}}));
}

TEST(NewCommand, RemovesEveryFolderItMadeForTheGivenPathWhenAWriteFails) {
    CommandHarness harness;
    write_file(harness.temp.path() / "projects" / "notes.txt", "mine");
    const Tree before = snapshot_tree(harness.temp.path());
    FailingFileWriter failing{harness.disk, 12};
    Context ctx = harness.context(failing, harness.temp.path());
    NewRequest request = new_request("demo");
    request.path = fs::path("projects") / "a" / "b";

    EXPECT_THROW((void)run_new(ctx, request), Error);

    EXPECT_EQ(snapshot_tree(harness.temp.path()), before);
}

TEST(NewCommand, RefusesANonEmptyFolderGivenWithPath) {
    CommandHarness harness;
    write_file(harness.temp.path() / "target" / ".hidden", "mine");
    const Tree before = snapshot_tree(harness.temp.path());
    Context ctx = harness.context();
    NewRequest request = new_request("demo");
    request.path = "target";

    EXPECT_THROW((void)run_new(ctx, request), Error);

    EXPECT_EQ(snapshot_tree(harness.temp.path()), before);
    EXPECT_TRUE(harness.runner.commands().empty());
}

TEST(NewCommand, RejectsNamesThatAreTooLongOrHoldPathCharacters) {
    for (const std::string& name :
         {std::string(65, 'a'), std::string("a/b"), std::string("a\b"), std::string("a.b"),
          std::string("all"), std::string(non_ascii_folder)}) {
        CommandHarness harness;
        Context ctx = harness.context();

        EXPECT_THROW((void)run_new(ctx, new_request(name)), UsageError) << name;

        EXPECT_EQ(snapshot_tree(harness.temp.path()), Tree{}) << name;
    }
}

TEST(NewCommand, AcceptsANameOfSixtyFourCharacters) {
    CommandHarness harness;
    Context ctx = harness.context();
    ctx.set_dry_run(true);
    const std::string name = "a" + std::string(63, 'b');

    const int exit_code = run_new(ctx, new_request(name));

    EXPECT_EQ(exit_code, 0);
    EXPECT_NE(harness.console.out().find("would create " + name + "/apps/" + name + "/brace.toml"),
              std::string::npos)
        << harness.console.out();
}

// A static library named with 64 characters repeats the name four times in its header path.
// Where the system refuses paths that long (Windows without long path support), the write
// fails part way through and nothing may be left behind; elsewhere the workspace is complete.
TEST(NewCommand, IsAllOrNothingWhenAPathIsLongerThanTheSystemAllows) {
    CommandHarness harness;
    Context ctx = harness.context();
    const std::string name = "a" + std::string(63, 'b');
    NewRequest request = new_request(name);
    request.kind = MemberKind::static_library;
    request.vcs = Vcs::none;

    bool failed = false;
    try {
        (void)run_new(ctx, request);
    } catch (const Error&) {
        failed = true;
    }

    if (failed) {
        EXPECT_EQ(snapshot_tree(harness.temp.path()), Tree{});
    } else {
        EXPECT_TRUE(fs::is_regular_file(harness.temp.path() / name / "libs" / name / "include" /
                                        name / (name + ".hpp")));
    }
}

TEST(NewCommand, CreatesTheWorkspaceInAFolderWithANonAsciiName) {
    CommandHarness harness;
    Context ctx = harness.context();
    NewRequest request = new_request("demo");
    request.path = path_from_utf8(non_ascii_folder);

    (void)run_new(ctx, request);

    const fs::path folder = harness.temp.path() / path_from_utf8(non_ascii_folder);
    EXPECT_TRUE(fs::is_regular_file(folder / "apps" / "demo" / "src" / "main.cpp"));
    EXPECT_EQ(harness.console.out(),
              "next steps:\n  cd " + std::string(non_ascii_folder) + "\n  brace run\n");
    ASSERT_FALSE(harness.runner.commands().empty());
    EXPECT_EQ(harness.runner.commands().front().working_dir, folder);
}

} // namespace
} // namespace brace
