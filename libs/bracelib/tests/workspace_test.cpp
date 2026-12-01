#include "bracelib/errors.hpp"
#include "bracelib/member.hpp"
#include "bracelib/utf8.hpp"
#include "bracelib/workspace.hpp"
#include "support/temp_dir.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace {

namespace fs = std::filesystem;

constexpr std::string_view root_manifest = R"([workspace]
name = "demo"
version = "1.2.3"
std = 23
members = ["libs/core", "apps/demo"]

[profile]
default = "release"
)";

void write_file(const fs::path& path, std::string_view content) {
    fs::create_directories(path.parent_path());
    std::ofstream stream(path, std::ios::binary);
    stream << content;
}

void write_member(const fs::path& root, std::string_view relative, std::string_view name,
                  std::string_view kind) {
    write_file(root / relative / "brace.toml", "[package]\nname = \"" + std::string(name) +
                                                   "\"\nkind = \"" + std::string(kind) + "\"\n");
}

// A workspace `demo` with a static library libs/core and an app apps/demo.
void write_demo_workspace(const fs::path& root) {
    write_file(root / "brace.toml", root_manifest);
    write_member(root, "libs/core", "core", "static");
    write_member(root, "apps/demo", "demo", "app");
}

// The message of the error loading `root` throws, or a note that it loaded.
template <typename ErrorType>
std::string load_error(const fs::path& root) {
    try {
        (void)brace::load_workspace(root);
    } catch (const ErrorType& error) {
        return error.what();
    }
    return "loaded without an error";
}

std::string manifest_error(const fs::path& root) {
    return load_error<brace::ManifestError>(root);
}

std::string workspace_with_members(std::string_view members) {
    return "[workspace]\nname = \"demo\"\nmembers = " + std::string(members) + "\n";
}

TEST(FindWorkspaceRoot, FindsTheRootFromANestedMemberFolder) {
    const brace::TempDir temp;
    write_demo_workspace(temp.path());
    fs::create_directories(temp.path() / "libs/core/src/detail");

    const auto root = brace::find_workspace_root(temp.path() / "libs/core/src/detail");

    ASSERT_TRUE(root.has_value());
    EXPECT_TRUE(fs::equivalent(*root, temp.path()));
}

TEST(FindWorkspaceRoot, FindsTheRootFromTheRootItself) {
    const brace::TempDir temp;
    write_demo_workspace(temp.path());

    const auto root = brace::find_workspace_root(temp.path());

    ASSERT_TRUE(root.has_value());
    EXPECT_TRUE(fs::equivalent(*root, temp.path()));
}

TEST(FindWorkspaceRoot, AcceptsAStartPathWithDotsAndATrailingSeparator) {
    const brace::TempDir temp;
    write_demo_workspace(temp.path());

    const auto root = brace::find_workspace_root(temp.path() / "libs/core/../core/./");

    ASSERT_TRUE(root.has_value());
    EXPECT_TRUE(fs::equivalent(*root, temp.path()));
}

TEST(FindWorkspaceRoot, DoesNotTakeAMemberManifestForARoot) {
    const brace::TempDir temp;
    write_member(temp.path(), "core", "core", "static");

    EXPECT_EQ(brace::find_workspace_root(temp.path() / "core"), std::nullopt);
}

TEST(FindWorkspaceRoot, PassesOverAMemberManifestToTheWorkspaceAbove) {
    const brace::TempDir temp;
    write_demo_workspace(temp.path());

    const auto root = brace::find_workspace_root(temp.path() / "libs/core");

    ASSERT_TRUE(root.has_value());
    EXPECT_TRUE(fs::equivalent(*root, temp.path()));
}

TEST(FindWorkspaceRoot, IgnoresAFolderNamedBraceToml) {
    const brace::TempDir temp;
    fs::create_directories(temp.path() / "inner/brace.toml");

    EXPECT_EQ(brace::find_workspace_root(temp.path() / "inner"), std::nullopt);
}

TEST(FindWorkspaceRoot, StopsAtAManifestThatDoesNotParse) {
    const brace::TempDir temp;
    write_demo_workspace(temp.path());
    write_file(temp.path() / "libs/core/brace.toml", "[package\n");

    EXPECT_THROW((void)brace::find_workspace_root(temp.path() / "libs/core"), brace::ManifestError);
}

TEST(FindDeclaredWorkspaceRoot, PassesOverAManifestThatDoesNotParse) {
    const brace::TempDir temp;
    write_file(temp.path() / "brace.toml", "this is = = not toml\n");

    EXPECT_EQ(brace::find_declared_workspace_root(temp.path() / "inner"), std::nullopt);
}

TEST(FindDeclaredWorkspaceRoot, FindsABrokenManifestWithAWorkspaceTable) {
    const brace::TempDir temp;
    write_file(temp.path() / "brace.toml", "[workspace]\nname = \"unterminated\n");

    const auto root = brace::find_declared_workspace_root(temp.path() / "inner");

    ASSERT_TRUE(root.has_value());
    EXPECT_TRUE(fs::equivalent(*root, temp.path()));
}

TEST(FindDeclaredWorkspaceRoot, PassesOverAMemberManifestToTheWorkspaceAbove) {
    const brace::TempDir temp;
    write_demo_workspace(temp.path());

    const auto root = brace::find_declared_workspace_root(temp.path() / "libs/core/src");

    ASSERT_TRUE(root.has_value());
    EXPECT_TRUE(fs::equivalent(*root, temp.path()));
}

TEST(RequireWorkspace, SaysWhenItIsNotInsideAWorkspace) {
    const brace::TempDir temp;

    try {
        (void)brace::require_workspace(temp.path());
        FAIL() << "found a workspace in an empty folder";
    } catch (const brace::Error& error) {
        EXPECT_STREQ(error.what(),
                     "not inside a brace workspace (no brace.toml with [workspace] in this "
                     "folder or above it); run `brace new <name>` or `brace init` first");
    }
}

TEST(RequireWorkspace, LoadsTheWorkspaceAboveTheFolder) {
    const brace::TempDir temp;
    write_demo_workspace(temp.path());

    const brace::Workspace workspace = brace::require_workspace(temp.path() / "apps/demo");

    EXPECT_EQ(workspace.name, "demo");
    EXPECT_TRUE(fs::equivalent(workspace.root, temp.path()));
}

