#include "bracelib/errors.hpp"
#include "bracelib/member.hpp"
#include "bracelib/utf8.hpp"

#include <gtest/gtest.h>

#include <string>
#include <utility>
#include <vector>

namespace {

const brace::SourceLocation manifest_line{.file = "libs/core/brace.toml", .line = 3};

brace::Member make_member(std::string name, brace::MemberKind kind) {
    brace::Member member;
    member.name = std::move(name);
    member.kind = kind;
    return member;
}

TEST(ParseKind, AcceptsTheThreeManifestNames) {
    EXPECT_EQ(brace::parse_kind("app", manifest_line), brace::MemberKind::app);
    EXPECT_EQ(brace::parse_kind("static", manifest_line), brace::MemberKind::static_library);
    EXPECT_EQ(brace::parse_kind("shared", manifest_line), brace::MemberKind::shared_library);
}

class RejectedKind : public testing::TestWithParam<std::string> {};

TEST_P(RejectedKind, ThrowsManifestError) {
    EXPECT_THROW((void)brace::parse_kind(GetParam(), manifest_line), brace::ManifestError);
}

INSTANTIATE_TEST_SUITE_P(ParseKind, RejectedKind,
                         testing::Values("lib", "App", "STATIC", "executable", "", " app",
                                         "static library", "shared ", "Shared", "apps",
                                         std::string("app\0", 4)));

TEST(ParseKind, ReportsFileLineAndAllowedValues) {
    try {
        (void)brace::parse_kind("lib", manifest_line);
        FAIL() << "kind `lib` accepted";
    } catch (const brace::ManifestError& error) {
        EXPECT_STREQ(error.what(), "libs/core/brace.toml:3: unknown kind `lib`; use \"app\", "
                                   "\"static\" or \"shared\"");
    }
}

TEST(ParseKind, ShortensAHugeKindInTheMessage) {
    const std::string kind(100000, 'k');

    try {
        (void)brace::parse_kind(kind, manifest_line);
        FAIL() << "a huge kind accepted";
    } catch (const brace::ManifestError& error) {
        EXPECT_EQ(std::string(error.what()), "libs/core/brace.toml:3: unknown kind `" +
                                                 std::string(40, 'k') +
                                                 "...`; use \"app\", \"static\" or \"shared\"");
    }
}

TEST(KindNames, RoundTripThroughTheManifestName) {
    for (const auto kind : {brace::MemberKind::app, brace::MemberKind::static_library,
                            brace::MemberKind::shared_library}) {
        EXPECT_EQ(brace::parse_kind(brace::kind_manifest_name(kind), manifest_line), kind);
    }
}

TEST(KindNames, DisplayNamesSpellOutLibraries) {
    EXPECT_EQ(brace::kind_display_name(brace::MemberKind::app), "app");
    EXPECT_EQ(brace::kind_display_name(brace::MemberKind::static_library), "static library");
    EXPECT_EQ(brace::kind_display_name(brace::MemberKind::shared_library), "shared library");
}

TEST(IsLibrary, IsTrueOnlyForLibraryKinds) {
    EXPECT_FALSE(brace::is_library(brace::MemberKind::app));
    EXPECT_TRUE(brace::is_library(brace::MemberKind::static_library));
    EXPECT_TRUE(brace::is_library(brace::MemberKind::shared_library));
}

TEST(MemberTargets, AppHasExecutableCoreAndTests) {
    const brace::Member member = make_member("server", brace::MemberKind::app);

    EXPECT_EQ(brace::member_targets(member),
              (std::vector<std::string>{"server", "server_core", "server_tests"}));
}

TEST(MemberTargets, LibraryHasLibraryTestsAndExample) {
    const brace::Member member = make_member("core", brace::MemberKind::shared_library);

    EXPECT_EQ(brace::member_targets(member),
              (std::vector<std::string>{"core", "core_tests", "core_example_basic"}));
}

TEST(MemberTargets, KeepsTheMemberNameAsWritten) {
    const brace::Member member = make_member("my-lib", brace::MemberKind::static_library);

    EXPECT_EQ(brace::member_targets(member),
              (std::vector<std::string>{"my-lib", "my-lib_tests", "my-lib_example_basic"}));
}

TEST(ParseKind, ReportsAFileWithoutALine) {
    try {
        (void)brace::parse_kind("dll", {.file = "brace.toml", .line = 0});
        FAIL() << "kind `dll` accepted";
    } catch (const brace::ManifestError& error) {
        EXPECT_STREQ(error.what(),
                     "brace.toml: unknown kind `dll`; use \"app\", \"static\" or \"shared\"");
    }
}

TEST(ParseKind, CutsAHugeNonAsciiKindAtACharacterBoundary) {
    std::string kind;
    for (int i = 0; i < 1000; ++i) {
        kind += "\xe6\x97\xa5";
    }

    try {
        (void)brace::parse_kind(kind, manifest_line);
        FAIL() << "a huge kind accepted";
    } catch (const brace::ManifestError& error) {
        EXPECT_EQ(std::string(error.what()), "libs/core/brace.toml:3: unknown kind `" +
                                                 kind.substr(0, 39) +
                                                 "...`; use \"app\", \"static\" or \"shared\"");
    }
}

TEST(DefaultMemberPath, PutsAppsUnderApps) {
    EXPECT_EQ(brace::default_member_path("my-app", brace::MemberKind::app).generic_string(),
              "apps/my-app");
}

TEST(DefaultMemberPath, PutsLibrariesUnderLibs) {
    EXPECT_EQ(
        brace::default_member_path("core", brace::MemberKind::static_library).generic_string(),
        "libs/core");
    EXPECT_EQ(
        brace::default_member_path("plug", brace::MemberKind::shared_library).generic_string(),
        "libs/plug");
}

} // namespace
