#include "bracelib/commands.hpp"
#include "bracelib/environment.hpp"
#include "bracelib/errors.hpp"
#include "bracelib/host.hpp"
#include "bracelib/member.hpp"
#include "bracelib/process.hpp"
#include "bracelib/requests.hpp"
#include "bracelib/tools.hpp"
#include "bracelib/utf8.hpp"
#include "support/command_harness.hpp"
#include "support/failing_file_writer.hpp"
#include "support/tree_snapshot.hpp"

#include <gtest/gtest.h>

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

// A fresh `brace new demo --vcs none` workspace in a temp folder, with the root as the current
// folder.
struct AddFixture {
    AddFixture() {
        NewRequest request;
        request.name = "demo";
        request.vcs = Vcs::none;
        Context ctx = harness.context();
        (void)run_new(ctx, request);
    }

    // Runs `brace add` from `cwd`, the root unless given.
    void add(const AddRequest& request) { add(request, root); }
    void add(const AddRequest& request, const fs::path& cwd) {
        Context ctx = harness.context(cwd);
        (void)run_add(ctx, request);
    }

    CommandHarness harness;
    fs::path root = harness.temp.path() / "demo";
};

AddRequest add_request(std::string name, MemberKind kind, std::vector<std::string> deps = {}) {
    AddRequest request;
    request.name = std::move(name);
    request.kind = kind;
    request.deps = std::move(deps);
    return request;
}

// The lines between the marker lines of the root CMakeLists.txt.
std::vector<std::string> members_block(const std::string& cmake) {
    std::vector<std::string> lines;
    const std::string begin = "# brace:members:begin\n";
    std::size_t position = cmake.find(begin) + begin.size();
    while (true) {
        const std::size_t end = cmake.find('\n', position);
        std::string line = cmake.substr(position, end - position);
        if (line == "# brace:members:end" || end == std::string::npos) {
            return lines;
        }
        lines.push_back(std::move(line));
        position = end + 1;
    }
}

std::vector<std::string> paths_under(const fs::path& folder) {
    std::vector<std::string> paths;
    for (const auto& [path, content] : snapshot_tree(folder)) {
        if (content != "<dir>") {
            paths.push_back(path);
        }
    }
    return paths;
}

// Runs `brace add` expecting an Error that is not a UsageError, and checks the workspace did not
// change. Returns the message.
std::string expect_refused(AddFixture& fixture, const AddRequest& request, const fs::path& cwd) {
    const Tree before = snapshot_tree(fixture.harness.temp.path());
    Context ctx = fixture.harness.context(cwd);
    std::string message;
    try {
        (void)run_add(ctx, request);
        ADD_FAILURE() << "brace add " << request.name << " was accepted";
    } catch (const UsageError& error) {
        ADD_FAILURE() << "expected exit 1, got a usage error: " << error.what();
    } catch (const Error& error) {
        message = error.what();
    }
    EXPECT_EQ(snapshot_tree(fixture.harness.temp.path()), before) << message;
    return message;
}

std::string expect_refused(AddFixture& fixture, const AddRequest& request) {
    return expect_refused(fixture, request, fixture.root);
}

TEST(AddCommand, AddsAStaticLibrary) {
    AddFixture fixture;

    fixture.add(add_request("core", MemberKind::static_library));

    EXPECT_EQ(paths_under(fixture.root / "libs"), (std::vector<std::string>{
                                                      "core/CMakeLists.txt",
                                                      "core/brace.toml",
                                                      "core/examples/basic.cpp",
                                                      "core/include/core/core.hpp",
                                                      "core/src/core.cpp",
                                                      "core/tests/CMakeLists.txt",
                                                      "core/tests/core_test.cpp",
                                                  }));
    EXPECT_EQ(read_file(fixture.root / "libs/core/brace.toml"), R"([package]
name = "core"
kind = "static"
)");
    EXPECT_NE(
        fixture.harness.console.err().find("       Added static library `core` at libs/core\n"),
        std::string::npos)
        << fixture.harness.console.err();
}

