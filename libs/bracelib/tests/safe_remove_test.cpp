#include "bracelib/errors.hpp"
#include "bracelib/file_writer.hpp"
#include "bracelib/host.hpp"
#include "bracelib/safe_remove.hpp"
#include "bracelib/utf8.hpp"
#include "bracelib/workspace.hpp"
#include "support/links.hpp"
#include "support/temp_dir.hpp"
#include "support/tree_snapshot.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace brace {
namespace {

namespace fs = std::filesystem;

using Tree = std::map<std::string, std::string>;

// A workspace root and, next to it, a folder outside the workspace holding a file that no clean
// may touch.
struct CleanFixture {
    CleanFixture() {
        fs::create_directories(root);
        write_file(outside / "keep.txt", "precious");
        workspace.root = root;
        workspace.name = "demo";
        workspace.default_profile = "dev";
    }

    [[nodiscard]] fs::path build() const { return root / "build"; }

    TempDir temp;
    fs::path root = temp.path() / "demo";
    fs::path outside = temp.path() / "outside";
    Workspace workspace;
    DiskFileWriter files;
};

std::string error_message(const Workspace& workspace, const std::optional<std::string>& preset) {
    try {
        (void)clean_target(workspace, preset);
    } catch (const Error& error) {
        return error.what();
    }
    return "accepted";
}

TEST(CleanTarget, IsTheBuildFolderWithoutPreset) {
    const CleanFixture fixture;
    fs::create_directories(fixture.build() / "dev");

    EXPECT_EQ(clean_target(fixture.workspace, std::nullopt), fixture.build());
}

TEST(CleanTarget, IsThePresetFolderWithPreset) {
    const CleanFixture fixture;
    fs::create_directories(fixture.build() / "dev");

    EXPECT_EQ(clean_target(fixture.workspace, "dev"), fixture.build() / "dev");
}

TEST(CleanTarget, AcceptsAMissingBuildFolder) {
    const CleanFixture fixture;

    EXPECT_EQ(clean_target(fixture.workspace, std::nullopt), fixture.build());
    EXPECT_EQ(clean_target(fixture.workspace, "asan"), fixture.build() / "asan");
}

TEST(CleanTarget, RejectsAPresetThatIsNotAPlainName) {
    const CleanFixture fixture;
    fs::create_directories(fixture.build());

    for (const char* bad : {"..", "../outside", "a/b", "a\\b", "", "C:"}) {
        EXPECT_THROW((void)clean_target(fixture.workspace, bad), UsageError) << bad;
    }
}

TEST(CleanTarget, RefusesABuildFolderThatIsAFile) {
    const CleanFixture fixture;
    write_file(fixture.build(), "not a folder");

    const std::string message = error_message(fixture.workspace, std::nullopt);

    EXPECT_EQ(message, "build is a link, a junction or a file, not a folder; `brace clean` only "
                       "deletes a real build folder, so remove it yourself if you mean to");
}

TEST(CleanTarget, RefusesABuildFolderThatIsAJunction) {
    const CleanFixture fixture;
    if (!make_junction(fixture.root, "build", utf8_from_path(fixture.outside))) {
        GTEST_SKIP() << "junctions exist only on Windows";
    }

    const std::string message = error_message(fixture.workspace, std::nullopt);

    EXPECT_EQ(message, "build is a link, a junction or a file, not a folder; `brace clean` only "
                       "deletes a real build folder, so remove it yourself if you mean to");
    EXPECT_NE(error_message(fixture.workspace, "dev"), "accepted");
}

TEST(CleanTarget, RefusesABuildFolderThatIsASymbolicLink) {
    const CleanFixture fixture;
    if (!make_directory_symlink(fixture.outside, fixture.build())) {
        GTEST_SKIP() << "this system does not let the test create symbolic links";
    }

    EXPECT_NE(error_message(fixture.workspace, std::nullopt), "accepted");
    EXPECT_NE(error_message(fixture.workspace, "dev"), "accepted");
}

TEST(CleanTarget, RefusesAPresetFolderThatResolvesOutsideTheBuildFolder) {
    const CleanFixture fixture;
    fs::create_directories(fixture.build());
    const bool linked = make_junction(fixture.build(), "dev", utf8_from_path(fixture.outside)) ||
                        make_directory_symlink(fixture.outside, fixture.build() / "dev");
    if (!linked) {
        GTEST_SKIP() << "this system does not let the test create links";
    }

    const std::string message = error_message(fixture.workspace, "dev");

    EXPECT_EQ(message, "build/dev points outside build; `brace clean` only deletes inside the "
                       "build folder, so remove the link yourself");
}

TEST(CleanTarget, AcceptsAPresetLinkThatStaysInsideTheBuildFolder) {
    const CleanFixture fixture;
    fs::create_directories(fixture.build() / "real");
    const bool linked = make_junction(fixture.build(), "dev", "real") ||
                        make_directory_symlink(fixture.build() / "real", fixture.build() / "dev");
    if (!linked) {
        GTEST_SKIP() << "this system does not let the test create links";
    }

    EXPECT_EQ(clean_target(fixture.workspace, "dev"), fixture.build() / "dev");
}

std::string real_build_folder_error(const Workspace& workspace, const fs::path& below) {
    try {
        (void)real_build_folder(workspace, "coverage", below);
    } catch (const Error& error) {
        return error.what();
    }
    return "accepted";
}

TEST(RealBuildFolder, IsTheFolderBelowThePresetFolder) {
    const CleanFixture fixture;
    fs::create_directories(fixture.build() / "coverage" / "profiles");

    EXPECT_EQ(real_build_folder(fixture.workspace, "coverage", "profiles"),
              fixture.build() / "coverage" / "profiles");
    EXPECT_EQ(real_build_folder(fixture.workspace, "coverage", {}), fixture.build() / "coverage");
}

TEST(RealBuildFolder, AcceptsFoldersThatDoNotExistYet) {
    const CleanFixture fixture;

    EXPECT_EQ(real_build_folder(fixture.workspace, "coverage", "html"),
              fixture.build() / "coverage" / "html");
}

TEST(RealBuildFolder, RefusesALinkedBuildFolder) {
    const CleanFixture fixture;
    fs::create_directories(fixture.outside / "coverage" / "profiles");
    if (!make_junction(fixture.root, "build", utf8_from_path(fixture.outside)) &&
        !make_directory_symlink(fixture.outside, fixture.build())) {
        GTEST_SKIP() << "this system does not let the test create links";
    }

    EXPECT_EQ(real_build_folder_error(fixture.workspace, "profiles"),
              "build is a link, a junction or a file, not a folder; brace writes and deletes only "
              "inside real build folders, so remove it and run the command again");
}

TEST(RealBuildFolder, RefusesALinkedPresetFolderEvenWhenItStaysInsideBuild) {
    const CleanFixture fixture;
    fs::create_directories(fixture.build() / "real");
    if (!make_junction(fixture.build(), "coverage", "real") &&
        !make_directory_symlink(fixture.build() / "real", fixture.build() / "coverage")) {
        GTEST_SKIP() << "this system does not let the test create links";
    }

    EXPECT_EQ(real_build_folder_error(fixture.workspace, "profiles"),
              "build/coverage is a link, a junction or a file, not a folder; brace writes and "
              "deletes only inside real build folders, so remove it and run the command again");
}

TEST(RealBuildFolder, RefusesAFolderBelowThatIsAFile) {
    const CleanFixture fixture;
    write_file(fixture.build() / "coverage" / "html", "not a folder");

    EXPECT_NE(real_build_folder_error(fixture.workspace, "html"), "accepted");
}

TEST(RemoveFilesWithExtension, RemovesOnlyThoseFilesAtAnyDepth) {
    CleanFixture fixture;
    const fs::path build = fixture.build() / "coverage";
    write_file(build / "CMakeFiles" / "core.dir" / "src" / "core.cpp.gcda", "counts");
    write_file(build / "CMakeFiles" / "core.dir" / "src" / "core.cpp.gcno", "notes");
    write_file(build / "top.gcda", "counts");

    remove_files_with_extension(fixture.files, fixture.workspace, build, ".gcda");

    EXPECT_EQ(snapshot_tree(build), (Tree{{"CMakeFiles", "<dir>"},
                                          {"CMakeFiles/core.dir", "<dir>"},
                                          {"CMakeFiles/core.dir/src", "<dir>"},
                                          {"CMakeFiles/core.dir/src/core.cpp.gcno", "notes"}}));
}

TEST(RemoveFilesWithExtension, DoesNotFollowALinkedFolder) {
    CleanFixture fixture;
    const fs::path build = fixture.build() / "coverage";
    fs::create_directories(build);
    write_file(fixture.outside / "other.gcda", "not ours");
    if (!make_junction(build, "linked", utf8_from_path(fixture.outside)) &&
        !make_directory_symlink(fixture.outside, build / "linked")) {
        GTEST_SKIP() << "this system does not let the test create links";
    }

    remove_files_with_extension(fixture.files, fixture.workspace, build, ".gcda");

    EXPECT_EQ(snapshot_tree(fixture.outside),
              (Tree{{"keep.txt", "precious"}, {"other.gcda", "not ours"}}));
}

TEST(RemoveFilesWithExtension, AMissingFolderIsNotAnError) {
    CleanFixture fixture;

    remove_files_with_extension(fixture.files, fixture.workspace, fixture.build() / "coverage",
                                ".gcda");

    EXPECT_FALSE(fs::exists(fixture.build()));
}

TEST(RemoveTree, RemovesNestedFilesAndFolders) {
    CleanFixture fixture;
    write_file(fixture.build() / "dev" / "CMakeCache.txt", "cache");
    write_file(fixture.build() / "dev" / "bin" / "server.exe", "binary");
    fs::create_directories(fixture.build() / "dev" / "empty");

    remove_tree(fixture.files, fixture.workspace, fixture.build());

    EXPECT_FALSE(fs::exists(fixture.build()));
    EXPECT_TRUE(fs::exists(fixture.root));
}

TEST(RemoveTree, LeavesSiblingFoldersAlone) {
    CleanFixture fixture;
    write_file(fixture.build() / "dev" / "CMakeCache.txt", "cache");
    write_file(fixture.build() / "asan" / "CMakeCache.txt", "asan cache");

    remove_tree(fixture.files, fixture.workspace, fixture.build() / "dev");

    EXPECT_EQ(snapshot_tree(fixture.build()),
              (Tree{{"asan", "<dir>"}, {"asan/CMakeCache.txt", "asan cache"}}));
}

TEST(RemoveTree, MissingFolderIsNotAnError) {
    CleanFixture fixture;

    EXPECT_NO_THROW(remove_tree(fixture.files, fixture.workspace, fixture.build()));
}

TEST(RemoveTree, RemovesAJunctionInsideWithoutTouchingItsTarget) {
    CleanFixture fixture;
    write_file(fixture.build() / "dev" / "CMakeCache.txt", "cache");
    if (!make_junction(fixture.build() / "dev", "escape", utf8_from_path(fixture.outside))) {
        GTEST_SKIP() << "junctions exist only on Windows";
    }

    remove_tree(fixture.files, fixture.workspace, fixture.build());

    EXPECT_FALSE(fs::exists(fixture.build()));
    EXPECT_EQ(snapshot_tree(fixture.outside), (Tree{{"keep.txt", "precious"}}));
}

TEST(RemoveTree, RemovesSymbolicLinksInsideWithoutTouchingTheirTargets) {
    CleanFixture fixture;
    fs::create_directories(fixture.build() / "dev");
    const bool linked =
        make_directory_symlink(fixture.outside, fixture.build() / "dev" / "folder-link") &&
        make_file_symlink(fixture.outside / "keep.txt", fixture.build() / "dev" / "file-link");
    if (!linked) {
        GTEST_SKIP() << "this system does not let the test create symbolic links";
    }

    remove_tree(fixture.files, fixture.workspace, fixture.build());

    EXPECT_FALSE(fs::exists(fixture.build()));
    EXPECT_EQ(snapshot_tree(fixture.outside), (Tree{{"keep.txt", "precious"}}));
}

TEST(RemoveTree, RemovesAPresetJunctionAsALink) {
    CleanFixture fixture;
    write_file(fixture.build() / "real" / "CMakeCache.txt", "cache");
    if (!make_junction(fixture.build(), "dev", "real")) {
        GTEST_SKIP() << "junctions exist only on Windows";
    }

    remove_tree(fixture.files, fixture.workspace, fixture.build() / "dev");

    EXPECT_EQ(snapshot_tree(fixture.build()),
              (Tree{{"real", "<dir>"}, {"real/CMakeCache.txt", "cache"}}));
}

TEST(RemoveTree, RemovesReadOnlyFiles) {
    CleanFixture fixture;
    const fs::path pack = fixture.build() / "dev" / "_deps" / "pack.idx";
    write_file(pack, "git objects are read-only");
    fs::permissions(pack, fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write,
                    fs::perm_options::remove);

    remove_tree(fixture.files, fixture.workspace, fixture.build());

    EXPECT_FALSE(fs::exists(fixture.build()));
}

// Removes the given entries through their `\\?\` paths when the test ends. TempDir's remove_all
// would read a name such as `...` as its parent folder, so it cannot clean these up itself.
class VerbatimCleanup final {
public:
    VerbatimCleanup() = default;
    VerbatimCleanup(const VerbatimCleanup&) = delete;
    VerbatimCleanup(VerbatimCleanup&&) = delete;
    VerbatimCleanup& operator=(const VerbatimCleanup&) = delete;
    VerbatimCleanup& operator=(VerbatimCleanup&&) = delete;
    ~VerbatimCleanup() {
        for (const fs::path& entry : entries_) {
            std::error_code ignored;
            fs::remove(verbatim_path(entry), ignored);
        }
    }