TEST(LoadWorkspace, ReadsTheRootAndEveryMemberManifest) {
    const brace::TempDir temp;
    write_demo_workspace(temp.path());

    const brace::Workspace workspace = brace::load_workspace(temp.path());

    EXPECT_EQ(workspace.name, "demo");
    EXPECT_EQ(workspace.version, "1.2.3");
    EXPECT_EQ(workspace.cxx_std, 23);
    EXPECT_EQ(workspace.default_profile, "release");
    ASSERT_EQ(workspace.members.size(), 2U);
    EXPECT_EQ(workspace.members[0].name, "core");
    EXPECT_EQ(workspace.members[0].kind, brace::MemberKind::static_library);
    EXPECT_EQ(workspace.members[0].path.generic_string(), "libs/core");
    EXPECT_EQ(workspace.members[1].name, "demo");
    EXPECT_EQ(workspace.members[1].kind, brace::MemberKind::app);
    EXPECT_EQ(workspace.members[1].path.generic_string(), "apps/demo");
}

TEST(LoadWorkspace, MakesTheRootAbsolute) {
    const brace::TempDir temp;
    write_demo_workspace(temp.path());

    const brace::Workspace workspace = brace::load_workspace(temp.path() / "apps/..");

    EXPECT_TRUE(workspace.root.is_absolute());
    EXPECT_EQ(workspace.root, fs::absolute(temp.path()).lexically_normal());
}

TEST(LoadWorkspace, DefaultsTheStandardVersionAndProfile) {
    const brace::TempDir temp;
    write_file(temp.path() / "brace.toml", workspace_with_members("[]"));

    const brace::Workspace workspace = brace::load_workspace(temp.path());

    EXPECT_EQ(workspace.cxx_std, 20);
    EXPECT_EQ(workspace.version, "0.1.0");
    EXPECT_EQ(workspace.default_profile, "dev");
    EXPECT_TRUE(workspace.members.empty());
}

TEST(LoadWorkspace, NamesTheMissingMemberManifest) {
    const brace::TempDir temp;
    write_file(temp.path() / "brace.toml", root_manifest);
    write_member(temp.path(), "apps/demo", "demo", "app");

    EXPECT_EQ(manifest_error(temp.path()),
              "brace.toml:5: libs/core/brace.toml not found; create it, or remove `libs/core` "
              "from members");
}

TEST(LoadWorkspace, ReportsAMalformedMemberManifestByItsPath) {
    const brace::TempDir temp;
    write_demo_workspace(temp.path());
    write_file(temp.path() / "libs/core/brace.toml", "[package]\nname = \"core\nkind = \"x\"\n");

    EXPECT_EQ(manifest_error(temp.path()),
              "libs/core/brace.toml:2: unterminated string; close it with `\"` on the same line");
}

TEST(LoadWorkspace, ReportsAnUnknownMemberKindAtItsLine) {
    const brace::TempDir temp;
    write_demo_workspace(temp.path());
    write_member(temp.path(), "libs/core", "core", "lib");

    EXPECT_EQ(manifest_error(temp.path()),
              "libs/core/brace.toml:3: unknown kind `lib`; use \"app\", \"static\" or \"shared\"");
}

TEST(LoadWorkspace, RequiresTheMemberName) {
    const brace::TempDir temp;
    write_demo_workspace(temp.path());
    write_file(temp.path() / "libs/core/brace.toml", "[package]\nkind = \"static\"\n");

    EXPECT_EQ(manifest_error(temp.path()), "libs/core/brace.toml: missing `name` in [package]");
}

TEST(LoadWorkspace, ReportsAnInvalidMemberNameAtItsLine) {
    const brace::TempDir temp;
    write_demo_workspace(temp.path());
    write_member(temp.path(), "libs/core", "class", "static");

    EXPECT_EQ(manifest_error(temp.path()),
              "libs/core/brace.toml:2: member name `class` is reserved in C++; choose another "
              "name");
}

TEST(LoadWorkspace, ReportsAnInvalidWorkspaceNameAtItsLine) {
    const brace::TempDir temp;
    write_file(temp.path() / "brace.toml", "[workspace]\nname = \"1demo\"\nmembers = []\n");

    EXPECT_EQ(manifest_error(temp.path()),
              "brace.toml:2: workspace name `1demo` is not valid; start with a letter and use "
              "only letters, digits, `_` and `-`");
}

TEST(LoadWorkspace, RequiresTheWorkspaceTable) {
    const brace::TempDir temp;
    write_file(temp.path() / "brace.toml", "[package]\nname = \"demo\"\n");

    EXPECT_EQ(manifest_error(temp.path()),
              "brace.toml: missing the [workspace] table; add it with `name` and `members`");
}

TEST(LoadWorkspace, RequiresTheMembersArray) {
    const brace::TempDir temp;
    write_file(temp.path() / "brace.toml", "[workspace]\nname = \"demo\"\n");

    EXPECT_EQ(manifest_error(temp.path()), "brace.toml: missing `members` in [workspace]");
}

TEST(LoadWorkspace, RejectsAnUnsupportedStandard) {
    const brace::TempDir temp;
    write_file(temp.path() / "brace.toml",
               "[workspace]\nname = \"demo\"\nstd = 14\nmembers = []\n");

    EXPECT_EQ(manifest_error(temp.path()), "brace.toml:3: `std` must be 17, 20 or 23");
}

TEST(LoadWorkspace, RejectsAProfileThatIsNotAPresetName) {
    const brace::TempDir temp;
    write_file(temp.path() / "brace.toml",
               workspace_with_members("[]") + "[profile]\ndefault = \"../../x\"\n");

    EXPECT_EQ(manifest_error(temp.path()),
              "brace.toml:5: `default` in [profile] must be a preset name made of letters, "
              "digits, `_` and `-`, such as \"dev\"");
}

TEST(LoadWorkspace, RejectsAPathListedTwice) {
    const brace::TempDir temp;
    write_file(temp.path() / "brace.toml", workspace_with_members(R"(["libs/core", "libs/core"])"));
    write_member(temp.path(), "libs/core", "core", "static");

    EXPECT_EQ(manifest_error(temp.path()),
              "brace.toml:3: `libs/core` is listed twice in members; remove one entry");
}