TEST(AddCommand, ListsTheMemberInBothRootFiles) {
    AddFixture fixture;

    fixture.add(add_request("core", MemberKind::static_library));

    EXPECT_EQ(read_file(fixture.root / "brace.toml"), R"([workspace]
name = "demo"
version = "0.1.0"
std = 20
members = ["apps/demo", "libs/core"]

[profile]
default = "dev"
)");
    EXPECT_EQ(
        members_block(read_file(fixture.root / "CMakeLists.txt")),
        (std::vector<std::string>{"add_subdirectory(libs/core)", "add_subdirectory(apps/demo)"}));
}

TEST(AddCommand, KeepsLibrariesBeforeApps) {
    AddFixture fixture;

    fixture.add(add_request("core", MemberKind::static_library));
    fixture.add(add_request("plug", MemberKind::shared_library));
    fixture.add(add_request("server", MemberKind::app, {"core"}));

    EXPECT_EQ(members_block(read_file(fixture.root / "CMakeLists.txt")),
              (std::vector<std::string>{
                  "add_subdirectory(libs/core)",
                  "add_subdirectory(libs/plug)",
                  "add_subdirectory(apps/demo)",
                  "add_subdirectory(apps/server)",
              }));
    EXPECT_NE(read_file(fixture.root / "brace.toml")
                  .find(R"(members = ["apps/demo", "libs/core", "libs/plug", "apps/server"])"),
              std::string::npos);
}

TEST(AddCommand, LinksAnAppToItsDependency) {
    AddFixture fixture;
    fixture.add(add_request("core", MemberKind::static_library));

    fixture.add(add_request("server", MemberKind::app, {"core"}));

    EXPECT_NE(read_file(fixture.root / "apps/server/CMakeLists.txt")
                  .find("target_link_libraries(server_core PUBLIC demo::core)"),
              std::string::npos);
}

TEST(AddCommand, LinksALibraryToItsDependencyOnce) {
    AddFixture fixture;
    fixture.add(add_request("core", MemberKind::static_library));

    fixture.add(add_request("util", MemberKind::static_library, {"core", "core"}));

    EXPECT_NE(read_file(fixture.root / "libs/util/CMakeLists.txt")
                  .find("target_link_libraries(util PUBLIC demo::core)\n"),
              std::string::npos);
}

TEST(AddCommand, CreatesNoGitCommit) {
    AddFixture fixture;

    fixture.add(add_request("core", MemberKind::static_library));

    EXPECT_TRUE(fixture.harness.runner.commands().empty());
}

TEST(AddCommand, WorksFromASubfolderOfTheWorkspace) {
    AddFixture fixture;

    fixture.add(add_request("core", MemberKind::static_library), fixture.root / "apps" / "demo");

    EXPECT_TRUE(fs::is_regular_file(fixture.root / "libs/core/src/core.cpp"));
}

TEST(AddCommand, PutsTheMemberAtTheGivenPath) {
    AddFixture fixture;
    AddRequest request = add_request("gen", MemberKind::app);
    request.path = fs::path("tools") / "gen";

    fixture.add(request);

    EXPECT_TRUE(fs::is_regular_file(fixture.root / "tools/gen/src/main.cpp"));
    EXPECT_NE(
        read_file(fixture.root / "brace.toml").find(R"(members = ["apps/demo", "tools/gen"])"),
        std::string::npos);
    EXPECT_EQ(members_block(read_file(fixture.root / "CMakeLists.txt")).back(),
              "add_subdirectory(tools/gen)");
}

TEST(AddCommand, TakesThePathRelativeToTheCurrentFolder) {
    AddFixture fixture;
    fs::create_directories(fixture.root / "tools");
    AddRequest request = add_request("gen", MemberKind::app);
    request.path = "gen";

    fixture.add(request, fixture.root / "tools");

    EXPECT_TRUE(fs::is_regular_file(fixture.root / "tools/gen/brace.toml"));
}

TEST(AddCommand, RefusesANameAMemberAlreadyHas) {
    AddFixture fixture;

    const std::string message =
        expect_refused(fixture, add_request("demo", MemberKind::static_library));

    EXPECT_EQ(message, "the workspace already has a member named `demo` (apps/demo); choose "
                       "another name");
}

