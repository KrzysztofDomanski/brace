#include "brace_executable_fixture.hpp"
#include "bracelib/host.hpp"
#include "bracelib/process.hpp"
#include "bracelib/utf8.hpp"
#include "support/tree_snapshot.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// End-to-end scenarios from design section 22: each creates one workspace with the built brace
// executable and drives it the way a user would. Nothing is downloaded; see `configure`.

namespace {

namespace fs = std::filesystem;

using brace::CapturedOutput;
using brace::write_file;
using brace::integration::BraceExecutable;
using brace::integration::contains;
using brace::integration::EnvironmentOverrides;
using brace::integration::first_line;
using brace::integration::succeeded;

bool is_windows_host() {
    return brace::detect_host().os == brace::HostOs::windows;
}

std::optional<fs::path> first_file_with_extension(const fs::path& folder,
                                                  const std::string& extension) {
    for (const fs::directory_entry& entry : fs::directory_iterator(folder)) {
        if (entry.is_regular_file() && entry.path().extension() == extension) {
            return entry.path();
        }
    }
    return std::nullopt;
}

// git reads no user or system configuration and commits with a fixed identity, so the scenario
// does not depend on how git is set up on the host (identity, autocrlf, signing, hooks).
EnvironmentOverrides isolated_git_environment(const fs::path& empty_config) {
    return {{"GIT_CONFIG_GLOBAL", brace::utf8_from_path(empty_config)},
            {"GIT_CONFIG_NOSYSTEM", "1"},
            {"GIT_AUTHOR_NAME", "brace integration test"},
            {"GIT_AUTHOR_EMAIL", "brace-integration@example.com"},
            {"GIT_COMMITTER_NAME", "brace integration test"},
            {"GIT_COMMITTER_EMAIL", "brace-integration@example.com"}};
}

// git exports these to hooks, so a run started from a hook (or a shell that sets them) would
// point the scenario's own git commands at the outer repository unless they are cleared.
const std::vector<std::string> repository_variables{"GIT_ALTERNATE_OBJECT_DIRECTORIES",
                                                    "GIT_CONFIG",
                                                    "GIT_CONFIG_PARAMETERS",
                                                    "GIT_CONFIG_COUNT",
                                                    "GIT_OBJECT_DIRECTORY",
                                                    "GIT_DIR",
                                                    "GIT_WORK_TREE",
                                                    "GIT_IMPLICIT_WORK_TREE",
                                                    "GIT_GRAFT_FILE",
                                                    "GIT_INDEX_FILE",
                                                    "GIT_NO_REPLACE_OBJECTS",
                                                    "GIT_REPLACE_REF_BASE",
                                                    "GIT_PREFIX",
                                                    "GIT_SHALLOW_FILE",
                                                    "GIT_COMMON_DIR"};

TEST_F(BraceExecutable, NewAppBuildsRunsAndPassesItsTests) {
    ASSERT_TRUE(succeeded(run_brace({"new", "demo", "--vcs", "none"}, scratch())));
    const fs::path root = scratch() / "demo";
    ASSERT_TRUE(succeeded(configure(root, "dev")));
    ASSERT_TRUE(succeeded(run_brace({"build"}, root)));

    const CapturedOutput greeting = run_brace({"run"}, root);
    const CapturedOutput test = run_brace({"test"}, root);

    EXPECT_TRUE(succeeded(greeting));
    EXPECT_TRUE(contains(greeting.output, "Hello from demo!")) << greeting.output;
    EXPECT_TRUE(succeeded(test));
    EXPECT_TRUE(contains(test.output, "100% tests passed, 0 tests failed out of 1")) << test.output;
}

TEST_F(BraceExecutable, NewStaticLibraryBuildsTestsAndRunsItsExample) {
    ASSERT_TRUE(succeeded(run_brace({"new", "mathkit", "--static", "--vcs", "none"}, scratch())));
    const fs::path root = scratch() / "mathkit";
    ASSERT_TRUE(succeeded(configure(root, "dev")));
    ASSERT_TRUE(succeeded(run_brace({"build"}, root)));

    const CapturedOutput test = run_brace({"test"}, root);
    const CapturedOutput example = run_brace({"run", "--example", "basic"}, root);

    EXPECT_TRUE(succeeded(test));
    EXPECT_TRUE(contains(test.output, "100% tests passed, 0 tests failed out of 1")) << test.output;
    EXPECT_TRUE(succeeded(example));
    EXPECT_TRUE(contains(example.output, "2 + 3 = 5")) << example.output;
}

// The test and the example load the shared library with this process's PATH unchanged; on
// Windows that works only because the DLL is built into bin/ next to them.
TEST_F(BraceExecutable, NewSharedLibraryLoadsWithoutPathChanges) {
    ASSERT_TRUE(succeeded(run_brace({"new", "plug", "--shared", "--vcs", "none"}, scratch())));
    const fs::path root = scratch() / "plug";
    ASSERT_TRUE(succeeded(configure(root, "dev")));
    ASSERT_TRUE(succeeded(run_brace({"build"}, root)));

    const CapturedOutput test = run_brace({"test"}, root);
    const CapturedOutput example = run_brace({"run", "--example", "basic"}, root);

    if (is_windows_host()) {
        EXPECT_TRUE(fs::is_regular_file(root / "build/dev/bin/plug.dll"))
            << "the DLL must be built into bin/ so the test and example find it without PATH";
        EXPECT_TRUE(fs::is_regular_file(root / "build/dev/bin/plug_tests.exe"));
    }
    EXPECT_TRUE(succeeded(test));
    EXPECT_TRUE(contains(test.output, "100% tests passed, 0 tests failed out of 1")) << test.output;
    EXPECT_TRUE(succeeded(example));
    EXPECT_TRUE(contains(example.output, "2 + 3 = 5")) << example.output;
}

// Started directly, not through brace or CTest, with this process's environment: nothing could
// have added the library's folder to PATH, so the loader finds it beside the executables.
TEST_F(BraceExecutable, SharedLibraryExecutablesStartDirectlyWithoutPathChanges) {
    ASSERT_TRUE(succeeded(run_brace({"new", "plug", "--shared", "--vcs", "none"}, scratch())));
    const fs::path root = scratch() / "plug";
    ASSERT_TRUE(succeeded(configure(root, "dev")));
    ASSERT_TRUE(succeeded(run_brace({"build"}, root)));
    const std::string suffix = is_windows_host() ? ".exe" : "";
    const fs::path bin = root / "build/dev/bin";

    const CapturedOutput tests =
        run(brace::utf8_from_path(bin / ("plug_tests" + suffix)), {}, root);
    const CapturedOutput example =
        run(brace::utf8_from_path(bin / ("plug_example_basic" + suffix)), {}, root);

    EXPECT_TRUE(succeeded(tests));
    EXPECT_TRUE(contains(tests.output, "[  PASSED  ] 1 test.")) << tests.output;
    EXPECT_TRUE(succeeded(example));
    EXPECT_TRUE(contains(example.output, "2 + 3 = 5")) << example.output;
}

// The server's main is rewritten to call the static library, so the run proves that
// `add --dep core` made core's headers visible and linked it in.
TEST_F(BraceExecutable, AddedMembersBuildLinkAndTestSeparately) {
    ASSERT_TRUE(succeeded(run_brace({"new", "ws", "--vcs", "none"}, scratch())));
    const fs::path root = scratch() / "ws";
    ASSERT_TRUE(succeeded(run_brace({"add", "core", "--static"}, root)));
    ASSERT_TRUE(succeeded(run_brace({"add", "plug", "--shared"}, root)));
    ASSERT_TRUE(succeeded(run_brace({"add", "server", "--app", "--dep", "core"}, root)));
    write_file(root / "apps/server/src/main.cpp", R"(#include "core/core.hpp"
#include "server/greet.hpp"

#include <iostream>

int main() {
    std::cout << server::greet("server") << " core::add(2, 3) = " << core::add(2, 3) << '\n';
    return 0;
}
)");
    ASSERT_TRUE(succeeded(configure(root, "dev")));
    ASSERT_TRUE(succeeded(run_brace({"build"}, root)));

    const CapturedOutput test_all = run_brace({"test"}, root);
    const CapturedOutput test_core = run_brace({"test", "-p", "core"}, root);
    const CapturedOutput run_server = run_brace({"run", "-p", "server"}, root);

    EXPECT_TRUE(succeeded(test_all));
    EXPECT_TRUE(contains(test_all.output, "100% tests passed, 0 tests failed out of 4"))
        << test_all.output;
    EXPECT_TRUE(contains(test_all.output, "ws.Greet.SaysHelloFromTheGivenName")) << test_all.output;
    EXPECT_TRUE(contains(test_all.output, "core.Add.ReturnsTheSum")) << test_all.output;
    EXPECT_TRUE(contains(test_all.output, "plug.Add.ReturnsTheSum")) << test_all.output;
    EXPECT_TRUE(contains(test_all.output, "server.Greet.SaysHelloFromTheGivenName"))
        << test_all.output;
    EXPECT_TRUE(succeeded(test_core));
    EXPECT_TRUE(contains(test_core.output, "core.Add.ReturnsTheSum")) << test_core.output;
    EXPECT_FALSE(contains(test_core.output, "ws.Greet")) << test_core.output;
    EXPECT_FALSE(contains(test_core.output, "plug.Add")) << test_core.output;
    EXPECT_FALSE(contains(test_core.output, "server.Greet")) << test_core.output;
    EXPECT_TRUE(contains(test_core.output, "100% tests passed, 0 tests failed out of 1"))
        << test_core.output;
    EXPECT_TRUE(succeeded(run_server));
    EXPECT_TRUE(contains(run_server.output, "Hello from server! core::add(2, 3) = 5"))
        << run_server.output;
}

TEST_F(BraceExecutable, GeneratedPresetsAreAcceptedByCMake) {
    ASSERT_TRUE(succeeded(run_brace({"new", "presets", "--vcs", "none"}, scratch())));
    const fs::path root = scratch() / "presets";

    const CapturedOutput presets = run("cmake", {"--list-presets"}, root);

    EXPECT_TRUE(succeeded(presets));
    EXPECT_TRUE(contains(presets.output, "\"dev\"")) << presets.output;
    EXPECT_TRUE(contains(presets.output, "\"ci\"")) << presets.output;
}

// Covers the sources of every member kind: the app from `new`, a static and a shared library
// from `add`.
TEST_F(BraceExecutable, NewMembersOfEveryKindAreFormatted) {
    if (const std::optional<std::string> reason =
            unusable_llvm_tool("clang-format", "BRACE_CLANG_FORMAT")) {
        GTEST_SKIP() << *reason;
    }
    ASSERT_TRUE(succeeded(run_brace({"new", "fmtcheck", "--vcs", "none"}, scratch())));
    const fs::path root = scratch() / "fmtcheck";
    ASSERT_TRUE(succeeded(run_brace({"add", "core", "--static"}, root)));
    ASSERT_TRUE(succeeded(run_brace({"add", "plug", "--shared"}, root)));

    const CapturedOutput check = run_brace({"fmt", "--check"}, root);

    EXPECT_TRUE(succeeded(check));
    EXPECT_TRUE(contains(check.output, "Checked 12 files, all formatted")) << check.output;
    EXPECT_FALSE(contains(check.output, "not formatted")) << check.output;
}

// Covers the sources of every member kind, as above. clang-tidy reads the compile commands of
// the configured dev build.
TEST_F(BraceExecutable, NewMembersOfEveryKindPassLint) {
    if (const std::optional<std::string> reason =
            unusable_llvm_tool("clang-tidy", "BRACE_CLANG_TIDY")) {
        GTEST_SKIP() << *reason;
    }
    ASSERT_TRUE(succeeded(run_brace({"new", "lintcheck", "--vcs", "none"}, scratch())));
    const fs::path root = scratch() / "lintcheck";
    ASSERT_TRUE(succeeded(run_brace({"add", "core", "--static"}, root)));
    ASSERT_TRUE(succeeded(run_brace({"add", "plug", "--shared"}, root)));
    ASSERT_TRUE(succeeded(configure(root, "dev")));

    const CapturedOutput lint = run_brace({"lint"}, root);

    EXPECT_TRUE(succeeded(lint));
    EXPECT_TRUE(contains(lint.output, "Linted 9 files")) << lint.output;
}

TEST_F(BraceExecutable, DistBuildIsPackagedByCPack) {
    ASSERT_TRUE(succeeded(run_brace({"new", "pack", "--static", "--vcs", "none"}, scratch())));
    const fs::path root = scratch() / "pack";
    ASSERT_TRUE(succeeded(configure(root, "dist")));
    ASSERT_TRUE(succeeded(run_brace({"build", "--dist"}, root)));

    const CapturedOutput package = run("cpack", {"--preset", "dist"}, root);

    ASSERT_TRUE(succeeded(package));
    const std::optional<fs::path> zip = first_file_with_extension(root / "build/dist", ".zip");
    ASSERT_TRUE(zip.has_value()) << package.output;
    const CapturedOutput listing =
        run("cmake", {"-E", "tar", "tf", brace::utf8_from_path(*zip)}, root);
    ASSERT_TRUE(succeeded(listing));
    EXPECT_TRUE(contains(listing.output, "include/pack/pack.hpp")) << listing.output;
    EXPECT_TRUE(contains(listing.output, "lib/cmake/pack/packConfig.cmake")) << listing.output;
    EXPECT_FALSE(contains(listing.output, "gtest")) << listing.output;
}

TEST_F(BraceExecutable, NewWithGitMakesOneCommitAndLeavesACleanTree) {
    if (!has_tool("git")) {
        GTEST_SKIP() << "git not found on PATH";
    }
    const fs::path git_config = scratch() / "empty.gitconfig";
    write_file(git_config, "");
    const EnvironmentOverrides git_env = isolated_git_environment(git_config);
    // As if brace ran from another repository's hook: its git calls must ignore these.
    const fs::path other_repository = scratch() / "other-repository";
    EnvironmentOverrides hook_env = git_env;
    hook_env.emplace_back("GIT_DIR", brace::utf8_from_path(other_repository / ".git"));
    hook_env.emplace_back("GIT_WORK_TREE", brace::utf8_from_path(other_repository));
    hook_env.emplace_back("GIT_INDEX_FILE", brace::utf8_from_path(other_repository / "index"));
    // git stops with "unable to parse command-line config" on either of these unless brace clears
    // them, as it must for the `git -c` settings of an outer git command.
    hook_env.emplace_back("GIT_CONFIG_PARAMETERS", "not-a-config-parameter");
    hook_env.emplace_back("GIT_CONFIG_COUNT", "not-a-count");

    ASSERT_TRUE(succeeded(run_brace({"new", "gitdemo"}, scratch(), hook_env)));
    const fs::path root = scratch() / "gitdemo";

    const CapturedOutput commits =
        run("git", {"rev-list", "--count", "HEAD"}, root, git_env, repository_variables);
    const CapturedOutput status =
        run("git", {"status", "--porcelain"}, root, git_env, repository_variables);

    EXPECT_TRUE(succeeded(commits));
    EXPECT_EQ(first_line(commits.output), "1") << commits.output;
    EXPECT_TRUE(succeeded(status));
    EXPECT_EQ(status.output, "");
    EXPECT_FALSE(fs::exists(other_repository));
}

// Design section 22 lists one host where the asan preset cannot build: Clang on Windows for an
// architecture other than x64 or ARM64, where Sanitizers.cmake stops configure. Only then is the
// scenario skipped; any other configure failure fails it.
TEST_F(BraceExecutable, TestUnderAddressSanitizerPasses) {
    ASSERT_TRUE(succeeded(run_brace({"new", "sanapp", "--vcs", "none"}, scratch())));
    const fs::path root = scratch() / "sanapp";
    const CapturedOutput configured = configure(root, "asan");
    if (configured.exit_code != 0 &&
        contains(configured.output, "Clang ASan on Windows is not supported for the")) {
        GTEST_SKIP() << "the asan preset is not supported by this host's compiler:\n"
                     << configured.output;
    }
    ASSERT_TRUE(succeeded(configured));

    const CapturedOutput test = run_brace({"test", "--sanitize", "address"}, root);

    EXPECT_TRUE(succeeded(test));
    EXPECT_TRUE(contains(test.output, "100% tests passed, 0 tests failed out of 1")) << test.output;
}

} // namespace
