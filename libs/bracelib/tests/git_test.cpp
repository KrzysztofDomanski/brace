#include "bracelib/git.hpp"
#include "bracelib/process.hpp"
#include "support/command_harness.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace brace {
namespace {

namespace fs = std::filesystem;

const std::vector<std::string> add_prefix{"-c", "core.safecrlf=false", "add", "--"};

bool is_add(const Command& command) {
    return command.args.size() > add_prefix.size() &&
           std::vector<std::string>(
               command.args.begin(),
               command.args.begin() + static_cast<std::ptrdiff_t>(add_prefix.size())) == add_prefix;
}

std::vector<std::string> staged_paths(const std::vector<Command>& commands) {
    std::vector<std::string> paths;
    for (const Command& command : commands) {
        if (is_add(command)) {
            paths.insert(paths.end(),
                         command.args.begin() + static_cast<std::ptrdiff_t>(add_prefix.size()),
                         command.args.end());
        }
    }
    return paths;
}

TEST(InitRepository, StagesExactlyTheGivenFilesAndCommits) {
    CommandHarness harness;
    Context ctx = harness.context();
    const fs::path root = harness.temp.path() / "demo";

    init_repository(ctx, root, {"brace.toml", fs::path("apps") / "demo" / "src" / "main.cpp"});

    const std::vector<Command>& commands = harness.runner.commands();
    ASSERT_EQ(commands.size(), 3U);
    EXPECT_EQ(commands.at(0).args, (std::vector<std::string>{"init", "-q"}));
    EXPECT_EQ(commands.at(1).args,
              (std::vector<std::string>{"-c", "core.safecrlf=false", "add", "--", "brace.toml",
                                        "apps/demo/src/main.cpp"}));
    EXPECT_EQ(commands.at(2).args,
              (std::vector<std::string>{"commit", "-q", "-m", "Initial commit from brace"}));
    for (const Command& command : commands) {
        EXPECT_EQ(command.program, "git");
        EXPECT_EQ(command.working_dir, root);
    }
}

// The names `git rev-parse --local-env-vars` prints (git 2.44).
TEST(InitRepository, EveryStepClearsTheVariablesThatPointGitAtAnotherRepository) {
    CommandHarness harness;
    Context ctx = harness.context();

    init_repository(ctx, harness.temp.path(), {"brace.toml"});

    ASSERT_EQ(harness.runner.commands().size(), 3U);
    for (const Command& command : harness.runner.commands()) {
        EXPECT_EQ(command.unset_env,
                  (std::vector<std::string>{
                      "GIT_ALTERNATE_OBJECT_DIRECTORIES", "GIT_CONFIG", "GIT_CONFIG_PARAMETERS",
                      "GIT_CONFIG_COUNT", "GIT_OBJECT_DIRECTORY", "GIT_DIR", "GIT_WORK_TREE",
                      "GIT_IMPLICIT_WORK_TREE", "GIT_GRAFT_FILE", "GIT_INDEX_FILE",
                      "GIT_NO_REPLACE_OBJECTS", "GIT_REPLACE_REF_BASE", "GIT_PREFIX",
                      "GIT_SHALLOW_FILE", "GIT_COMMON_DIR"}))
            << display_command(command);
    }
}

TEST(InitRepository, SplitsALongFileListOverSeveralAddCalls) {
    CommandHarness harness;
    Context ctx = harness.context();
    std::vector<fs::path> files;
    std::vector<std::string> expected;
    for (int index = 0; index < 400; ++index) {
        const std::string path =
            "libs/member_" + std::to_string(index) + "/" + std::string(30, 'x');
        files.emplace_back(path);
        expected.push_back(path);
    }

    init_repository(ctx, harness.temp.path(), files);

    std::size_t add_calls = 0;
    for (const Command& command : harness.runner.commands()) {
        if (!is_add(command)) {
            continue;
        }
        ++add_calls;
        std::size_t length = 0;
        for (std::size_t index = add_prefix.size(); index < command.args.size(); ++index) {
            length += command.args.at(index).size() + 1;
        }
        EXPECT_LE(length, 8000U + 1U);
    }
    EXPECT_GE(add_calls, 2U);
    EXPECT_EQ(staged_paths(harness.runner.commands()), expected);
    EXPECT_EQ(harness.runner.commands().back().args.front(), "commit");
}

TEST(InitRepository, SaysTheWorkspaceWouldHaveNoRepositoryInADryRunWithoutGit) {
    CommandHarness harness;
    FakeToolFinder no_tools;
    Context ctx(harness.console.console(), harness.runner, harness.disk, no_tools, harness.env);
    ctx.set_cwd(harness.temp.path());
    ctx.set_dry_run(true);

    init_repository(ctx, harness.temp.path(), {"brace.toml"});

    EXPECT_EQ(harness.console.err(),
              "warning: git not found; the workspace would have no repository\n");
    EXPECT_TRUE(harness.runner.commands().empty());
}

TEST(InitRepository, SaysTheWorkspaceHasNoRepositoryWithoutGit) {
    CommandHarness harness;
    FakeToolFinder no_tools;
    Context ctx(harness.console.console(), harness.runner, harness.disk, no_tools, harness.env);
    ctx.set_cwd(harness.temp.path());

    init_repository(ctx, harness.temp.path(), {"brace.toml"});

    EXPECT_EQ(harness.console.err(),
              "warning: git not found; created the workspace without a repository\n");
}

TEST(InitRepository, GivesAPathLongerThanTheBatchLimitAnAddCallOfItsOwn) {
    CommandHarness harness;
    Context ctx = harness.context();
    const std::string long_path = std::string(9000, 'x');

    init_repository(ctx, harness.temp.path(), {"a.txt", fs::path(long_path), "b.txt"});

    std::vector<std::vector<std::string>> added;
    for (const Command& command : harness.runner.commands()) {
        if (is_add(command)) {
            added.emplace_back(command.args.begin() +
                                   static_cast<std::ptrdiff_t>(add_prefix.size()),
                               command.args.end());
        }
    }
    EXPECT_EQ(added, (std::vector<std::vector<std::string>>{{"a.txt"}, {long_path}, {"b.txt"}}));
}

TEST(InitRepository, StopsBeforeTheCommitWhenGitFailsAndSaysWhatIsLeft) {
    CommandHarness harness;
    harness.runner.script_exit_code("git", 1);
    Context ctx = harness.context();

    init_repository(ctx, harness.temp.path(), {"brace.toml"});

    ASSERT_EQ(harness.runner.commands().size(), 1U);
    EXPECT_EQ(harness.console.err(),
              "> git init -q\nwarning: git init failed; created the workspace without a "
              "repository\n");
}

} // namespace
} // namespace brace