TEST(AddCommand, RefusesANameThatClashesWithAnotherMembersTarget) {
    AddFixture fixture;

    const std::string message =
        expect_refused(fixture, add_request("Demo_Core", MemberKind::static_library));

    EXPECT_EQ(message, "a member named `Demo_Core` would add the CMake target `demo_core`, which "
                       "member `demo` (apps/demo) already has; choose another name");
}

TEST(AddCommand, RefusesAMissingDependency) {
    AddFixture fixture;

    const std::string message =
        expect_refused(fixture, add_request("server", MemberKind::app, {"nothing"}));

    EXPECT_EQ(message, "--dep `nothing` is not a member of this workspace; add the library first "
                       "with `brace add nothing --static`");
}

TEST(AddCommand, RefusesAnAppAsDependency) {
    AddFixture fixture;

    const std::string message =
        expect_refused(fixture, add_request("server", MemberKind::app, {"demo"}));

    EXPECT_EQ(message, "--dep `demo` (apps/demo) is an app; only library members can be linked");
}

TEST(AddCommand, RefusesWhenTheMarkerLinesAreMissing) {
    AddFixture fixture;
    std::string cmake = read_file(fixture.root / "CMakeLists.txt");
    cmake.erase(cmake.find("# brace:members:end\n"),
                std::string_view("# brace:members:end\n").size());
    write_file(fixture.root / "CMakeLists.txt", cmake);

    const std::string message =
        expect_refused(fixture, add_request("core", MemberKind::static_library));

    EXPECT_NE(message.find("# brace:members:end"), std::string::npos) << message;
}

TEST(AddCommand, RefusesAPathOutsideTheWorkspace) {
    AddFixture fixture;
    AddRequest request = add_request("core", MemberKind::static_library);
    request.path = fs::path("..") / "elsewhere";

    const std::string message = expect_refused(fixture, request);

    EXPECT_EQ(message, "--path `../elsewhere` is not inside the workspace at `" +
                           fixture.root.generic_string() +
                           "`; choose a folder inside it, such as libs/core");
}

TEST(AddCommand, SuggestsAnAppsFolderForAnAppPathOutsideTheWorkspace) {
    AddFixture fixture;
    AddRequest request = add_request("server", MemberKind::app);
    request.path = fs::path("..") / "elsewhere";

    const std::string message = expect_refused(fixture, request);

    EXPECT_TRUE(message.ends_with("; choose a folder inside it, such as apps/server")) << message;
}

TEST(AddCommand, RefusesAnAbsolutePathOutsideTheWorkspace) {
    AddFixture fixture;
    AddRequest request = add_request("core", MemberKind::static_library);
    request.path = fixture.harness.temp.path() / "elsewhere";

    (void)expect_refused(fixture, request);
}

TEST(AddCommand, RefusesThePathOfTheRootItself) {
    AddFixture fixture;
    AddRequest request = add_request("core", MemberKind::static_library);
    request.path = ".";

    (void)expect_refused(fixture, request);
}

TEST(AddCommand, RefusesAPathInsideBuild) {
    AddFixture fixture;
    AddRequest request = add_request("core", MemberKind::static_library);
    request.path = fs::path("Build") / "core";

    const std::string message = expect_refused(fixture, request);

    EXPECT_EQ(message, "member path `Build/core` is inside build/, which `brace clean` deletes; "
                       "choose another folder");
}

TEST(AddCommand, RefusesAPathInsideAnotherMember) {
    AddFixture fixture;
    AddRequest request = add_request("core", MemberKind::static_library);
    request.path = fs::path("apps") / "demo" / "core";

    const std::string message = expect_refused(fixture, request);

    EXPECT_EQ(message, "member path `apps/demo/core` overlaps member `demo` (apps/demo); choose a "
                       "folder outside every member");
}

TEST(AddCommand, RefusesAPathAroundAnotherMember) {
    AddFixture fixture;
    AddRequest request = add_request("core", MemberKind::static_library);
    request.path = "apps";

    (void)expect_refused(fixture, request);
}

TEST(AddCommand, RefusesAPathCMakeCannotTakeUnquoted) {
    AddFixture fixture;
    AddRequest request = add_request("core", MemberKind::static_library);
    request.path = fs::path("my libs") / "core";

    (void)expect_refused(fixture, request);
}

