#include "bracelib/commands.hpp"
#include "bracelib/errors.hpp"
#include "bracelib/host.hpp"
#include "bracelib/member.hpp"
#include "bracelib/requests.hpp"
#include "support/workspace_fixture.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <vector>

namespace brace {
namespace {

namespace fs = std::filesystem;

using Lines = std::vector<std::string>;

int build(WorkspaceFixture& fixture, const BuildRequest& request) {
    Context ctx = fixture.context();
    return run_build(ctx, request);
}

TEST(BuildCommand, ConfiguresTheDefaultPresetThenBuildsEverything) {
    WorkspaceFixture fixture;

    const int code = build(fixture, BuildRequest{});

    EXPECT_EQ(code, 0);
    EXPECT_EQ(fixture.shown_commands(),
              (Lines{"cmake --preset dev", "cmake --build --preset dev"}));
    for (const Command& command : fixture.harness.runner.commands()) {
        EXPECT_EQ(command.working_dir, fixture.root);
    }
    EXPECT_EQ(fixture.harness.console.err(),
              "> cmake --preset dev\n> cmake --build --preset dev\n");
}

TEST(BuildCommand, SkipsConfigureWhenTheCacheExists) {
    WorkspaceFixture fixture;
    fixture.configured("dev");

    (void)build(fixture, BuildRequest{});

    EXPECT_EQ(fixture.shown_commands(), (Lines{"cmake --build --preset dev"}));
}

TEST(BuildCommand, ReleaseAndDistSelectTheirPresets) {
    WorkspaceFixture release_fixture;
    WorkspaceFixture dist_fixture;
    BuildRequest release;
    release.profile.release = true;
    BuildRequest dist;
    dist.profile.dist = true;

    (void)build(release_fixture, release);
    (void)build(dist_fixture, dist);

    EXPECT_EQ(release_fixture.shown_commands(),
              (Lines{"cmake --preset release", "cmake --build --preset release"}));
    EXPECT_EQ(dist_fixture.shown_commands(),
              (Lines{"cmake --preset dist", "cmake --build --preset dist"}));
}

TEST(BuildCommand, ProfileSelectsAnyPreset) {
    WorkspaceFixture fixture;
    fixture.configured("ci");
    BuildRequest request;
    request.profile.profile = "ci";

    (void)build(fixture, request);

    EXPECT_EQ(fixture.shown_commands(), (Lines{"cmake --build --preset ci"}));
}

TEST(BuildCommand, MemberBuildsThatMembersTargets) {
    WorkspaceFixture fixture;
    fixture.add("core", MemberKind::static_library);
    fixture.configured("dev");
    BuildRequest request;
    request.member = "core";

    (void)build(fixture, request);

    EXPECT_EQ(fixture.shown_commands(),
              (Lines{"cmake --build --preset dev --target core core_tests core_example_basic"}));
}

TEST(BuildCommand, PassesTargetJobsAndVerbose) {
    WorkspaceFixture fixture;
    fixture.configured("dev");
    BuildRequest request;
    request.target = "demo_core";
    request.jobs = 4;
    request.verbose = true;

    (void)build(fixture, request);

    EXPECT_EQ(fixture.shown_commands(),
              (Lines{"cmake --build --preset dev --target demo_core -j 4 -v"}));
}

TEST(BuildCommand, PassesTheConfigurationToMultiConfigGenerators) {
    WorkspaceFixture fixture;
    fixture.configured("dev", "CMAKE_BUILD_TYPE:STRING=Debug\n"
                              "CMAKE_CONFIGURATION_TYPES:STRING=Debug;Release\n");

    (void)build(fixture, BuildRequest{});

    EXPECT_EQ(fixture.shown_commands(), (Lines{"cmake --build --preset dev --config Debug"}));
}

TEST(BuildCommand, ReturnsTheBuildExitCode) {
    WorkspaceFixture fixture;
    fixture.configured("dev");
    fixture.harness.runner.script_exit_code("cmake", 2);

    EXPECT_EQ(build(fixture, BuildRequest{}), 2);
}

TEST(BuildCommand, StopsWhenConfigureFails) {
    WorkspaceFixture fixture;
    fixture.harness.runner.script_exit_code("cmake", 1);

    const int code = build(fixture, BuildRequest{});

    EXPECT_EQ(code, 1);
    EXPECT_EQ(fixture.shown_commands(), (Lines{"cmake --preset dev"}));
}

TEST(BuildCommand, WorksFromAFolderInsideTheWorkspace) {
    WorkspaceFixture fixture;
    fixture.configured("dev");
    Context ctx = fixture.harness.context(fixture.root / "apps" / "demo" / "src");
    ctx.set_host(fixture.host);

    (void)run_build(ctx, BuildRequest{});

    ASSERT_EQ(fixture.harness.runner.commands().size(), 1U);
    EXPECT_EQ(fixture.harness.runner.commands().front().working_dir, fixture.root);
}

TEST(BuildCommand, UnknownMemberIsAUsageErrorBeforeAnythingRuns) {
    WorkspaceFixture fixture;
    BuildRequest request;
    request.member = "nope";

    EXPECT_THROW((void)build(fixture, request), UsageError);
    EXPECT_TRUE(fixture.harness.runner.commands().empty());
}

TEST(BuildCommand, PresetUnavailableOnTheHostIsAnErrorNamingTheReason) {
    WorkspaceFixture fixture;
    fixture.host = HostInfo{.os = HostOs::windows, .arm64 = false};
    BuildRequest request;
    request.profile.profile = "tsan";

    try {
        (void)build(fixture, request);
        ADD_FAILURE() << "expected an error";
    } catch (const Error& error) {
        EXPECT_STREQ(error.what(), "ThreadSanitizer is not available on Windows; use the `asan` "
                                   "preset (`brace test --sanitize address`) instead");
    }
    EXPECT_TRUE(fixture.harness.runner.commands().empty());
}

TEST(BuildCommand, OutsideAWorkspaceIsAnError) {
    CommandHarness harness;
    Context ctx = harness.context();

    EXPECT_THROW((void)run_build(ctx, BuildRequest{}), Error);
    EXPECT_TRUE(harness.runner.commands().empty());
}

TEST(BuildCommand, DryRunPrintsTheCommandsWithoutConfiguring) {
    WorkspaceFixture fixture;
    fixture.dry_run = true;

    (void)build(fixture, BuildRequest{});

    EXPECT_EQ(fixture.harness.console.err(),
              "> cmake --preset dev\n> cmake --build --preset dev\n");
    EXPECT_FALSE(fs::exists(fixture.root / "build"));
}

} // namespace
} // namespace brace
