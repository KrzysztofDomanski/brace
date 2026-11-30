#include "bracelib/commands.hpp"
#include "bracelib/errors.hpp"
#include "bracelib/requests.hpp"
#include "bracelib/utf8.hpp"
#include "support/links.hpp"
#include "support/tree_snapshot.hpp"
#include "support/workspace_fixture.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <map>
#include <string>
#include <system_error>
#include <utility>

namespace brace {
namespace {

namespace fs = std::filesystem;

using Tree = std::map<std::string, std::string>;

int clean(WorkspaceFixture& fixture, const CleanRequest& request) {
    Context ctx = fixture.context();
    return run_clean(ctx, request);
}

CleanRequest clean_profile(std::string profile) {
    CleanRequest request;
    request.profile = std::move(profile);
    return request;
}

TEST(CleanCommand, RemovesTheBuildFolder) {
    WorkspaceFixture fixture;
    fixture.configured("dev");
    fixture.configured("asan");
    const Tree sources_before = snapshot_tree(fixture.root / "apps");

    const int code = clean(fixture, CleanRequest{});

    EXPECT_EQ(code, 0);
    EXPECT_FALSE(fs::exists(fixture.root / "build"));
    EXPECT_EQ(snapshot_tree(fixture.root / "apps"), sources_before);
    EXPECT_EQ(fixture.harness.console.err(), "     Removed build\n");
    EXPECT_TRUE(fixture.harness.runner.commands().empty());
}

TEST(CleanCommand, ProfileRemovesOnlyThatPresetsFolder) {
    WorkspaceFixture fixture;
    fixture.configured("dev");
    write_file(fixture.root / "build" / "asan" / "CMakeCache.txt", "asan cache");

    (void)clean(fixture, clean_profile("dev"));

    EXPECT_EQ(snapshot_tree(fixture.root / "build"),
              (Tree{{"asan", "<dir>"}, {"asan/CMakeCache.txt", "asan cache"}}));
    EXPECT_EQ(fixture.harness.console.err(), "     Removed build/dev\n");
}

TEST(CleanCommand, SaysNothingToCleanWhenTheFolderIsMissing) {
    WorkspaceFixture fixture;
    fixture.configured("asan");

    const int whole = clean(fixture, clean_profile("dev"));
    (void)clean(fixture, CleanRequest{});
    const int again = clean(fixture, CleanRequest{});

    EXPECT_EQ(whole, 0);
    EXPECT_EQ(again, 0);
    EXPECT_EQ(fixture.harness.console.out(), "nothing to clean\nnothing to clean\n");
}

TEST(CleanCommand, DryRunRemovesNothing) {
    WorkspaceFixture fixture;
    fixture.configured("dev");
    fixture.dry_run = true;

    (void)clean(fixture, CleanRequest{});

    EXPECT_TRUE(fs::exists(fixture.root / "build" / "dev" / "CMakeCache.txt"));
    EXPECT_EQ(fixture.harness.console.out(), "would remove build\n");
}

TEST(CleanCommand, InvalidProfileIsAUsageError) {
    WorkspaceFixture fixture;
    fixture.configured("dev");

    EXPECT_THROW((void)clean(fixture, clean_profile("../apps")), UsageError);
    EXPECT_TRUE(fs::exists(fixture.root / "apps" / "demo"));
}

TEST(CleanCommand, EmptyProfileIsAUsageErrorAndKeepsEveryPreset) {
    WorkspaceFixture fixture;
    fixture.configured("dev");
    fixture.configured("asan");
    const Tree build_before = snapshot_tree(fixture.root / "build");

    EXPECT_THROW((void)clean(fixture, clean_profile("")), UsageError);
    EXPECT_EQ(snapshot_tree(fixture.root / "build"), build_before);
}

TEST(CleanCommand, RefusesABuildFolderJunctionAndKeepsItsTarget) {
    WorkspaceFixture fixture;
    const fs::path outside = fixture.harness.temp.path() / "outside";
    write_file(outside / "keep.txt", "precious");
    if (!make_junction(fixture.root, "build", utf8_from_path(outside))) {
        GTEST_SKIP() << "junctions exist only on Windows";
    }

    EXPECT_THROW((void)clean(fixture, CleanRequest{}), Error);
    EXPECT_EQ(snapshot_tree(outside), (Tree{{"keep.txt", "precious"}}));
}

TEST(CleanCommand, RemovesAJunctionInsideWithoutFollowingIt) {
    WorkspaceFixture fixture;
    fixture.configured("dev");
    const fs::path outside = fixture.harness.temp.path() / "outside";
    write_file(outside / "keep.txt", "precious");
    if (!make_junction(fixture.root / "build" / "dev", "deps", utf8_from_path(outside))) {
        GTEST_SKIP() << "junctions exist only on Windows";
    }

    (void)clean(fixture, CleanRequest{});

    EXPECT_FALSE(fs::exists(fixture.root / "build"));
    EXPECT_EQ(snapshot_tree(outside), (Tree{{"keep.txt", "precious"}}));
}

TEST(CleanCommand, RefusesAPresetJunctionThatLeadsOutsideAndKeepsItsTarget) {
    WorkspaceFixture fixture;
    fixture.configured("dev");
    const fs::path outside = fixture.harness.temp.path() / "outside";
    write_file(outside / "keep.txt", "precious");
    if (!make_junction(fixture.root / "build", "escape", utf8_from_path(outside))) {
        GTEST_SKIP() << "junctions exist only on Windows";
    }

    EXPECT_THROW((void)clean(fixture, clean_profile("escape")), Error);
    EXPECT_EQ(snapshot_tree(outside), (Tree{{"keep.txt", "precious"}}));
    EXPECT_TRUE(fs::exists(fixture.root / "build" / "dev" / "CMakeCache.txt"));
}

TEST(CleanCommand, ProfileNamingAFileInTheBuildFolderRemovesOnlyThatFile) {
    WorkspaceFixture fixture;
    write_file(fixture.root / "build" / "dev" / "CMakeCache.txt", "dev cache");
    write_file(fixture.root / "build" / "notes", "stray");

    const int code = clean(fixture, clean_profile("notes"));

    EXPECT_EQ(code, 0);
    EXPECT_EQ(snapshot_tree(fixture.root / "build"),
              (Tree{{"dev", "<dir>"}, {"dev/CMakeCache.txt", "dev cache"}}));
}

TEST(CleanCommand, WorksFromAFolderInsideTheWorkspace) {
    WorkspaceFixture fixture;
    fixture.configured("dev");
    CleanRequest request;
    Context ctx = fixture.harness.context(fixture.root / "apps" / "demo");
    ctx.set_host(fixture.host);

    const int code = run_clean(ctx, request);

    EXPECT_EQ(code, 0);
    EXPECT_FALSE(fs::exists(fixture.root / "build"));
    EXPECT_TRUE(fs::exists(fixture.root / "apps" / "demo"));
}

// Removes a link through its `\\?\` path when the test ends, even after a failed assertion:
// TempDir's own cleanup would read `build/dev/...` as `build/dev`.
struct VerbatimLinkRemover {
    VerbatimLinkRemover(const VerbatimLinkRemover&) = delete;
    VerbatimLinkRemover(VerbatimLinkRemover&&) = delete;
    VerbatimLinkRemover& operator=(const VerbatimLinkRemover&) = delete;
    VerbatimLinkRemover& operator=(VerbatimLinkRemover&&) = delete;
    explicit VerbatimLinkRemover(fs::path link) : link_(std::move(link)) {}
    ~VerbatimLinkRemover() {
        std::error_code ignored;
        fs::remove(verbatim_path(link_), ignored);
    }

private:
    fs::path link_;
};

TEST(CleanCommand, RefusesAJunctionNamedOnlyDotsAndKeepsEverything) {
    WorkspaceFixture fixture;
    fixture.configured("dev");
    fixture.configured("asan");
    const fs::path outside = fixture.harness.temp.path() / "outside";
    write_file(outside / "keep.txt", "precious");
    const fs::path dev = fixture.root / "build" / "dev";
    if (!make_junction(dev, "escape", utf8_from_path(outside)) ||
        !rename_verbatim(dev / "escape", "...")) {
        GTEST_SKIP() << "junctions and names ending in a dot exist only on Windows";
    }
    const VerbatimLinkRemover remover(dev / "...");

    EXPECT_THROW((void)clean(fixture, CleanRequest{}), Error);
    EXPECT_THROW((void)clean(fixture, clean_profile("dev")), Error);

    EXPECT_EQ(snapshot_tree(outside), (Tree{{"keep.txt", "precious"}}));
    EXPECT_TRUE(fs::exists(fixture.root / "build" / "asan"));
    EXPECT_TRUE(fs::exists(dev / "CMakeCache.txt"));
}

} // namespace
} // namespace brace