TEST(AddCommand, RefusesAPathThatLeavesTheWorkspaceThroughALink) {
    AddFixture fixture;
    fs::create_directory(fixture.harness.temp.path() / "outside");
    std::error_code error;
    fs::create_directory_symlink(fixture.harness.temp.path() / "outside", fixture.root / "linked",
                                 error);
    if (error) {
        GTEST_SKIP() << "this system does not let the test create symbolic links";
    }
    AddRequest request = add_request("core", MemberKind::static_library);
    request.path = fs::path("linked") / "core";

    const std::string message = expect_refused(fixture, request);

    EXPECT_NE(message.find("leads outside the workspace through a link"), std::string::npos)
        << message;
    EXPECT_TRUE(fs::is_empty(fixture.harness.temp.path() / "outside"));
}

TEST(AddCommand, RefusesToRunOutsideAWorkspace) {
    AddFixture fixture;
    fs::create_directory(fixture.harness.temp.path() / "elsewhere");

    const std::string message = expect_refused(fixture, add_request("core", MemberKind::app),
                                               fixture.harness.temp.path() / "elsewhere");

    EXPECT_EQ(message,
              "not inside a brace workspace (no brace.toml with [workspace] in this folder "
              "or above it); run `brace new <name>` or `brace init` first");
}

TEST(AddCommand, RejectsAnInvalidNameAsAUsageError) {
    AddFixture fixture;
    const Tree before = snapshot_tree(fixture.root);
    Context ctx = fixture.harness.context(fixture.root);

    EXPECT_THROW((void)run_add(ctx, add_request("../x", MemberKind::app)), UsageError);

    EXPECT_EQ(snapshot_tree(fixture.root), before);
}

TEST(AddCommand, DryRunPrintsThePlanAndWritesNothing) {
    AddFixture fixture;
    const Tree before = snapshot_tree(fixture.root);
    Context ctx = fixture.harness.context(fixture.root);
    ctx.set_dry_run(true);

    (void)run_add(ctx, add_request("core", MemberKind::static_library));

    EXPECT_EQ(snapshot_tree(fixture.root), before);
    const std::string out = fixture.harness.console.out();
    EXPECT_NE(out.find("would create libs/core/src/core.cpp\n"), std::string::npos) << out;
    EXPECT_NE(out.find("would update brace.toml\nwould update CMakeLists.txt\n"), std::string::npos)
        << out;
}

int calls_of_adding_a_static_library() {
    AddFixture fixture;
    FailingFileWriter counting{fixture.harness.disk, INT_MAX};
    Context ctx = fixture.harness.context(counting, fixture.root);
    (void)run_add(ctx, add_request("core", MemberKind::static_library));
    return counting.calls();
}

TEST(AddCommand, LeavesTheWorkspaceAsItWasWhenAnyWriteFails) {
    const int total_calls = calls_of_adding_a_static_library();
    // 7 folders (libs, libs/core and five below it), 7 files and 2 replacements.
    ASSERT_EQ(total_calls, 16);
    for (int failing_call = 1; failing_call <= total_calls; ++failing_call) {
        AddFixture fixture;
        const Tree before = snapshot_tree(fixture.harness.temp.path());
        FailingFileWriter failing{fixture.harness.disk, failing_call};
        Context ctx = fixture.harness.context(failing, fixture.root);

        EXPECT_THROW((void)run_add(ctx, add_request("core", MemberKind::static_library)), Error)
            << failing_call;

        EXPECT_EQ(snapshot_tree(fixture.harness.temp.path()), before) << failing_call;
    }
}

// "żółw" (turtle) in UTF-8, written as bytes so the test does not depend on the source encoding.
constexpr std::string_view non_ascii_folder = "\xc5\xbc\xc3\xb3\xc5\x82w";

TEST(AddCommand, RejectsEveryInvalidNameOfTheSpecAsAUsageError) {
    for (const std::string_view name : {"1abc", "class", "a b", "../x", "test", "", "a/b"}) {
        AddFixture fixture;
        const Tree before = snapshot_tree(fixture.harness.temp.path());
        Context ctx = fixture.harness.context(fixture.root);

        EXPECT_THROW((void)run_add(ctx, add_request(std::string(name), MemberKind::app)),
                     UsageError)
            << name;

        EXPECT_EQ(snapshot_tree(fixture.harness.temp.path()), before) << name;
    }
}