TEST(LoadWorkspace, RejectsTwoMembersWithTheSameNameIgnoringCase) {
    const brace::TempDir temp;
    write_file(temp.path() / "brace.toml", workspace_with_members(R"(["libs/core", "apps/core"])"));
    write_member(temp.path(), "libs/core", "core", "static");
    write_member(temp.path(), "apps/core", "Core", "app");

    EXPECT_EQ(manifest_error(temp.path()),
              "apps/core/brace.toml: members libs/core and apps/core are both named `Core`; "
              "rename one of them");
}

struct UnsafePathCase {
    std::string_view name;
    std::string_view entry; // as written in brace.toml, a literal string
};

void PrintTo(const UnsafePathCase& unsafe, std::ostream* out) {
    *out << unsafe.name;
}

class UnsafeMemberPath : public testing::TestWithParam<UnsafePathCase> {};

TEST_P(UnsafeMemberPath, IsRejectedBeforeAnyFileIsRead) {
    const brace::TempDir temp;
    write_file(temp.path() / "brace.toml",
               workspace_with_members("['" + std::string(GetParam().entry) + "']"));

    EXPECT_EQ(manifest_error(temp.path()),
              "brace.toml:3: member path `" + std::string(GetParam().entry) +
                  "` must be a relative path such as `libs/core`: folder names joined by "
                  "single `/`, with no `.`, `..`, `\\` or `:`, no name starting with `-` or "
                  "`@`, and no name ending in `.` or a space");
}

INSTANTIATE_TEST_SUITE_P(LoadWorkspace, UnsafeMemberPath,
                         testing::Values(UnsafePathCase{"parent", "../outside"},
                                         UnsafePathCase{"parent_inside", "libs/../../outside"},
                                         UnsafePathCase{"dot", "./libs/core"},
                                         UnsafePathCase{"root", "."}, UnsafePathCase{"empty", ""},
                                         UnsafePathCase{"absolute", "/etc"},
                                         UnsafePathCase{"drive", "C:/Windows"},
                                         UnsafePathCase{"backslash", R"(libs\\core)"},
                                         UnsafePathCase{"trailing_slash", "libs/core/"},
                                         UnsafePathCase{"double_slash", "libs//core"},
                                         UnsafePathCase{"trailing_dot", "libs/core."},
                                         UnsafePathCase{"trailing_space", "libs /core"},
                                         UnsafePathCase{"option", "--files=n"},
                                         UnsafePathCase{"inner_option", "libs/-core"},
                                         UnsafePathCase{"response_file", "@libs/core"}),
                         [](const testing::TestParamInfo<UnsafePathCase>& param_info) {
                             return std::string(param_info.param.name);
                         });

TEST(LoadWorkspace, RejectsAMemberPathThatLeadsOutThroughALink) {
    const brace::TempDir temp;
    const brace::TempDir outside;
    write_member(outside.path(), "core", "core", "static");
    write_file(temp.path() / "brace.toml", workspace_with_members(R"(["libs/core"])"));
    fs::create_directories(temp.path() / "libs");
    std::error_code error;
    fs::create_directory_symlink(outside.path() / "core", temp.path() / "libs/core", error);
    if (error) {
        GTEST_SKIP() << "cannot create a directory symlink here: " << error.message();
    }

    EXPECT_EQ(manifest_error(temp.path()),
              "brace.toml:3: member path `libs/core` leads outside the workspace through a "
              "link; move the member inside the workspace");
}

TEST(FindWorkspaceRoot, FindsTheInnermostWorkspace) {
    const brace::TempDir temp;
    write_demo_workspace(temp.path());
    write_file(temp.path() / "nested/brace.toml", workspace_with_members("[]"));
    fs::create_directories(temp.path() / "nested/src");

    const auto root = brace::find_workspace_root(temp.path() / "nested/src");

    ASSERT_TRUE(root.has_value());
    EXPECT_TRUE(fs::equivalent(*root, temp.path() / "nested"));
}

TEST(FindWorkspaceRoot, WalksUpFromAFolderThatDoesNotExistYet) {
    const brace::TempDir temp;
    write_demo_workspace(temp.path());

    const auto root = brace::find_workspace_root(temp.path() / "apps/not/created");

    ASSERT_TRUE(root.has_value());
    EXPECT_TRUE(fs::equivalent(*root, temp.path()));
}

TEST(FindWorkspaceRoot, AcceptsAnEmptyWorkspaceTable) {
    const brace::TempDir temp;
    write_file(temp.path() / "brace.toml", "[workspace]\n");

    const auto root = brace::find_workspace_root(temp.path());

    ASSERT_TRUE(root.has_value());
    EXPECT_TRUE(fs::equivalent(*root, temp.path()));
}

TEST(FindWorkspaceRoot, NamesTheBrokenManifestThatStoppedTheWalk) {
    const brace::TempDir temp;
    write_demo_workspace(temp.path());
    write_file(temp.path() / "libs/core/brace.toml", "[package]\nname = \"core\n");

    try {
        (void)brace::find_workspace_root(temp.path() / "libs/core");
        FAIL() << "broken manifest passed over";
    } catch (const brace::ManifestError& error) {
        const std::string message = error.what();
        EXPECT_NE(message.find("libs/core/brace.toml:2: unterminated string"), std::string::npos)
            << message;
    }
}

TEST(RequireWorkspace, ReportsABrokenRootManifestRatherThanNoWorkspace) {
    const brace::TempDir temp;
    write_file(temp.path() / "brace.toml", "[workspace]\nname = \"demo\"\nstd = \n");

    EXPECT_THROW((void)brace::require_workspace(temp.path()), brace::ManifestError);
}

TEST(RequireWorkspace, SaysWhenOnlyAMemberManifestIsAbove) {
    const brace::TempDir temp;
    write_member(temp.path(), "core", "core", "static");
    fs::create_directories(temp.path() / "core/src");

    try {
        (void)brace::require_workspace(temp.path() / "core/src");
        FAIL() << "a member manifest was taken for a workspace";
    } catch (const brace::ManifestError& error) {
        FAIL() << "unexpected manifest error: " << error.what();
    } catch (const brace::Error& error) {
        EXPECT_STREQ(error.what(),
                     "not inside a brace workspace (no brace.toml with [workspace] in this "
                     "folder or above it); run `brace new <name>` or `brace init` first");
    }
}

