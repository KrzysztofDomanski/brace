#include "bracelib/errors.hpp"
#include "bracelib/file_tree.hpp"
#include "support/temp_dir.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace {

namespace fs = std::filesystem;

TEST(IsStrictlyInside, AcceptsAPathBelowTheFolder) {
    EXPECT_TRUE(brace::is_strictly_inside(fs::path("/w/build/dev"), fs::path("/w/build")));
    EXPECT_TRUE(brace::is_strictly_inside(fs::path("/w/build/a/b"), fs::path("/w/build")));
}

TEST(IsStrictlyInside, RefusesTheFolderItself) {
    EXPECT_FALSE(brace::is_strictly_inside(fs::path("/w/build"), fs::path("/w/build")));
}

TEST(IsStrictlyInside, RefusesPathsOutsideOrBesideTheFolder) {
    EXPECT_FALSE(brace::is_strictly_inside(fs::path("/w"), fs::path("/w/build")));
    EXPECT_FALSE(brace::is_strictly_inside(fs::path("/w/builds/x"), fs::path("/w/build")));
    EXPECT_FALSE(brace::is_strictly_inside(fs::path("/w/build/../src"), fs::path("/w/build")));
}

TEST(EndsInDotOrSpace, SpotsTheCharactersWindowsDrops) {
    EXPECT_TRUE(brace::ends_in_dot_or_space("name."));
    EXPECT_TRUE(brace::ends_in_dot_or_space("name "));
    EXPECT_FALSE(brace::ends_in_dot_or_space(".name"));
    EXPECT_FALSE(brace::ends_in_dot_or_space("name"));
}

TEST(IsNameWindowsRewrites, MatchesTheRulesOfTheHost) {
    for (const char* name : {"a.", "a ", "nul", "COM1"}) {
        EXPECT_EQ(brace::is_name_windows_rewrites(name), brace::names_rewritten_by_windows) << name;
    }
    EXPECT_FALSE(brace::is_name_windows_rewrites("main.cpp"));
}

TEST(TypeWithoutFollowing, ReportsFilesFoldersAndMissingPaths) {
    const brace::TempDir temp;
    fs::create_directory(temp.path() / "folder");
    std::ofstream(temp.path() / "file.txt") << "x";

    EXPECT_EQ(brace::type_without_following(temp.path() / "folder", temp.path()),
              fs::file_type::directory);
    EXPECT_EQ(brace::type_without_following(temp.path() / "file.txt", temp.path()),
              fs::file_type::regular);
    EXPECT_EQ(brace::type_without_following(temp.path() / "missing", temp.path()),
              fs::file_type::not_found);
}

TEST(TypeWithoutFollowing, ReportsALinkAsALink) {
    const brace::TempDir temp;
    fs::create_directory(temp.path() / "target");
    std::error_code error;
    fs::create_directory_symlink(temp.path() / "target", temp.path() / "link", error);
    if (error) {
        GTEST_SKIP() << "this system does not let the test create symbolic links";
    }

    EXPECT_EQ(brace::type_without_following(temp.path() / "link", temp.path()),
              fs::file_type::symlink);
}

TEST(EntriesOf, ListsEveryEntryOfTheFolder) {
    const brace::TempDir temp;
    fs::create_directory(temp.path() / "sub");
    std::ofstream(temp.path() / "a.txt") << "a";

    std::vector<fs::path> entries = brace::entries_of(temp.path(), temp.path());

    std::ranges::sort(entries);
    EXPECT_EQ(entries, (std::vector<fs::path>{temp.path() / "a.txt", temp.path() / "sub"}));
}

TEST(EntriesOf, NamesAFolderItCannotListRelativeToTheRoot) {
    const brace::TempDir temp;

    try {
        (void)brace::entries_of(temp.path() / "missing", temp.path());
        FAIL() << "listing a missing folder succeeded";
    } catch (const brace::Error& error) {
        EXPECT_TRUE(std::string(error.what()).starts_with("could not list missing: "))
            << error.what();
    }
}

} // namespace