TEST(AddCommand, RefusesAMemberNameThatDiffersOnlyInCase) {
    AddFixture fixture;

    const std::string message =
        expect_refused(fixture, add_request("DEMO", MemberKind::shared_library));

    EXPECT_EQ(message, "the workspace already has a member named `demo` (apps/demo); choose "
                       "another name");
}

TEST(AddCommand, RefusesANameThatClashesWithALibraryTestTarget) {
    AddFixture fixture;
    fixture.add(add_request("core", MemberKind::static_library));

    const std::string message = expect_refused(fixture, add_request("Core_Tests", MemberKind::app));

    EXPECT_NE(message.find("`core_tests`"), std::string::npos) << message;
}

TEST(AddCommand, RefusesWhenAnyOfSeveralDependenciesIsMissing) {
    AddFixture fixture;
    fixture.add(add_request("core", MemberKind::static_library));

    const std::string message =
        expect_refused(fixture, add_request("server", MemberKind::app, {"core", "nothing"}));

    EXPECT_NE(message.find("`nothing`"), std::string::npos) << message;
}

TEST(AddCommand, RefusesADependencyWhoseNameDiffersInCase) {
    AddFixture fixture;
    fixture.add(add_request("core", MemberKind::static_library));

    (void)expect_refused(fixture, add_request("server", MemberKind::app, {"Core"}));
}

TEST(AddCommand, RefusesWhenTheBeginMarkerLineIsMissing) {
    AddFixture fixture;
    std::string cmake = read_file(fixture.root / "CMakeLists.txt");
    cmake.erase(cmake.find("# brace:members:begin\n"),
                std::string_view("# brace:members:begin\n").size());
    write_file(fixture.root / "CMakeLists.txt", cmake);

    const std::string message =
        expect_refused(fixture, add_request("core", MemberKind::static_library));

    EXPECT_NE(message.find("missing the line `# brace:members:begin`"), std::string::npos)
        << message;
}

TEST(AddCommand, RefusesAPathInsideBuildGivenFromASubfolder) {
    AddFixture fixture;
    AddRequest request = add_request("core", MemberKind::static_library);
    request.path = fs::path("..") / ".." / "build" / "core";

    const std::string message = expect_refused(fixture, request, fixture.root / "apps" / "demo");

    EXPECT_NE(message.find("inside build/"), std::string::npos) << message;
}

TEST(AddCommand, RefusesAPathOutsideTheWorkspaceGivenFromASubfolder) {
    AddFixture fixture;
    AddRequest request = add_request("core", MemberKind::static_library);
    request.path = fs::path("..") / ".." / ".." / "core";

    const std::string message = expect_refused(fixture, request, fixture.root / "apps" / "demo");

    EXPECT_NE(message.find("is not inside the workspace"), std::string::npos) << message;
}

// A file where the member folder should go makes the real disk write fail part way.
TEST(AddCommand, LeavesTheWorkspaceAsItWasWhenARealWriteFails) {
    AddFixture fixture;
    write_file(fixture.root / "extras", "a file, not a folder\n");
    AddRequest request = add_request("core", MemberKind::static_library);
    request.path = "extras";

    (void)expect_refused(fixture, request);
}

int calls_of_adding_an_app_with_a_dependency() {
    AddFixture fixture;
    fixture.add(add_request("core", MemberKind::static_library));
    FailingFileWriter counting{fixture.harness.disk, INT_MAX};
    Context ctx = fixture.harness.context(counting, fixture.root);
    (void)run_add(ctx, add_request("server", MemberKind::app, {"core"}));
    return counting.calls();
}