    void add(fs::path entry) { entries_.push_back(std::move(entry)); }

private:
    std::vector<fs::path> entries_;
};

std::string remove_error(CleanFixture& fixture, const fs::path& folder) {
    try {
        remove_tree(fixture.files, fixture.workspace, folder);
    } catch (const Error& error) {
        return error.what();
    }
    return "removed";
}

TEST(RemoveTree, RefusesAJunctionNamedOnlyDotsAndTouchesNothing) {
    CleanFixture fixture;
    write_file(fixture.build() / "dev" / "CMakeCache.txt", "cache");
    VerbatimCleanup cleanup;
    const fs::path dots = fixture.build() / "dev" / "...";
    if (!make_junction(fixture.build() / "dev", "escape", utf8_from_path(fixture.outside)) ||
        !rename_verbatim(fixture.build() / "dev" / "escape", "...")) {
        GTEST_SKIP() << "junctions and names ending in a dot exist only on Windows";
    }
    cleanup.add(dots);

    const std::string message = remove_error(fixture, fixture.build());

    EXPECT_EQ(message, "build/dev/... ends in a dot or a space, which Windows drops, so `brace "
                       "clean` deleted nothing; delete it yourself through its full path with the "
                       "`\\\\?\\` prefix, then run `brace clean` again");
    EXPECT_EQ(snapshot_tree(fixture.outside), (Tree{{"keep.txt", "precious"}}));
    EXPECT_TRUE(fs::exists(fixture.build() / "dev" / "CMakeCache.txt"));
    EXPECT_TRUE(fs::exists(verbatim_path(dots)));
}

TEST(RemoveTree, RefusesNamesEndingInADotOrASpaceBeforeDeletingAnything) {
    CleanFixture fixture;
    write_file(fixture.build() / "asan" / "CMakeCache.txt", "asan cache");
    write_file(fixture.build() / "dev" / "stale", "");
    write_file(fixture.build() / "dev" / "log", "");
    VerbatimCleanup cleanup;
    const bool renamed = rename_verbatim(fixture.build() / "dev" / "stale", "stale.") &&
                         rename_verbatim(fixture.build() / "dev" / "log", "log ");
    if (!renamed) {
        GTEST_SKIP() << "names ending in a dot or a space can be made only on Windows";
    }
    cleanup.add(fixture.build() / "dev" / "stale.");
    cleanup.add(fixture.build() / "dev" / "log ");

    EXPECT_NE(remove_error(fixture, fixture.build()), "removed");
    EXPECT_NE(remove_error(fixture, fixture.build() / "dev"), "removed");

    EXPECT_TRUE(fs::exists(fixture.build() / "asan" / "CMakeCache.txt"));
    EXPECT_TRUE(fs::exists(verbatim_path(fixture.build() / "dev" / "stale.")));
    EXPECT_TRUE(fs::exists(verbatim_path(fixture.build() / "dev" / "log ")));
}

// Renames `from` to the UTF-8 `name` through `\\?\` paths, which reach names Win32 would rewrite.
bool rename_verbatim_utf8(const fs::path& from, std::string_view name) {
    if (detect_host().os != HostOs::windows) {
        return false;
    }
    std::error_code error;
    fs::rename(verbatim_path(from), verbatim_path(from.parent_path()) / path_from_utf8(name),
               error);
    return !error;
}

TEST(RemoveTree, RefusesAnEntryNamedNulBeforeDeletingAnything) {
    CleanFixture fixture;
    write_file(fixture.build() / "dev" / "CMakeCache.txt", "cache");
    write_file(fixture.build() / "dev" / "entry", "");
    VerbatimCleanup cleanup;
    if (!rename_verbatim_utf8(fixture.build() / "dev" / "entry", "NUL")) {
        GTEST_SKIP() << "only Windows opens a name such as NUL as a device";
    }
    cleanup.add(fixture.build() / "dev" / "NUL");

    const std::string message = remove_error(fixture, fixture.build());

    EXPECT_EQ(message, "build/dev/NUL has a name Windows keeps for a device, so `brace clean` "
                       "deleted nothing; delete it yourself through its full path with the "
                       "`\\\\?\\` prefix, then run `brace clean` again");
    EXPECT_TRUE(fs::exists(fixture.build() / "dev" / "CMakeCache.txt"));
    EXPECT_TRUE(fs::exists(verbatim_path(fixture.build() / "dev" / "NUL")));
}

TEST(RemoveTree, RefusesEveryFormOfADeviceName) {
    for (const std::string_view name :
         {"nul.tar.gz", "Con", "prn.txt", "AUX", "com0", "COM9.log", "lpt1", "CONIN$", "conout$.x",
          "NUL .txt", "COM\xC2\xB9", "lpt\xC2\xB3.txt"}) {
        CleanFixture fixture;
        write_file(fixture.build() / "entry", "");
        VerbatimCleanup cleanup;
        if (!rename_verbatim_utf8(fixture.build() / "entry", name)) {
            GTEST_SKIP() << "only Windows opens device names as devices";
        }
        cleanup.add(fixture.build() / path_from_utf8(name));

        const std::string message = remove_error(fixture, fixture.build());

        EXPECT_TRUE(message.starts_with("build/" + std::string(name) +
                                        " has a name Windows keeps for a device"))
            << message;
    }
}

TEST(RemoveTree, RemovesNamesThatOnlyStartLikeADevice) {
    CleanFixture fixture;
    for (const char* name : {"console", "COM10", "lpt", "nully.txt", "auxiliary", "conin"}) {
        write_file(fixture.build() / "dev" / name, "");
    }

    remove_tree(fixture.files, fixture.workspace, fixture.build());

    EXPECT_FALSE(fs::exists(fixture.build()));
}

TEST(CleanTarget, RefusesADevicePresetOnWindows) {
    const CleanFixture fixture;
    fs::create_directories(fixture.build());
    if (detect_host().os != HostOs::windows) {
        GTEST_SKIP() << "only Windows opens a name such as NUL as a device";
    }

    EXPECT_THROW((void)clean_target(fixture.workspace, "nul"), UsageError);
    EXPECT_EQ(error_message(fixture.workspace, "COM1"),
              "`COM1` is a name Windows keeps for a device, so no preset can use it; check the "
              "--profile value");
}

TEST(RemoveTree, RemovesNamesEndingInADotWhereTheSystemKeepsThem) {
    if (detect_host().os == HostOs::windows) {
        GTEST_SKIP() << "Windows drops the trailing dot, so these names are refused there";
    }
    CleanFixture fixture;
    write_file(fixture.build() / "dev" / "..." / "keep-out", "");
    write_file(fixture.build() / "dev" / "log ", "");

    remove_tree(fixture.files, fixture.workspace, fixture.build());

    EXPECT_FALSE(fs::exists(fixture.build()));
}

TEST(RemoveTree, RefusesAJunctionWhoseNameEndsInASpaceAndTouchesNothing) {
    CleanFixture fixture;
    write_file(fixture.build() / "asan" / "CMakeCache.txt", "asan cache");
    write_file(fixture.build() / "release" / "CMakeCache.txt", "cache");
    VerbatimCleanup cleanup;
    const fs::path spaced = fixture.build() / "release" / "x ";
    if (!make_junction(fixture.build() / "release", "x", utf8_from_path(fixture.outside)) ||
        !rename_verbatim(fixture.build() / "release" / "x", "x ")) {
        GTEST_SKIP() << "junctions and names ending in a space exist only on Windows";
    }
    cleanup.add(spaced);

    EXPECT_NE(remove_error(fixture, fixture.build()), "removed");
    EXPECT_NE(remove_error(fixture, fixture.build() / "release"), "removed");

    EXPECT_EQ(snapshot_tree(fixture.outside), (Tree{{"keep.txt", "precious"}}));
    EXPECT_TRUE(fs::exists(fixture.build() / "asan" / "CMakeCache.txt"));
    EXPECT_TRUE(fs::exists(fixture.build() / "release" / "CMakeCache.txt"));
    EXPECT_TRUE(fs::exists(verbatim_path(spaced)));
}

TEST(RemoveTree, RefusesADeepFolderEndingInADotBeforeDeletingItsSiblings) {
    CleanFixture fixture;
    write_file(fixture.build() / "dev" / "a" / "first", "1");
    write_file(fixture.build() / "dev" / "z" / "deep" / "entry" / "inner", "2");
    VerbatimCleanup cleanup;
    if (!rename_verbatim(fixture.build() / "dev" / "z" / "deep" / "entry", "entry.")) {
        GTEST_SKIP() << "names ending in a dot can be made only on Windows";
    }
    const fs::path dotted = fixture.build() / "dev" / "z" / "deep" / "entry.";
    cleanup.add(dotted / "inner");
    cleanup.add(dotted);

    const std::string message = remove_error(fixture, fixture.build());

    EXPECT_TRUE(message.starts_with("build/dev/z/deep/entry. ends in a dot or a space")) << message;
    EXPECT_TRUE(fs::exists(fixture.build() / "dev" / "a" / "first"));
    EXPECT_TRUE(fs::exists(verbatim_path(dotted / "inner")));
}

} // namespace
} // namespace brace