TEST(LoadWorkspace, NamesTheMissingManifestOfAMemberFolderThatExists) {
    const brace::TempDir temp;
    write_file(temp.path() / "brace.toml", workspace_with_members(R"(["libs/core"])"));
    fs::create_directories(temp.path() / "libs/core/src");

    EXPECT_EQ(manifest_error(temp.path()),
              "brace.toml:3: libs/core/brace.toml not found; create it, or remove `libs/core` "
              "from members");
}

TEST(LoadWorkspace, TakesAFolderNamedBraceTomlAsAMissingManifest) {
    const brace::TempDir temp;
    write_file(temp.path() / "brace.toml", workspace_with_members(R"(["libs/core"])"));
    fs::create_directories(temp.path() / "libs/core/brace.toml");

    EXPECT_EQ(manifest_error(temp.path()),
              "brace.toml:3: libs/core/brace.toml not found; create it, or remove `libs/core` "
              "from members");
}

TEST(LoadWorkspace, IgnoresUnknownKeysAndTablesInRootAndMemberManifests) {
    const brace::TempDir temp;
    write_file(temp.path() / "brace.toml", R"(title = "top"
[workspace]
name = "demo"
license = "MIT"
members = ["libs/core"]
extra = { a = 1 }

[workspace.metadata]
ratio = 0.5

[[bin]]
name = "x"
)");
    write_file(
        temp.path() / "libs/core/brace.toml",
        "[package]\nname = \"core\"\nkind = \"shared\"\nauthors = [\"me\"]\n[deps]\nx = 1\n");

    const brace::Workspace workspace = brace::load_workspace(temp.path());

    EXPECT_EQ(workspace.name, "demo");
    ASSERT_EQ(workspace.members.size(), 1U);
    EXPECT_EQ(workspace.members[0].kind, brace::MemberKind::shared_library);
}

TEST(LoadWorkspace, ReadsCrlfManifestsWithAByteOrderMark) {
    const brace::TempDir temp;
    write_file(
        temp.path() / "brace.toml",
        "\xEF\xBB\xBF[workspace]\r\nname = \"demo\"\r\nmembers = [\r\n  \"apps/demo\",\r\n]\r\n");
    write_file(temp.path() / "apps/demo/brace.toml",
               "\xEF\xBB\xBF[package]\r\nname = \"demo\"\r\nkind = \"app\"\r\n");

    const brace::Workspace workspace = brace::load_workspace(temp.path());

    ASSERT_EQ(workspace.members.size(), 1U);
    EXPECT_EQ(workspace.members[0].name, "demo");
}

TEST(LoadWorkspace, RequiresTheMemberKind) {
    const brace::TempDir temp;
    write_demo_workspace(temp.path());
    write_file(temp.path() / "libs/core/brace.toml", "[package]\nname = \"core\"\n");

    EXPECT_EQ(manifest_error(temp.path()), "libs/core/brace.toml: missing `kind` in [package]");
}

TEST(LoadWorkspace, RequiresTheWorkspaceName) {
    const brace::TempDir temp;
    write_file(temp.path() / "brace.toml", "[workspace]\nmembers = []\n");

    EXPECT_EQ(manifest_error(temp.path()), "brace.toml: missing `name` in [workspace]");
}

TEST(LoadWorkspace, ReportsAVersionThatIsNotAString) {
    const brace::TempDir temp;
    write_file(temp.path() / "brace.toml",
               "[workspace]\nname = \"demo\"\nversion = 1\nmembers = []\n");

    EXPECT_EQ(manifest_error(temp.path()), "brace.toml:3: `version` must be a string");
}

TEST(LoadWorkspace, ReportsAStandardThatIsNotAnInteger) {
    const brace::TempDir temp;
    write_file(temp.path() / "brace.toml",
               "[workspace]\nname = \"demo\"\nstd = \"20\"\nmembers = []\n");

    EXPECT_EQ(manifest_error(temp.path()), "brace.toml:3: `std` must be an integer");
}

TEST(LoadWorkspace, AcceptsEachSupportedStandard) {
    for (const int standard : {17, 20, 23}) {
        const brace::TempDir temp;
        write_file(temp.path() / "brace.toml", "[workspace]\nname = \"demo\"\nstd = " +
                                                   std::to_string(standard) + "\nmembers = []\n");

        EXPECT_EQ(brace::load_workspace(temp.path()).cxx_std, standard);
    }
}

TEST(LoadWorkspace, ReportsMembersThatAreNotAnArrayOfStrings) {
    const brace::TempDir temp;
    write_file(temp.path() / "brace.toml", workspace_with_members("\"apps/demo\""));

    EXPECT_EQ(manifest_error(temp.path()), "brace.toml:3: `members` must be an array of strings");
}

TEST(LoadWorkspace, ReportsTheMemberListLineOfAMultiLineArray) {
    const brace::TempDir temp;
    write_file(temp.path() / "brace.toml",
               "[workspace]\nname = \"demo\"\n\nmembers = [\n  \"libs/core\",\n]\n");

    EXPECT_EQ(manifest_error(temp.path()),
              "brace.toml:4: libs/core/brace.toml not found; create it, or remove `libs/core` "
              "from members");
}

TEST(LoadWorkspace, KeepsMembersInArrayOrder) {
    const brace::TempDir temp;
    write_file(temp.path() / "brace.toml",
               workspace_with_members(R"(["apps/zed", "libs/alpha", "apps/mid"])"));
    write_member(temp.path(), "apps/zed", "zed", "app");
    write_member(temp.path(), "libs/alpha", "alpha", "static");
    write_member(temp.path(), "apps/mid", "mid", "app");

    const brace::Workspace workspace = brace::load_workspace(temp.path());

    ASSERT_EQ(workspace.members.size(), 3U);
    EXPECT_EQ(workspace.members[0].name, "zed");
    EXPECT_EQ(workspace.members[1].name, "alpha");
    EXPECT_EQ(workspace.members[2].name, "mid");
}