TEST(AddCommand, LeavesTheWorkspaceAsItWasWhenAnyWriteFailsForAnAppWithADependency) {
    const int total_calls = calls_of_adding_an_app_with_a_dependency();
    ASSERT_GT(total_calls, 10);
    for (int failing_call = 1; failing_call <= total_calls; ++failing_call) {
        AddFixture fixture;
        fixture.add(add_request("core", MemberKind::static_library));
        const Tree before = snapshot_tree(fixture.harness.temp.path());
        FailingFileWriter failing{fixture.harness.disk, failing_call};
        Context ctx = fixture.harness.context(failing, fixture.root);

        EXPECT_THROW((void)run_add(ctx, add_request("server", MemberKind::app, {"core"})), Error)
            << failing_call;

        EXPECT_EQ(snapshot_tree(fixture.harness.temp.path()), before) << failing_call;
    }
}

TEST(AddCommand, WorksInAWorkspaceInsideAFolderWithANonAsciiName) {
    CommandHarness harness;
    const fs::path parent = harness.temp.path() / path_from_utf8(non_ascii_folder);
    fs::create_directory(parent);
    NewRequest new_workspace;
    new_workspace.name = "demo";
    new_workspace.vcs = Vcs::none;
    Context new_ctx = harness.context(parent);
    (void)run_new(new_ctx, new_workspace);
    const fs::path root = parent / "demo";
    Context ctx = harness.context(root);

    (void)run_add(ctx, add_request("core", MemberKind::static_library));

    EXPECT_TRUE(fs::is_regular_file(root / "libs" / "core" / "src" / "core.cpp"));
    EXPECT_NE(read_file(root / "brace.toml").find(R"(members = ["apps/demo", "libs/core"])"),
              std::string::npos)
        << read_file(root / "brace.toml");
}

TEST(AddCommand, DryRunWritesNothingForAnAppWithADependency) {
    AddFixture fixture;
    fixture.add(add_request("core", MemberKind::static_library));
    const Tree before = snapshot_tree(fixture.harness.temp.path());
    Context ctx = fixture.harness.context(fixture.root);
    ctx.set_dry_run(true);

    const int exit_code = run_add(ctx, add_request("server", MemberKind::app, {"core"}));

    EXPECT_EQ(exit_code, 0);
    EXPECT_EQ(snapshot_tree(fixture.harness.temp.path()), before);
    EXPECT_TRUE(fixture.harness.runner.commands().empty());
}

TEST(AddCommand, RefusesAPathInsideTheCMakeHelpersFolder) {
    AddFixture fixture;
    AddRequest request = add_request("core", MemberKind::static_library);
    request.path = fs::path("CMake") / "core";

    const std::string message = expect_refused(fixture, request);

    EXPECT_EQ(message, "member path `CMake/core` is inside cmake/, which holds the workspace's "
                       "CMake helpers; choose another folder");
}

TEST(AddCommand, RefusesTheCMakeHelpersFolderItself) {
    AddFixture fixture;
    AddRequest request = add_request("core", MemberKind::static_library);
    request.path = "cmake";

    (void)expect_refused(fixture, request);
}

TEST(AddCommand, RefusesHiddenRootFolders) {
    for (const std::string_view folder : {".git", ".github"}) {
        AddFixture fixture;
        AddRequest request = add_request("core", MemberKind::static_library);
        request.path = fs::path(folder) / "core";

        (void)expect_refused(fixture, request);
    }
}

// A link inside the workspace that leads into build/ passes the text checks, so the write must
// refuse it.
TEST(AddCommand, RefusesAPathThroughALinkIntoBuild) {
    AddFixture fixture;
    fs::create_directories(fixture.root / "build" / "dev");
    std::error_code error;
    fs::create_directory_symlink(fixture.root / "build", fixture.root / "out", error);
    if (error) {
        GTEST_SKIP() << "this system does not let the test create symbolic links";
    }
    AddRequest request = add_request("core", MemberKind::static_library);
    request.path = fs::path("out") / "core";

    const std::string message = expect_refused(fixture, request);

    EXPECT_NE(message.find("is a link or not a folder"), std::string::npos) << message;
    EXPECT_FALSE(fs::exists(fixture.root / "build" / "core"));
}

