#include "bracelib/commands.hpp"
#include "bracelib/errors.hpp"
#include "bracelib/host.hpp"
#include "bracelib/process.hpp"
#include "bracelib/requests.hpp"
#include "bracelib/utf8.hpp"
#include "support/links.hpp"
#include "support/tree_snapshot.hpp"
#include "support/workspace_fixture.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace brace {
namespace {

namespace fs = std::filesystem;

using Lines = std::vector<std::string>;
using Variables = std::vector<std::pair<std::string, std::string>>;

// A workspace whose coverage folder CMake configured with the given compiler.
class CoverageFixture {
public:
    explicit CoverageFixture(const std::string& compiler_id = "GNU",
                             const std::string& compiler = "/usr/bin/g++") {
        fixture.configured("coverage", "CMAKE_CACHE_MAJOR_VERSION:INTERNAL=3\n"
                                       "CMAKE_CACHE_MINOR_VERSION:INTERNAL=28\n"
                                       "CMAKE_CACHE_PATCH_VERSION:INTERNAL=1\n");
        write_file(build / "CMakeFiles/3.28.1/CMakeCXXCompiler.cmake",
                   "set(CMAKE_CXX_COMPILER \"" + compiler +
                       "\")\n"
                       "set(CMAKE_CXX_COMPILER_ID \"" +
                       compiler_id + "\")\n");
    }

    void tool(const std::string& name) {
        fixture.harness.tools.add(name, fixture.harness.temp.path() / "fake-bin" / name);
    }

    int coverage() {
        Context ctx = fixture.context();
        return run_coverage(ctx, CoverageRequest{});
    }

    [[nodiscard]] Lines programs() const {
        Lines lines;
        for (const Command& command : fixture.harness.runner.commands()) {
            lines.push_back(utf8_from_path(fs::path(command.program).filename()));
        }
        return lines;
    }