TEST(LoadWorkspace, AcceptsAMemberPathThatLinksToAnotherFolderInside) {
    const brace::TempDir temp;
    write_member(temp.path(), "real/core", "core", "static");
    write_file(temp.path() / "brace.toml", workspace_with_members(R"(["libs/core"])"));
    fs::create_directories(temp.path() / "libs");
    std::error_code error;
    fs::create_directory_symlink(temp.path() / "real/core", temp.path() / "libs/core", error);
    if (error) {
        GTEST_SKIP() << "cannot create a directory symlink here: " << error.message();
    }

    const brace::Workspace workspace = brace::load_workspace(temp.path());

    ASSERT_EQ(workspace.members.size(), 1U);
    EXPECT_EQ(workspace.members[0].path.generic_string(), "libs/core");
}

TEST(LoadWorkspace, ReportsAMissingRootManifestAsAnError) {
    const brace::TempDir temp;

    EXPECT_EQ(load_error<brace::Error>(temp.path()),
              "could not read " + (temp.path() / "brace.toml").generic_string() +
                  "; check that it exists and is readable");
}

TEST(LoadWorkspace, QuotesALongNonAsciiMemberPathWithoutSplittingACharacter) {
    const brace::TempDir temp;
    // 22 three-byte characters: a cut at 64 bytes would fall inside the 22nd.
    std::string entry;
    for (int i = 0; i < 22; ++i) {
        entry += "\xe6\x97\xa5";
    }
    write_file(temp.path() / "brace.toml", workspace_with_members("['" + entry + "/../x']"));

    const std::string message = manifest_error(temp.path());

    EXPECT_EQ(message, "brace.toml:3: member path `" + entry.substr(0, 63) +
                           "...` must be a relative path such as `libs/core`: folder names "
                           "joined by single `/`, with no `.`, `..`, `\\` or `:`, no name "
                           "starting with `-` or `@`, and no name ending in `.` or a space");
    EXPECT_TRUE(brace::is_valid_utf8(message));
}

TEST(LoadWorkspace, RejectsAMemberManifestThatIsALinkToAFileOutside) {
    const brace::TempDir temp;
    const brace::TempDir outside;
    write_file(outside.path() / "secret.txt", "token = sk-live-0123456789abcdef\n");
    write_file(temp.path() / "brace.toml", workspace_with_members(R"(["libs/core"])"));
    fs::create_directories(temp.path() / "libs/core");
    std::error_code error;
    fs::create_symlink(outside.path() / "secret.txt", temp.path() / "libs/core/brace.toml", error);
    if (error) {
        GTEST_SKIP() << "cannot create a file symlink here: " << error.message();
    }

    EXPECT_EQ(manifest_error(temp.path()),
              "libs/core/brace.toml: the manifest is a symbolic link; replace it with a regular "
              "file");
}

TEST(LoadWorkspace, RejectsAMemberManifestThatIsALinkInsideTheWorkspace) {
    const brace::TempDir temp;
    write_member(temp.path(), "real/core", "core", "static");
    write_file(temp.path() / "brace.toml", workspace_with_members(R"(["libs/core"])"));
    fs::create_directories(temp.path() / "libs/core");
    std::error_code error;
    fs::create_symlink(temp.path() / "real/core/brace.toml", temp.path() / "libs/core/brace.toml",
                       error);
    if (error) {
        GTEST_SKIP() << "cannot create a file symlink here: " << error.message();
    }

    EXPECT_EQ(manifest_error(temp.path()),
              "libs/core/brace.toml: the manifest is a symbolic link; replace it with a regular "
              "file");
}

TEST(LoadWorkspace, RejectsAMemberManifestThatIsABrokenLink) {
    const brace::TempDir temp;
    write_file(temp.path() / "brace.toml", workspace_with_members(R"(["libs/core"])"));
    fs::create_directories(temp.path() / "libs/core");
    std::error_code error;
    fs::create_symlink(temp.path() / "missing.toml", temp.path() / "libs/core/brace.toml", error);
    if (error) {
        GTEST_SKIP() << "cannot create a file symlink here: " << error.message();
    }

    EXPECT_EQ(manifest_error(temp.path()),
              "libs/core/brace.toml: the manifest is a symbolic link; replace it with a regular "
              "file");
}

TEST(LoadWorkspace, RejectsARootManifestThatIsALink) {
    const brace::TempDir temp;
    const brace::TempDir outside;
    write_file(outside.path() / "brace.toml", workspace_with_members("[]"));
    std::error_code error;
    fs::create_symlink(outside.path() / "brace.toml", temp.path() / "brace.toml", error);
    if (error) {
        GTEST_SKIP() << "cannot create a file symlink here: " << error.message();
    }

    EXPECT_EQ(manifest_error(temp.path()),
              "brace.toml: the manifest is a symbolic link; replace it with a regular file");
}

TEST(FindWorkspaceRoot, StopsAtAManifestThatIsALink) {
    const brace::TempDir temp;
    const brace::TempDir outside;
    write_demo_workspace(temp.path());
    write_file(outside.path() / "secret.txt", "token = sk-live-0123456789abcdef\n");
    fs::remove(temp.path() / "libs/core/brace.toml");
    std::error_code error;
    fs::create_symlink(outside.path() / "secret.txt", temp.path() / "libs/core/brace.toml", error);
    if (error) {
        GTEST_SKIP() << "cannot create a file symlink here: " << error.message();
    }

    try {
        (void)brace::find_workspace_root(temp.path() / "libs/core");
        FAIL() << "a linked manifest was read";
    } catch (const brace::ManifestError& error_thrown) {
        EXPECT_EQ(std::string(error_thrown.what()),
                  (temp.path() / "libs/core/brace.toml").generic_string() +
                      ": the manifest is a symbolic link; replace it with a regular file");
    }
}

TEST(LoadWorkspace, RejectsAManifestLargerThanOneMebibyte) {
    const brace::TempDir temp;
    write_demo_workspace(temp.path());
    write_file(temp.path() / "libs/core/brace.toml",
               "[package]\nname = \"core\"\nkind = \"static\"\n" + std::string(1024 * 1024, '#'));

    EXPECT_EQ(manifest_error(temp.path()),
              "libs/core/brace.toml: the file is larger than 1 MiB, far more than a brace.toml "
              "needs; check that it is the right file");
}