TEST(AddCommand, RefusesARootCMakeListsThatIsALink) {
    AddFixture fixture;
    const fs::path cmake = fixture.root / "CMakeLists.txt";
    fs::rename(cmake, fixture.root / "real.txt");
    std::error_code error;
    fs::create_symlink(fixture.root / "real.txt", cmake, error);
    if (error) {
        fs::rename(fixture.root / "real.txt", cmake);
        GTEST_SKIP() << "this system does not let the test create symbolic links";
    }

    const std::string message =
        expect_refused(fixture, add_request("core", MemberKind::static_library));

    EXPECT_EQ(message, "CMakeLists.txt in the workspace root is a symbolic link; replace it with a "
                       "regular file");
    EXPECT_TRUE(fs::is_symlink(cmake));
}

TEST(AddCommand, RefusesARootCMakeListsLargerThanOneMebibyte) {
    AddFixture fixture;
    write_file(fixture.root / "CMakeLists.txt",
               read_file(fixture.root / "CMakeLists.txt") + std::string(1024 * 1024, '#'));

    const std::string message =
        expect_refused(fixture, add_request("core", MemberKind::static_library));

    EXPECT_EQ(message, "CMakeLists.txt in the workspace root is larger than 1 MiB; check that it "
                       "is the right file");
}

// Windows junctions need no special rights, unlike symbolic links, so the junction tests run on
// every Windows machine. Makes `link` (relative to `folder`) point at `target` with
// `mklink /J`; false where that is not possible.
bool make_junction(const fs::path& folder, const std::string& link, const std::string& target) {
    if (detect_host().os != HostOs::windows) {
        return false;
    }
    const SystemEnvironment env;
    const PathToolFinder tools(env, HostOs::windows);
    SystemProcessRunner runner(tools);
    const Command command{.program = "cmd",
                          .args = {"/d", "/c", "mklink", "/J", link, target},
                          .working_dir = folder,
                          .env = {}};
    try {
        return runner.capture(command).exit_code == 0 &&
               fs::symlink_status(folder / link).type() != fs::file_type::directory &&
               fs::exists(folder / link);
    } catch (const Error&) {
        return false;
    }
}

TEST(AddCommand, RefusesAPathThroughAJunctionIntoBuild) {
    AddFixture fixture;
    fs::create_directories(fixture.root / "build" / "dev");
    if (!make_junction(fixture.root, "out", "build")) {
        GTEST_SKIP() << "junctions exist only on Windows";
    }
    AddRequest request = add_request("core", MemberKind::static_library);
    request.path = fs::path("out") / "core";

    const std::string message = expect_refused(fixture, request);

    EXPECT_NE(message.find("is a link or not a folder"), std::string::npos) << message;
    EXPECT_FALSE(fs::exists(fixture.root / "build" / "core"));
}

TEST(AddCommand, RefusesAJunctionedLibsFolderThatLeadsOutsideTheWorkspace) {
    AddFixture fixture;
    const fs::path outside = fixture.harness.temp.path() / "outside";
    fs::create_directory(outside);
    if (!make_junction(fixture.root, "libs", utf8_from_path(outside))) {
        GTEST_SKIP() << "junctions exist only on Windows";
    }

    const std::string message =
        expect_refused(fixture, add_request("core", MemberKind::static_library));

    EXPECT_NE(message.find("leads outside the workspace through a link"), std::string::npos)
        << message;
    EXPECT_TRUE(fs::is_empty(outside));
}

// A read-only CMakeLists.txt makes the second root replacement fail on Windows after the member
// files and brace.toml are already written, so this checks a real rollback, not a refusal made
// before writing. POSIX renames over a read-only file, so there the add succeeds.
TEST(AddCommand, RollsBackEverythingWhenTheRootCMakeListsCannotBeReplaced) {
    if (detect_host().os != HostOs::windows) {
        GTEST_SKIP() << "only Windows refuses to replace a read-only file";
    }
    AddFixture fixture;
    const fs::path cmake = fixture.root / "CMakeLists.txt";
    fs::permissions(cmake,
                    fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write,
                    fs::perm_options::remove);

    const std::string message =
        expect_refused(fixture, add_request("core", MemberKind::static_library));

    fs::permissions(cmake, fs::perms::owner_write, fs::perm_options::add);
    EXPECT_NE(message.find("could not replace"), std::string::npos) << message;
    EXPECT_FALSE(fs::exists(fixture.root / "libs"));
}

} // namespace
} // namespace brace