    WorkspaceFixture fixture;
    fs::path build = fixture.root / "build" / "coverage";
};

TEST(CoverageCommand, OnWindowsSaysWhatItNeedsAndRunsNothing) {
    WorkspaceFixture fixture;
    fixture.host = HostInfo{.os = HostOs::windows, .arm64 = false};
    Context ctx = fixture.context();

    try {
        (void)run_coverage(ctx, CoverageRequest{});
        ADD_FAILURE() << "expected an error";
    } catch (const Error& error) {
        EXPECT_STREQ(error.what(), "the coverage preset needs GCC or Clang on Linux or macOS and "
                                   "is not available on Windows; run `brace coverage` on Linux, "
                                   "macOS or WSL");
    }
    EXPECT_TRUE(fixture.harness.runner.commands().empty());
}

TEST(CoverageCommand, BuildsRunsTheTestsWithAProfileFileThenRunsGcovr) {
    CoverageFixture test;
    test.tool("gcovr");

    const int code = test.coverage();

    EXPECT_EQ(code, 0);
    EXPECT_EQ(test.programs(), (Lines{"cmake", "ctest", "gcovr"}));
    const std::vector<Command>& commands = test.fixture.harness.runner.commands();
    EXPECT_EQ(display_command(commands.at(0)), "cmake --build --preset coverage");
    EXPECT_EQ(commands.at(1).args, (Lines{"--preset", "coverage"}));
    EXPECT_EQ(
        commands.at(1).env,
        (Variables{{"LLVM_PROFILE_FILE", utf8_from_path(test.build / "profiles" / "%m.profraw")}}));
    EXPECT_EQ(commands.at(2).args.back(), utf8_from_path(test.build));
}

TEST(CoverageCommand, CreatesTheReportFolderForGcovrAndNamesTheReport) {
    CoverageFixture test;
    test.tool("gcovr");

    (void)test.coverage();

    EXPECT_TRUE(fs::is_directory(test.build / "html"));
    EXPECT_NE(test.fixture.harness.console.err().find("Wrote build/coverage/html/index.html"),
              std::string::npos)
        << test.fixture.harness.console.err();
}

TEST(CoverageCommand, ClangBuildsUseLlvmProfdataAndLlvmCov) {
    CoverageFixture test("Clang", "/usr/bin/clang++");
    test.tool("llvm-profdata");
    test.tool("llvm-cov");
    test.tool("gcovr");

    const int code = test.coverage();

    EXPECT_EQ(code, 0);
    EXPECT_EQ(test.programs(), (Lines{"cmake", "ctest", "llvm-profdata", "llvm-cov", "llvm-cov"}));
    const std::vector<Command>& commands = test.fixture.harness.runner.commands();
    EXPECT_EQ(commands.at(3).args.front(), "report");
    EXPECT_EQ(commands.at(4).args.front(), "show");
}

TEST(CoverageCommand, WithoutAReportToolTheTestsStillRunAndBraceSaysWhatToInstall) {
    CoverageFixture test;

    const int code = test.coverage();

    EXPECT_EQ(code, 0);
    EXPECT_EQ(test.programs(), (Lines{"cmake", "ctest"}));
    EXPECT_NE(test.fixture.harness.console.err().find(
                  "warning: no coverage report: install gcovr (`pip install gcovr`), then run "
                  "`brace coverage` again"),
              std::string::npos)
        << test.fixture.harness.console.err();
}

TEST(CoverageCommand, FailingTestsStopBeforeTheReport) {
    CoverageFixture test;
    test.tool("gcovr");
    test.fixture.harness.runner.script_exit_code("ctest", 8);

    const int code = test.coverage();

    EXPECT_EQ(code, 8);
    EXPECT_EQ(test.programs(), (Lines{"cmake", "ctest"}));
}

TEST(CoverageCommand, AFailingReportToolReturnsItsExitCode) {
    CoverageFixture test("Clang", "/usr/bin/clang++");
    test.tool("llvm-profdata");
    test.tool("llvm-cov");
    test.fixture.harness.runner.script_exit_code(
        utf8_from_path(test.fixture.harness.temp.path() / "fake-bin" / "llvm-profdata"), 3);

    const int code = test.coverage();

    EXPECT_EQ(code, 3);
    EXPECT_EQ(test.programs(), (Lines{"cmake", "ctest", "llvm-profdata"}));
}

TEST(CoverageCommand, RemovesProfilesOfEarlierRuns) {
    CoverageFixture test;
    write_file(test.build / "profiles" / "123.profraw", "old");

    (void)test.coverage();

    EXPECT_FALSE(fs::exists(test.build / "profiles"));
}

TEST(CoverageCommand, RemovesGccCountersOfEarlierRunsAndKeepsTheNotes) {
    CoverageFixture test;
    const fs::path objects = test.build / "apps/demo/CMakeFiles/demo_core.dir/src";
    write_file(objects / "greet.cpp.gcda", "old counts");
    write_file(objects / "greet.cpp.gcno", "notes");

    (void)test.coverage();

    EXPECT_FALSE(fs::exists(objects / "greet.cpp.gcda"));
    EXPECT_TRUE(fs::exists(objects / "greet.cpp.gcno"));
}

TEST(CoverageCommand, RefusesAProfilesFolderReachedThroughALinkedBuildFolder) {
    CoverageFixture test;
    const fs::path outside = test.fixture.harness.temp.path() / "outside";
    write_file(outside / "coverage/profiles/keep.txt", "precious");
    fs::rename(test.fixture.root / "build", test.fixture.harness.temp.path() / "moved-build");
    if (!make_junction(test.fixture.root, "build", utf8_from_path(outside)) &&
        !make_directory_symlink(outside, test.fixture.root / "build")) {
        GTEST_SKIP() << "this system does not let the test create links";
    }
    test.fixture.configured("coverage");

    try {
        (void)test.coverage();
        ADD_FAILURE() << "expected an error";
    } catch (const Error& error) {
        EXPECT_TRUE(std::string_view(error.what()).starts_with("build is a link, a junction"))
            << error.what();
    }

    EXPECT_EQ(read_file(outside / "coverage/profiles/keep.txt"), "precious");
}

TEST(CoverageCommand, ADryRunKeepsEarlierProfiles) {
    CoverageFixture test;
    test.fixture.dry_run = true;
    write_file(test.build / "profiles" / "123.profraw", "old");

    (void)test.coverage();

    EXPECT_TRUE(fs::exists(test.build / "profiles" / "123.profraw"));
}

TEST(CoverageCommand, ADryRunOfAnUnconfiguredFolderSaysTheToolIsNotKnownYet) {
    WorkspaceFixture fixture;
    fixture.dry_run = true;
    Context ctx = fixture.context();

    const int code = run_coverage(ctx, CoverageRequest{});

    EXPECT_EQ(code, 0);
    EXPECT_EQ(fixture.shown_commands().back(), "ctest --preset coverage");
    EXPECT_EQ(fixture.harness.console.out(),
              "the report tool depends on the compiler, which is known only after "
              "build/coverage is configured\n");
    EXPECT_EQ(fixture.harness.console.err().find("warning"), std::string::npos);
}

TEST(CoverageCommand, AFailingGcovrReturnsItsExitCodeAndClaimsNoReport) {
    CoverageFixture test;
    test.tool("gcovr");
    test.fixture.harness.runner.script_exit_code(
        utf8_from_path(test.fixture.harness.temp.path() / "fake-bin" / "gcovr"), 2);

    const int code = test.coverage();

    EXPECT_EQ(code, 2);
    EXPECT_EQ(test.fixture.harness.console.err().find("Wrote"), std::string::npos);
}

TEST(CoverageCommand, ADryRunOfAConfiguredFolderShowsTheReportCommandsAndClaimsNoReport) {
    CoverageFixture test("Clang", "/usr/bin/clang++");
    test.tool("llvm-profdata");
    test.tool("llvm-cov");
    test.fixture.dry_run = true;

    const int code = test.coverage();

    EXPECT_EQ(code, 0);
    EXPECT_EQ(test.programs(), (Lines{"cmake", "ctest", "llvm-profdata", "llvm-cov", "llvm-cov"}));
    EXPECT_EQ(test.fixture.harness.console.err().find("Wrote"), std::string::npos);
}

TEST(CoverageCommand, AppleClangOnMacosUsesTheLlvmToolsNextToTheCompiler) {
    CoverageFixture test;
    const fs::path toolchain = test.fixture.harness.temp.path() / "xcode" / "bin";
    write_file(test.build / "CMakeFiles/3.28.1/CMakeCXXCompiler.cmake",
               "set(CMAKE_CXX_COMPILER \"" + generic_utf8_from_path(toolchain / "clang++") +
                   "\")\nset(CMAKE_CXX_COMPILER_ID \"AppleClang\")\n");
    test.fixture.host = HostInfo{.os = HostOs::macos, .arm64 = true};
    test.tool("llvm-profdata");
    test.tool("llvm-cov");
    const fs::path compiler = path_from_utf8(generic_utf8_from_path(toolchain / "clang++"));
    for (const char* name : {"llvm-profdata", "llvm-cov"}) {
        test.fixture.harness.tools.add(utf8_from_path(compiler.parent_path() / name),
                                       toolchain / name);
    }

    const int code = test.coverage();

    EXPECT_EQ(code, 0);
    const std::vector<Command>& commands = test.fixture.harness.runner.commands();
    ASSERT_EQ(commands.size(), 5U);
    EXPECT_EQ(path_from_utf8(commands.at(2).program), toolchain / "llvm-profdata");
    EXPECT_EQ(path_from_utf8(commands.at(3).program), toolchain / "llvm-cov");
}

TEST(CoverageCommand, AClangBuildWithoutLlvmToolsNamesThem) {
    CoverageFixture test("Clang", "/usr/bin/clang++");
    test.tool("gcovr");

    const int code = test.coverage();

    EXPECT_EQ(code, 0);
    EXPECT_EQ(test.programs(), (Lines{"cmake", "ctest"}));
    EXPECT_NE(test.fixture.harness.console.err().find(
                  "warning: no coverage report: install llvm-profdata and llvm-cov"),
              std::string::npos)
        << test.fixture.harness.console.err();
}

} // namespace
} // namespace brace