TEST(LoadWorkspace, ReadsAManifestOfExactlyOneMebibyte) {
    const brace::TempDir temp;
    write_demo_workspace(temp.path());
    const std::string manifest = "[package]\nname = \"core\"\nkind = \"static\"\n#";
    write_file(temp.path() / "libs/core/brace.toml",
               manifest + std::string((1024 * 1024) - manifest.size(), '#'));

    const brace::Workspace workspace = brace::load_workspace(temp.path());

    EXPECT_EQ(workspace.members[0].name, "core");
}

brace::Member make_member(std::string name, brace::MemberKind kind, fs::path path) {
    brace::Member member;
    member.name = std::move(name);
    member.kind = kind;
    member.path = std::move(path);
    return member;
}

brace::Workspace demo_workspace() {
    brace::Workspace workspace;
    workspace.members = {
        make_member("core", brace::MemberKind::static_library, "libs/core"),
        make_member("demo", brace::MemberKind::app, "apps/demo"),
        make_member("plug", brace::MemberKind::shared_library, "libs/plug"),
        make_member("tool", brace::MemberKind::app, "apps/tool"),
    };
    return workspace;
}

TEST(FindMember, ReturnsTheMemberWithTheName) {
    const brace::Workspace workspace = demo_workspace();

    EXPECT_EQ(brace::find_member(workspace, "plug").path, fs::path("libs/plug"));
}

TEST(FindMember, ListsTheMembersWhenTheNameIsUnknown) {
    const brace::Workspace workspace = demo_workspace();

    try {
        (void)brace::find_member(workspace, "server");
        FAIL() << "found a member that does not exist";
    } catch (const brace::UsageError& error) {
        EXPECT_STREQ(error.what(), "no member named `server`. Members: core, demo, plug, tool");
    }
}

TEST(FindMember, MatchesTheNameExactly) {
    const brace::Workspace workspace = demo_workspace();

    EXPECT_THROW((void)brace::find_member(workspace, "Core"), brace::UsageError);
}

TEST(FindMember, SaysWhenTheWorkspaceHasNoMembers) {
    const brace::Workspace workspace;

    try {
        (void)brace::find_member(workspace, "core");
        FAIL() << "found a member in an empty workspace";
    } catch (const brace::UsageError& error) {
        EXPECT_STREQ(error.what(), "no member named `core`; the workspace has no members yet, "
                                   "add one with `brace add`");
    }
}

TEST(FindMember, ShortensAHugeNameInTheMessage) {
    const brace::Workspace workspace;
    const std::string name(1000, 'n');

    try {
        (void)brace::find_member(workspace, name);
        FAIL() << "found a member in an empty workspace";
    } catch (const brace::UsageError& error) {
        EXPECT_EQ(std::string(error.what()),
                  "no member named `" + std::string(64, 'n') +
                      "...`; the workspace has no members yet, add one with `brace add`");
    }
}

TEST(AppMembers, ListsOnlyAppsInMemberOrder) {
    const brace::Workspace workspace = demo_workspace();

    const std::vector<const brace::Member*> apps = brace::app_members(workspace);

    ASSERT_EQ(apps.size(), 2U);
    EXPECT_EQ(apps[0]->name, "demo");
    EXPECT_EQ(apps[1]->name, "tool");
}

INSTANTIATE_TEST_SUITE_P(LoadWorkspaceMore, UnsafeMemberPath,
                         testing::Values(UnsafePathCase{"dot_ending_inner_folder", "libs./core"},
                                         UnsafePathCase{"space_ending_last_folder", "libs/core "},
                                         UnsafePathCase{"three_dots", "libs/..."},
                                         UnsafePathCase{"only_space", "libs/ "},
                                         UnsafePathCase{"tab", "libs/co\tre"},
                                         UnsafePathCase{"stream_name", "libs/core:x"},
                                         UnsafePathCase{"unc", "//server/share"}));

TEST(LoadWorkspace, AcceptsDotsSpacesAndNonAsciiInsideMemberFolderNames) {
    const brace::TempDir temp;
    write_file(
        temp.path() / "brace.toml",
        workspace_with_members("[\"libs/my.core\", \"libs/ two\", \"libs/\xc5\xbc\xc3\xb3\"]"));
    write_member(temp.path(), "libs/my.core", "core", "static");
    write_member(temp.path(), "libs/ two", "two", "static");
    write_file(temp.path() / brace::path_from_utf8("libs/\xc5\xbc\xc3\xb3") / "brace.toml",
               "[package]\nname = \"zo\"\nkind = \"static\"\n");

    const brace::Workspace workspace = brace::load_workspace(temp.path());

    ASSERT_EQ(workspace.members.size(), 3U);
    EXPECT_EQ(brace::generic_utf8_from_path(workspace.members[0].path), "libs/my.core");
    EXPECT_EQ(brace::generic_utf8_from_path(workspace.members[1].path), "libs/ two");
    EXPECT_EQ(brace::generic_utf8_from_path(workspace.members[2].path), "libs/\xc5\xbc\xc3\xb3");
}

TEST(LoadWorkspace, RejectsARootManifestLargerThanOneMebibyte) {
    const brace::TempDir temp;
    write_file(temp.path() / "brace.toml",
               workspace_with_members("[]") + std::string(1024 * 1024, '#'));

    EXPECT_EQ(manifest_error(temp.path()),
              "brace.toml: the file is larger than 1 MiB, far more than a brace.toml needs; "
              "check that it is the right file");
}

TEST(FindWorkspaceRoot, StopsAtAManifestLargerThanOneMebibyte) {
    const brace::TempDir temp;
    write_file(temp.path() / "brace.toml",
               workspace_with_members("[]") + std::string(1024 * 1024, '#'));
    fs::create_directories(temp.path() / "inner");

    try {
        (void)brace::find_workspace_root(temp.path() / "inner");
        FAIL() << "an oversized manifest was read";
    } catch (const brace::ManifestError& error) {
        EXPECT_EQ(std::string(error.what()),
                  (temp.path() / "brace.toml").generic_string() +
                      ": the file is larger than 1 MiB, far more than a brace.toml needs; "
                      "check that it is the right file");
    }
}

