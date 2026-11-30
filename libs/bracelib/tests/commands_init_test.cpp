#include "bracelib/commands.hpp"
#include "bracelib/errors.hpp"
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
#include <system_error>
#include <vector>

namespace brace {
namespace {

namespace fs = std::filesystem;

using Tree = std::map<std::string, std::string>;

// A harness whose current folder is <temp>/demo, a folder holding the user's own files.
struct InitFixture {
    InitFixture() {
        write_file(folder / "README.md", "# my project\n");
        write_file(folder / "LICENSE", "MIT\n");
    }

    CommandHarness harness;
    fs::path folder = harness.temp.path() / "demo";
};

TEST(InitCommand, SetsUpTheCurrentFolderNamedAfterIt) {
    InitFixture fixture;
    Context ctx = fixture.harness.context(fixture.folder);

    const int exit_code = run_init(ctx, InitRequest{});

    EXPECT_EQ(exit_code, 0);
    EXPECT_TRUE(fs::is_regular_file(fixture.folder / "apps/demo/src/main.cpp"));
    EXPECT_NE(read_file(fixture.folder / "brace.toml").find("name = \"demo\""), std::string::npos);
    EXPECT_NE(fixture.harness.console.err().find("Created app `demo` in workspace `demo`"),
              std::string::npos);
    EXPECT_TRUE(fixture.harness.console.out().ends_with("next steps:\n  brace run\n"))
        << fixture.harness.console.out();
}

TEST(InitCommand, KeepsTheUsersFiles) {
    InitFixture fixture;
    Context ctx = fixture.harness.context(fixture.folder);

    (void)run_init(ctx, InitRequest{});

    EXPECT_EQ(read_file(fixture.folder / "README.md"), "# my project\n");
    EXPECT_EQ(read_file(fixture.folder / "LICENSE"), "MIT\n");
    EXPECT_NE(fixture.harness.console.err().find("        Kept README.md (it already exists)\n"),
              std::string::npos)
        << fixture.harness.console.err();
}

TEST(InitCommand, TakesTheNameFromTheNameOption) {
    InitFixture fixture;
    Context ctx = fixture.harness.context(fixture.folder);
    InitRequest request;
    request.name = "tools";
    request.kind = MemberKind::static_library;

    (void)run_init(ctx, request);

    EXPECT_TRUE(fs::is_regular_file(fixture.folder / "libs/tools/include/tools/tools.hpp"));
}

TEST(InitCommand, SetsUpTheFolderGivenWithPath) {
    InitFixture fixture;
    Context ctx = fixture.harness.context(fixture.harness.temp.path());
    InitRequest request;
    request.path = "demo";

    (void)run_init(ctx, request);

    EXPECT_TRUE(fs::is_regular_file(fixture.folder / "brace.toml"));
    EXPECT_TRUE(fixture.harness.console.out().ends_with("next steps:\n  cd demo\n  brace run\n"))
        << fixture.harness.console.out();
}

TEST(InitCommand, RefusesAFolderThatIsAlreadyAProject) {
    for (const std::string_view entry :
         {"CMakeLists.txt", "CMakePresets.json", "brace.toml", "apps", "libs"}) {
        InitFixture fixture;
        if (entry == "apps" || entry == "libs") {
            fs::create_directory(fixture.folder / entry);
        } else {
            write_file(fixture.folder / entry, "mine\n");
        }
        const Tree before = snapshot_tree(fixture.folder);
        Context ctx = fixture.harness.context(fixture.folder);

        try {
            (void)run_init(ctx, InitRequest{});
            FAIL() << entry << " was accepted";
        } catch (const Error& error) {
            EXPECT_EQ(std::string(error.what()),
                      std::string(entry) +
                          " already exists; `brace init` needs a folder with no CMakeLists.txt, "
                          "CMakePresets.json, brace.toml, apps/ or libs/, so use `brace new "
                          "<name>` to start in a new folder");
        }

        EXPECT_EQ(snapshot_tree(fixture.folder), before) << entry;
    }
}

TEST(InitCommand, RefusesToKeepAnExistingCMakeHelper) {
    InitFixture fixture;
    write_file(fixture.folder / "cmake" / "Coverage.cmake", "# mine\n");
    const Tree before = snapshot_tree(fixture.folder);
    Context ctx = fixture.harness.context(fixture.folder);

    EXPECT_THROW((void)run_init(ctx, InitRequest{}), Error);

    EXPECT_EQ(snapshot_tree(fixture.folder), before);
}

TEST(InitCommand, NamesTheExistingCMakeHelperFromTheCurrentFolder) {
    InitFixture fixture;
    write_file(fixture.folder / "cmake" / "Coverage.cmake", "# mine\n");
    Context ctx = fixture.harness.context(fixture.harness.temp.path());
    InitRequest request;
    request.path = "demo";

    try {
        (void)run_init(ctx, request);
        FAIL() << "an existing CMake helper was accepted";
    } catch (const Error& error) {
        EXPECT_EQ(std::string(error.what()),
                  "demo/cmake/Coverage.cmake already exists and `brace init` writes its own "
                  "CMake helpers to cmake/; move it away first");
    }
}

TEST(InitCommand, NamesKeptFilesFromTheCurrentFolder) {
    InitFixture fixture;
    Context ctx = fixture.harness.context(fixture.harness.temp.path());
    InitRequest request;
    request.path = "demo";
    request.vcs = Vcs::none;

    (void)run_init(ctx, request);

    EXPECT_NE(fixture.harness.console.err().find("Kept demo/README.md (it already exists)\n"),
              std::string::npos)
        << fixture.harness.console.err();
}

TEST(InitCommand, RejectsAFolderNameThatIsNotAValidName) {
    CommandHarness harness;
    const fs::path folder = harness.temp.path() / "my project";
    fs::create_directory(folder);
    Context ctx = harness.context(folder);

    try {
        (void)run_init(ctx, InitRequest{});
        FAIL() << "a folder name with a space was accepted";
    } catch (const UsageError& error) {
        EXPECT_STREQ(error.what(), "the folder name `my project` is not a valid workspace name; "
                                   "pass --name with a name that starts with a letter and uses "
                                   "only letters, digits, `_` and `-`");
    }

    EXPECT_TRUE(fs::is_empty(folder));
}

TEST(InitCommand, RefusesAMissingFolder) {
    CommandHarness harness;
    Context ctx = harness.context();
    InitRequest request;
    request.path = "missing";

    EXPECT_THROW((void)run_init(ctx, request), Error);

    EXPECT_FALSE(fs::exists(harness.temp.path() / "missing"));
}

TEST(InitCommand, MakesARepositoryWhenThereIsNone) {
    InitFixture fixture;
    Context ctx = fixture.harness.context(fixture.folder);

    (void)run_init(ctx, InitRequest{});

    ASSERT_EQ(fixture.harness.runner.commands().size(), 3U);
    EXPECT_EQ(fixture.harness.runner.commands().front().args,
              (std::vector<std::string>{"init", "-q"}));
    EXPECT_EQ(fixture.harness.runner.commands().front().working_dir, fixture.folder);
}

TEST(InitCommand, StagesOnlyTheFilesItCreated) {
    InitFixture fixture;
    write_file(fixture.folder / ".env", "API_KEY=x\n");
    Context ctx = fixture.harness.context(fixture.folder);

    (void)run_init(ctx, InitRequest{});

    const std::vector<Command>& commands = fixture.harness.runner.commands();
    ASSERT_EQ(commands.size(), 3U);
    const std::vector<std::string>& args = commands.at(1).args;
    ASSERT_GE(args.size(), 4U);
    EXPECT_EQ(std::vector<std::string>(args.begin(), args.begin() + 4),
              (std::vector<std::string>{"-c", "core.safecrlf=false", "add", "--"}));
    std::vector<std::string> staged(args.begin() + 4, args.end());
    std::ranges::sort(staged);
    EXPECT_EQ(staged, (std::vector<std::string>{
                          ".clang-format",
                          ".clang-tidy",
                          ".editorconfig",
                          ".github/workflows/ci.yml",
                          ".gitignore",
                          "CMakeLists.txt",
                          "CMakePresets.json",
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

TEST(InitCommand, SaysTheUsersFilesAreNotCommitted) {
    InitFixture fixture;
    Context ctx = fixture.harness.context(fixture.folder);

    (void)run_init(ctx, InitRequest{});

    EXPECT_EQ(fixture.harness.console.out(),
              "your existing files are not committed; review them and add the ones you want with "
              "`git add`\nnext steps:\n  brace run\n");
}

TEST(InitCommand, SaysNothingAboutUncommittedFilesInAnEmptyFolder) {
    CommandHarness harness;
    const fs::path folder = harness.temp.path() / "demo";
    fs::create_directory(folder);
    Context ctx = harness.context(folder);

    (void)run_init(ctx, InitRequest{});

    EXPECT_EQ(harness.console.out(), "next steps:\n  brace run\n");
}

TEST(InitCommand, RefusesAFolderInsideAnotherWorkspace) {
    InitFixture fixture;
    Context outer_ctx = fixture.harness.context(fixture.folder);
    InitRequest outer;
    outer.vcs = Vcs::none;
    (void)run_init(outer_ctx, outer);
    fs::create_directories(fixture.folder / "tools" / "gen");
    const Tree before = snapshot_tree(fixture.folder);
    Context ctx = fixture.harness.context(fixture.folder / "tools" / "gen");

    try {
        (void)run_init(ctx, InitRequest{});
        FAIL() << "a workspace inside another workspace was accepted";
    } catch (const Error& error) {
        EXPECT_EQ(std::string(error.what()),
                  "the current folder is inside the workspace at `" +
                      fixture.folder.generic_string() +
                      "`; add a member with `brace add <name>` there, or choose a folder "
                      "outside it");
    }

    EXPECT_EQ(snapshot_tree(fixture.folder), before);
}

TEST(InitCommand, IgnoresAnUnrelatedBraceTomlAboveThatDoesNotParse) {
    InitFixture fixture;
    write_file(fixture.harness.temp.path() / "brace.toml", "[package\n");
    Context ctx = fixture.harness.context(fixture.folder);
    InitRequest request;
    request.vcs = Vcs::none;

    const int exit_code = run_init(ctx, request);

    EXPECT_EQ(exit_code, 0);
    EXPECT_TRUE(fs::is_regular_file(fixture.folder / "brace.toml"));
}

TEST(InitCommand, RefusesAFolderBelowABrokenWorkspaceManifest) {
    InitFixture fixture;
    write_file(fixture.harness.temp.path() / "brace.toml", "[workspace]\nname = \"broken\n");
    Context ctx = fixture.harness.context(fixture.folder);

    EXPECT_THROW((void)run_init(ctx, InitRequest{}), Error);

    EXPECT_FALSE(fs::exists(fixture.folder / "brace.toml"));
}

TEST(InitCommand, RefusesAnEmptyMemberFolderOfAnotherWorkspace) {
    InitFixture fixture;
    Context outer_ctx = fixture.harness.context(fixture.folder);
    InitRequest outer;
    outer.vcs = Vcs::none;
    outer.kind = MemberKind::static_library;
    (void)run_init(outer_ctx, outer);
    fs::create_directory(fixture.folder / "libs" / "empty");
    Context ctx = fixture.harness.context(fixture.folder);
    InitRequest request;
    request.path = fs::path("libs") / "empty";

    EXPECT_THROW((void)run_init(ctx, request), Error);

    EXPECT_TRUE(fs::is_empty(fixture.folder / "libs" / "empty"));
}

TEST(InitCommand, RefusesToWriteThroughALinkedFolder) {
    InitFixture fixture;
    const TempDir outside;
    std::error_code error;
    fs::create_directory_symlink(outside.path(), fixture.folder / ".github", error);
    if (error) {
        GTEST_SKIP() << "this system does not let the test create symbolic links";
    }
    Context ctx = fixture.harness.context(fixture.folder);

    EXPECT_THROW((void)run_init(ctx, InitRequest{}), Error);

    EXPECT_TRUE(fs::is_empty(outside.path()));
    EXPECT_FALSE(fs::exists(fixture.folder / "brace.toml"));
}

TEST(InitCommand, LeavesAnExistingRepositoryAlone) {
    InitFixture fixture;
    write_file(fixture.folder / ".git" / "HEAD", "ref: refs/heads/main\n");
    Context ctx = fixture.harness.context(fixture.folder);

    (void)run_init(ctx, InitRequest{});

    EXPECT_TRUE(fixture.harness.runner.commands().empty());
    EXPECT_EQ(read_file(fixture.folder / ".git" / "HEAD"), "ref: refs/heads/main\n");
}

TEST(InitCommand, DryRunPrintsThePlanAndWritesNothing) {
    InitFixture fixture;
    const Tree before = snapshot_tree(fixture.folder);
    Context ctx = fixture.harness.context(fixture.folder);
    ctx.set_dry_run(true);

    (void)run_init(ctx, InitRequest{});

    EXPECT_EQ(snapshot_tree(fixture.folder), before);
    EXPECT_NE(fixture.harness.console.out().find("would create brace.toml\n"), std::string::npos);
    EXPECT_NE(fixture.harness.console.out().find("would keep README.md (it already exists)\n"),
              std::string::npos)
        << fixture.harness.console.out();
}

TEST(InitCommand, RemovesOnlyWhatItCreatedWhenAWriteFails) {
    for (const int failing_call : {1, 3, 10, 25}) {
        InitFixture fixture;
        const Tree before = snapshot_tree(fixture.folder);
        FailingFileWriter failing{fixture.harness.disk, failing_call};
        Context ctx = fixture.harness.context(failing, fixture.folder);

        EXPECT_THROW((void)run_init(ctx, InitRequest{}), Error) << failing_call;

        EXPECT_EQ(snapshot_tree(fixture.folder), before) << failing_call;
        EXPECT_TRUE(fixture.harness.runner.commands().empty()) << failing_call;
    }
}

// "żółw" (turtle) in UTF-8, written as bytes so the test does not depend on the source encoding.
constexpr std::string_view non_ascii_folder = "\xc5\xbc\xc3\xb3\xc5\x82w";

// The fixture's folder plus a repository, a .gitignore and a CI workflow of the user's own.
void add_more_user_files(const InitFixture& fixture) {
    write_file(fixture.folder / ".git" / "HEAD", "ref: refs/heads/main\n");
    write_file(fixture.folder / ".gitignore", "*.o\n");
    write_file(fixture.folder / ".github" / "workflows" / "ci.yml", "name: mine\n");
}

int calls_of_setting_up_a_folder() {
    InitFixture fixture;
    add_more_user_files(fixture);
    FailingFileWriter counting{fixture.harness.disk, INT_MAX};
    Context ctx = fixture.harness.context(counting, fixture.folder);
    (void)run_init(ctx, InitRequest{});
    return counting.calls();
}

TEST(InitCommand, RemovesOnlyWhatItCreatedWhenAnyWriteFails) {
    const int total_calls = calls_of_setting_up_a_folder();
    ASSERT_GT(total_calls, 15);
    for (int failing_call = 1; failing_call <= total_calls; ++failing_call) {
        InitFixture fixture;
        add_more_user_files(fixture);
        const Tree before = snapshot_tree(fixture.folder);
        FailingFileWriter failing{fixture.harness.disk, failing_call};
        Context ctx = fixture.harness.context(failing, fixture.folder);

        EXPECT_THROW((void)run_init(ctx, InitRequest{}), Error) << failing_call;

        EXPECT_EQ(snapshot_tree(fixture.folder), before) << failing_call;
    }
}

TEST(InitCommand, KeepsTheUsersGitignoreAndWorkflowByteForByte) {
    InitFixture fixture;
    add_more_user_files(fixture);
    Context ctx = fixture.harness.context(fixture.folder);

    (void)run_init(ctx, InitRequest{});

    EXPECT_EQ(read_file(fixture.folder / ".gitignore"), "*.o\n");
    EXPECT_EQ(read_file(fixture.folder / ".github" / "workflows" / "ci.yml"), "name: mine\n");
    EXPECT_EQ(read_file(fixture.folder / "README.md"), "# my project\n");
    EXPECT_EQ(read_file(fixture.folder / "LICENSE"), "MIT\n");
    EXPECT_EQ(read_file(fixture.folder / ".git" / "HEAD"), "ref: refs/heads/main\n");
    EXPECT_TRUE(fixture.harness.runner.commands().empty());
    EXPECT_TRUE(fs::is_regular_file(fixture.folder / "cmake" / "BraceMember.cmake"));
}

// A file named `cmake` makes the real disk write fail part way, with no injected failure.
TEST(InitCommand, LeavesTheFolderAsItWasWhenARealWriteFails) {
    InitFixture fixture;
    write_file(fixture.folder / "cmake", "a file, not a folder\n");
    const Tree before = snapshot_tree(fixture.folder);
    Context ctx = fixture.harness.context(fixture.folder);

    EXPECT_THROW((void)run_init(ctx, InitRequest{}), Error);

    EXPECT_EQ(snapshot_tree(fixture.folder), before);
    EXPECT_TRUE(fixture.harness.runner.commands().empty());
}

TEST(InitCommand, RejectsAnInvalidNameOptionAsAUsageError) {
    InitFixture fixture;
    const Tree before = snapshot_tree(fixture.folder);
    Context ctx = fixture.harness.context(fixture.folder);
    InitRequest request;
    request.name = "class";

    EXPECT_THROW((void)run_init(ctx, request), UsageError);

    EXPECT_EQ(snapshot_tree(fixture.folder), before);
}

TEST(InitCommand, NeedsTheNameOptionInAFolderWithANonAsciiName) {
    CommandHarness harness;
    const fs::path folder = harness.temp.path() / path_from_utf8(non_ascii_folder);
    fs::create_directory(folder);
    Context ctx = harness.context(folder);

    EXPECT_THROW((void)run_init(ctx, InitRequest{}), UsageError);

    EXPECT_TRUE(fs::is_empty(folder));
}

TEST(InitCommand, SetsUpAFolderWithANonAsciiNameGivenTheNameOption) {
    CommandHarness harness;
    const fs::path folder = harness.temp.path() / path_from_utf8(non_ascii_folder);
    fs::create_directory(folder);
    Context ctx = harness.context(folder);
    InitRequest request;
    request.name = "turtle";

    (void)run_init(ctx, request);

    EXPECT_TRUE(fs::is_regular_file(folder / "apps" / "turtle" / "src" / "main.cpp"));
    ASSERT_FALSE(harness.runner.commands().empty());
    EXPECT_EQ(harness.runner.commands().front().working_dir, folder);
}

} // namespace
} // namespace brace