TEST(LoadWorkspace, ReportsAMemberManifestLinkBeforeReadingIt) {
    const brace::TempDir temp;
    const brace::TempDir outside;
    write_file(outside.path() / "brace.toml", "[package]\nname = \"core\"\nkind = \"static\"\n");
    write_file(temp.path() / "brace.toml", workspace_with_members(R"(["libs/core"])"));
    fs::create_directories(temp.path() / "libs/core");
    std::error_code error;
    fs::create_symlink(outside.path() / "brace.toml", temp.path() / "libs/core/brace.toml", error);
    if (error) {
        GTEST_SKIP() << "cannot create a file symlink here: " << error.message();
    }

    EXPECT_EQ(manifest_error(temp.path()),
              "libs/core/brace.toml: the manifest is a symbolic link; replace it with a regular "
              "file");
}

TEST(LoadWorkspace, QuotesALongNonAsciiDuplicateEntryAsValidUtf8) {
    const brace::TempDir temp;
    std::string entry = "libs/";
    for (int i = 0; i < 40; ++i) {
        entry += "\xc3\xa9";
    }
    write_file(temp.path() / brace::path_from_utf8(entry) / "brace.toml",
               "[package]\nname = \"core\"\nkind = \"static\"\n");
    write_file(temp.path() / "brace.toml",
               workspace_with_members("[\"" + entry + "\", \"" + entry + "\"]"));

    const std::string message = manifest_error(temp.path());

    EXPECT_EQ(message, "brace.toml:3: `" + entry.substr(0, 63) +
                           "...` is listed twice in members; remove one entry");
    EXPECT_TRUE(brace::is_valid_utf8(message));
}

TEST(FindMember, QuotesAHugeNonAsciiNameAsValidUtf8) {
    const brace::Workspace workspace = demo_workspace();
    std::string name;
    for (int i = 0; i < 100; ++i) {
        name += "\xe6\x97\xa5";
    }

    try {
        (void)brace::find_member(workspace, name);
        FAIL() << "found a member that does not exist";
    } catch (const brace::UsageError& error) {
        EXPECT_EQ(std::string(error.what()), "no member named `" + name.substr(0, 63) +
                                                 "...`. Members: core, demo, plug, tool");
    }
}

TEST(AppMembers, IsEmptyForAWorkspaceOfLibraries) {
    brace::Workspace workspace;
    workspace.members = {make_member("core", brace::MemberKind::static_library, "libs/core")};

    EXPECT_TRUE(brace::app_members(workspace).empty());
}

TEST(MemberPathProblem, AcceptsAPlainFolderInsideTheRoot) {
    const brace::TempDir temp;

    EXPECT_EQ(brace::member_path_problem(temp.path(), "libs/core"), std::nullopt);
}

TEST(MemberPathProblem, ExplainsAPathThatClimbsOut) {
    const brace::TempDir temp;

    EXPECT_EQ(brace::member_path_problem(temp.path(), "../x"),
              std::optional<std::string>(
                  "member path `../x` must be a relative path such as `libs/core`: folder names "
                  "joined by single `/`, with no `.`, `..`, `\\` or `:`, no name starting with "
                  "`-` or `@`, and no name ending in `.` or a space"));
}

TEST(MemberPathProblem, RefusesFolderNamesAToolWouldReadAsAnOptionOrResponseFile) {
    const brace::TempDir temp;

    EXPECT_TRUE(brace::member_path_problem(temp.path(), "--files=n").has_value());
    EXPECT_TRUE(brace::member_path_problem(temp.path(), "libs/--load=x").has_value());
    EXPECT_TRUE(brace::member_path_problem(temp.path(), "@args").has_value());
    EXPECT_EQ(brace::member_path_problem(temp.path(), "libs/core-2"), std::nullopt);
    EXPECT_EQ(brace::member_path_problem(temp.path(), "libs/a@b"), std::nullopt);
}

TEST(MemberPathProblem, ExplainsALinkThatLeadsOut) {
    const brace::TempDir temp;
    fs::create_directories(temp.path() / "root");
    fs::create_directories(temp.path() / "outside");
    std::error_code error;
    fs::create_directory_symlink(temp.path() / "outside", temp.path() / "root" / "libs", error);
    if (error) {
        GTEST_SKIP() << "this system does not let the test create symbolic links";
    }

    const std::optional<std::string> problem =
        brace::member_path_problem(temp.path() / "root", "libs/core");

    ASSERT_TRUE(problem.has_value());
    EXPECT_NE(problem->find("leads outside the workspace through a link"), std::string::npos);
}

TEST(ReadRootFile, ReturnsTheBytesOfTheFile) {
    const brace::TempDir temp;
    write_file(temp.path() / "CMakeLists.txt", "project(demo)\r\n# end\n");

    EXPECT_EQ(brace::read_root_file(temp.path(), "CMakeLists.txt"), "project(demo)\r\n# end\n");
}

TEST(ReadRootFile, RefusesAFileLargerThanOneMebibyte) {
    const brace::TempDir temp;
    write_file(temp.path() / "CMakeLists.txt", std::string((1024 * 1024) + 1, '#'));

    try {
        (void)brace::read_root_file(temp.path(), "CMakeLists.txt");
        FAIL() << "a file over 1 MiB was read";
    } catch (const brace::Error& error) {
        EXPECT_STREQ(error.what(), "CMakeLists.txt in the workspace root is larger than 1 MiB; "
                                   "check that it is the right file");
    }
}

TEST(ReadRootFile, ReadsAFileOfExactlyOneMebibyte) {
    const brace::TempDir temp;
    write_file(temp.path() / "CMakeLists.txt", std::string(1024 * 1024, '#'));

    EXPECT_EQ(brace::read_root_file(temp.path(), "CMakeLists.txt").size(), 1024U * 1024U);
}

TEST(ReadRootFile, RefusesSomethingThatIsNotARegularFile) {
    const brace::TempDir temp;
    fs::create_directory(temp.path() / "CMakeLists.txt");

    try {
        (void)brace::read_root_file(temp.path(), "CMakeLists.txt");
        FAIL() << "a folder was read as a file";
    } catch (const brace::Error& error) {
        EXPECT_STREQ(error.what(), "CMakeLists.txt in the workspace root is missing or not a "
                                   "regular file; restore it from version control");
    }
}

TEST(ReadRootFile, RefusesAMissingFile) {
    const brace::TempDir temp;

    EXPECT_THROW((void)brace::read_root_file(temp.path(), "CMakeLists.txt"), brace::Error);
}

TEST(ReadRootFile, RefusesALinkWithoutReadingItsTarget) {
    const brace::TempDir temp;
    const brace::TempDir outside;
    write_file(outside.path() / "secret.txt", "private\n");
    std::error_code error;
    fs::create_symlink(outside.path() / "secret.txt", temp.path() / "CMakeLists.txt", error);
    if (error) {
        GTEST_SKIP() << "cannot create a file symlink here: " << error.message();
    }

    try {
        (void)brace::read_root_file(temp.path(), "CMakeLists.txt");
        FAIL() << "a linked CMakeLists.txt was read";
    } catch (const brace::Error& failure) {
        EXPECT_STREQ(failure.what(), "CMakeLists.txt in the workspace root is a symbolic link; "
                                     "replace it with a regular file");
    }
}

brace::Workspace run_workspace(std::vector<brace::Member> members) {
    brace::Workspace workspace;
    workspace.members = std::move(members);
    return workspace;
}

std::string usage_message(const brace::Workspace& workspace,
                          const std::optional<std::string>& chosen,
                          const std::optional<std::string>& example) {
    try {
        (void)brace::select_run_target(workspace, chosen, example);
    } catch (const brace::UsageError& error) {
        return error.what();
    }
    return "accepted";
}

// The message of an Error that is not a UsageError, so the CLI exits 1, not 2.
std::string failure_message(const brace::Workspace& workspace,
                            const std::optional<std::string>& chosen,
                            const std::optional<std::string>& example) {
    try {
        (void)brace::select_run_target(workspace, chosen, example);
    } catch (const brace::UsageError& error) {
        return std::string("usage error: ") + error.what();
    } catch (const brace::Error& error) {
        return error.what();
    }
    return "accepted";
}

TEST(SelectRunTarget, RunsTheOnlyAppWithoutMember) {
    const brace::Workspace workspace =
        run_workspace({make_member("core", brace::MemberKind::static_library, "libs/core"),
                       make_member("server", brace::MemberKind::app, "apps/server")});

    const brace::RunTarget target = brace::select_run_target(workspace, std::nullopt, std::nullopt);

    EXPECT_EQ(target.target, "server");
    ASSERT_NE(target.member, nullptr);
    EXPECT_EQ(target.member->name, "server");
}

TEST(SelectRunTarget, SeveralAppsWithoutMemberIsAUsageErrorListingThem) {
    const brace::Workspace workspace =
        run_workspace({make_member("server", brace::MemberKind::app, "apps/server"),
                       make_member("tool", brace::MemberKind::app, "apps/tool")});

    EXPECT_EQ(usage_message(workspace, std::nullopt, std::nullopt),
              "the workspace has several apps; choose one with -p: server, tool");
}

TEST(SelectRunTarget, RunsTheChosenApp) {
    const brace::Workspace workspace =
        run_workspace({make_member("server", brace::MemberKind::app, "apps/server"),
                       make_member("tool", brace::MemberKind::app, "apps/tool")});

    EXPECT_EQ(brace::select_run_target(workspace, "tool", std::nullopt).target, "tool");
}

TEST(SelectRunTarget, NoAppIsAnErrorThatPointsAtExamples) {
    const brace::Workspace workspace =
        run_workspace({make_member("core", brace::MemberKind::static_library, "libs/core")});

    EXPECT_EQ(failure_message(workspace, std::nullopt, std::nullopt),
              "the workspace has no app members; add one with `brace add <name> --app`, or run "
              "a library's example with --example");
}

TEST(SelectRunTarget, ChoosingALibraryWithoutExampleIsAUsageError) {
    const brace::Workspace workspace =
        run_workspace({make_member("core", brace::MemberKind::static_library, "libs/core")});

    EXPECT_EQ(usage_message(workspace, "core", std::nullopt),
              "`core` is a static library and has nothing to run; run its example with `brace "
              "run -p core --example basic`");
}

TEST(SelectRunTarget, UnknownMemberIsAUsageError) {
    const brace::Workspace workspace =
        run_workspace({make_member("server", brace::MemberKind::app, "apps/server")});

    EXPECT_EQ(usage_message(workspace, "nope", std::nullopt),
              "no member named `nope`. Members: server");
}

TEST(SelectRunTarget, ExampleOfTheOnlyLibrary) {
    const brace::Workspace workspace =
        run_workspace({make_member("core", brace::MemberKind::static_library, "libs/core"),
                       make_member("server", brace::MemberKind::app, "apps/server")});

    const brace::RunTarget target = brace::select_run_target(workspace, std::nullopt, "basic");

    EXPECT_EQ(target.target, "core_example_basic");
    ASSERT_NE(target.member, nullptr);
    EXPECT_EQ(target.member->name, "core");
}

TEST(SelectRunTarget, ExampleWithSeveralLibrariesNeedsMember) {
    const brace::Workspace workspace =
        run_workspace({make_member("core", brace::MemberKind::static_library, "libs/core"),
                       make_member("plug", brace::MemberKind::shared_library, "libs/plug")});

    EXPECT_EQ(usage_message(workspace, std::nullopt, "basic"),
              "the workspace has several libraries; choose one with -p: core, plug");
    EXPECT_EQ(brace::select_run_target(workspace, "plug", "basic").target, "plug_example_basic");
}

TEST(SelectRunTarget, ExampleOfAnAppIsAUsageError) {
    const brace::Workspace workspace =
        run_workspace({make_member("server", brace::MemberKind::app, "apps/server")});

    EXPECT_EQ(usage_message(workspace, "server", "basic"),
              "`server` is an app and has no examples; run it with `brace run -p server`, or pass "
              "a library to -p");
}

TEST(SelectRunTarget, ExampleWithoutLibrariesIsAnError) {
    const brace::Workspace workspace =
        run_workspace({make_member("server", brace::MemberKind::app, "apps/server")});

    EXPECT_EQ(failure_message(workspace, std::nullopt, "basic"),
              "the workspace has no library members, so there is no example to run; add one with "
              "`brace add <name> --static`");
}

TEST(SelectRunTarget, ExampleNameMustBeAValidName) {
    const brace::Workspace workspace =
        run_workspace({make_member("core", brace::MemberKind::static_library, "libs/core")});

    for (const char* bad : {"../x", "a b", "", "x/y"}) {
        EXPECT_NE(usage_message(workspace, std::nullopt, bad), "accepted") << bad;
    }
}

} // namespace
