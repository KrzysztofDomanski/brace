#include "bracelib/member.hpp"
#include "bracelib/sources.hpp"
#include "bracelib/workspace.hpp"
#include "support/links.hpp"
#include "support/temp_dir.hpp"
#include "support/tree_snapshot.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace brace {
namespace {

using Lines = std::vector<std::string>;
using Batches = std::vector<std::vector<std::string>>;

Member member(std::string name, std::filesystem::path path) {
    return Member{.name = std::move(name),
                  .kind = MemberKind::static_library,
                  .path = std::move(path),
                  .deps = {}};
}

// A workspace in a temp folder with members `core` (libs/core) and `app` (apps/app). Files are
// created by the tests.
class SourcesWorkspace {
public:
    SourcesWorkspace() {
        workspace.root = temp.path();
        workspace.name = "ws";
        workspace.members = {member("core", "libs/core"), member("app", "apps/app")};
    }

    void file(const std::string& relative) const { write_file(temp.path() / relative, "x\n"); }

    // The collected files relative to the root, in the order returned.
    [[nodiscard]] Lines sources(const Member* only = nullptr) const {
        Lines lines;
        for (const std::filesystem::path& path : member_sources(workspace, only)) {
            lines.push_back(path.lexically_relative(temp.path()).generic_string());
        }
        return lines;
    }

    TempDir temp;
    Workspace workspace;
};

TEST(MemberSources, ListsSourceFilesOfEveryMemberSorted) {
    SourcesWorkspace ws;
    ws.file("libs/core/src/core.cpp");
    ws.file("libs/core/include/core/core.hpp");
    ws.file("libs/core/tests/core_test.cpp");
    ws.file("libs/core/examples/basic.cpp");
    ws.file("apps/app/src/main.cpp");

    const Lines sources = ws.sources();

    EXPECT_EQ(sources, (Lines{"apps/app/src/main.cpp", "libs/core/examples/basic.cpp",
                              "libs/core/include/core/core.hpp", "libs/core/src/core.cpp",
                              "libs/core/tests/core_test.cpp"}));
}

TEST(MemberSources, ReturnsAbsolutePaths) {
    SourcesWorkspace ws;
    ws.file("libs/core/src/core.cpp");

    const std::vector<std::filesystem::path> sources = member_sources(ws.workspace, nullptr);

    ASSERT_EQ(sources.size(), 1U);
    EXPECT_TRUE(sources.front().is_absolute());
}

TEST(MemberSources, TakesEveryListedExtension) {
    SourcesWorkspace ws;
    for (const char* name : {"a.c", "b.cc", "c.cpp", "d.cxx", "e.h", "f.hh", "g.hpp", "h.hxx"}) {
        ws.file(std::string("libs/core/src/") + name);
    }

    EXPECT_EQ(ws.sources().size(), 8U);
}

TEST(MemberSources, LeavesOutOtherFilesAndFolders) {
    SourcesWorkspace ws;
    ws.file("libs/core/src/notes.txt");
    ws.file("libs/core/src/core.cpp.orig");
    ws.file("libs/core/CMakeLists.txt");
    ws.file("libs/core/main.cpp");
    ws.file("libs/core/docs/sample.cpp");
    ws.file("tools/script.cpp");

    EXPECT_TRUE(ws.sources().empty());
}

TEST(MemberSources, OnlyOneMemberWhenAsked) {
    SourcesWorkspace ws;
    ws.file("libs/core/src/core.cpp");
    ws.file("apps/app/src/main.cpp");

    const Lines sources = ws.sources(&ws.workspace.members.front());

    EXPECT_EQ(sources, (Lines{"libs/core/src/core.cpp"}));
}

TEST(MemberSources, MissingMemberFoldersGiveNoFiles) {
    const SourcesWorkspace ws;

    EXPECT_TRUE(ws.sources().empty());
}

TEST(MemberSources, LeavesOutAMemberInsideTheBuildFolder) {
    SourcesWorkspace ws;
    ws.workspace.members.push_back(member("gen", "build/gen"));
    ws.file("build/gen/src/generated.cpp");

    EXPECT_TRUE(ws.sources().empty());
}

TEST(MemberSources, LeavesOutAMemberReachedThroughALinkIntoTheBuildFolder) {
    SourcesWorkspace ws;
    ws.file("build/_deps/fetched/src/fetched.cpp");
    if (!make_junction(ws.temp.path(), "libs", "build\\_deps") &&
        !make_directory_symlink(ws.temp.path() / "build/_deps", ws.temp.path() / "libs")) {
        GTEST_SKIP() << "this system does not let the test create links";
    }
    ws.workspace.members = {member("fetched", "libs/fetched")};

    EXPECT_TRUE(ws.sources().empty());
}

TEST(MemberSources, LeavesOutAMemberReachedThroughALinkOutOfTheWorkspace) {
    SourcesWorkspace ws;
    const TempDir outside;
    write_file(outside.path() / "core/src/secret.cpp", "x\n");
    if (!make_junction(ws.temp.path(), "libs", outside.path().string()) &&
        !make_directory_symlink(outside.path(), ws.temp.path() / "libs")) {
        GTEST_SKIP() << "this system does not let the test create links";
    }

    EXPECT_TRUE(ws.sources().empty());
}

TEST(MemberSources, DoesNotFollowAJunctionOutOfTheWorkspace) {
    SourcesWorkspace ws;
    const TempDir outside;
    write_file(outside.path() / "secret.cpp", "x\n");
    ws.file("libs/core/src/core.cpp");
    if (!make_junction(ws.temp.path() / "libs/core/src", "linked", outside.path().string())) {
        GTEST_SKIP() << "junctions exist only on Windows";
    }

    EXPECT_EQ(ws.sources(), (Lines{"libs/core/src/core.cpp"}));
}

// A generated-sources folder linked from a member into build/ must not reach fmt -i or lint --fix.
TEST(MemberSources, DoesNotFollowAJunctionFromAMemberIntoTheBuildFolder) {
    SourcesWorkspace ws;
    ws.file("libs/core/src/core.cpp");
    ws.file("build/dev/generated/gen.cpp");
    const std::filesystem::path target = ws.temp.path() / "build/dev/generated";
    if (!make_junction(ws.temp.path() / "libs/core/src", "gen", target.string()) &&
        !make_directory_symlink(target, ws.temp.path() / "libs/core/src/gen")) {
        GTEST_SKIP() << "this system does not let the test create links";
    }

    EXPECT_EQ(ws.sources(), (Lines{"libs/core/src/core.cpp"}));
}

TEST(MemberSources, LeavesOutAMemberFolderThatIsItselfALinkIntoTheBuildFolder) {
    SourcesWorkspace ws;
    ws.file("apps/app/src/main.cpp");
    ws.file("build/_deps/core/src/fetched.cpp");
    std::filesystem::create_directories(ws.temp.path() / "libs");
    const std::filesystem::path target = ws.temp.path() / "build/_deps/core";
    if (!make_junction(ws.temp.path() / "libs", "core", target.string()) &&
        !make_directory_symlink(target, ws.temp.path() / "libs/core")) {
        GTEST_SKIP() << "this system does not let the test create links";
    }

    EXPECT_EQ(ws.sources(), (Lines{"apps/app/src/main.cpp"}));
}

// The root itself may be reached through a link (a junction to the project folder); its own
// sources are still listed.
TEST(MemberSources, ListsSourcesWhenTheRootIsReachedThroughALink) {
    SourcesWorkspace ws;
    ws.file("libs/core/src/core.cpp");
    const TempDir holder;
    if (!make_junction(holder.path(), "ws", ws.temp.path().string()) &&
        !make_directory_symlink(ws.temp.path(), holder.path() / "ws")) {
        GTEST_SKIP() << "this system does not let the test create links";
    }
    Workspace linked = ws.workspace;
    linked.root = holder.path() / "ws";

    const std::vector<std::filesystem::path> files = member_sources(linked, nullptr);

    ASSERT_EQ(files.size(), 1U);
    EXPECT_EQ(files.front().filename(), "core.cpp");
}

TEST(MemberSources, DoesNotFollowASymbolicLinkToAFolder) {
    SourcesWorkspace ws;
    const TempDir outside;
    write_file(outside.path() / "secret.cpp", "x\n");
    ws.file("libs/core/src/core.cpp");
    if (!make_directory_symlink(outside.path(), ws.temp.path() / "libs/core/src/linked")) {
        GTEST_SKIP() << "this system does not let the test create symbolic links";
    }

    EXPECT_EQ(ws.sources(), (Lines{"libs/core/src/core.cpp"}));
}

TEST(MemberSources, LeavesOutASymbolicLinkToAFile) {
    SourcesWorkspace ws;
    const TempDir outside;
    write_file(outside.path() / "secret.cpp", "x\n");
    ws.file("libs/core/src/core.cpp");
    if (!make_file_symlink(outside.path() / "secret.cpp",
                           ws.temp.path() / "libs/core/src/linked.cpp")) {
        GTEST_SKIP() << "this system does not let the test create symbolic links";
    }

    EXPECT_EQ(ws.sources(), (Lines{"libs/core/src/core.cpp"}));
}

TEST(MemberSources, DoesNotEnterASourceFolderThatIsALink) {
    SourcesWorkspace ws;
    const TempDir outside;
    write_file(outside.path() / "secret.cpp", "x\n");
    std::filesystem::create_directories(ws.temp.path() / "libs/core");
    if (!make_junction(ws.temp.path() / "libs/core", "src", outside.path().string()) &&
        !make_directory_symlink(outside.path(), ws.temp.path() / "libs/core/src")) {
        GTEST_SKIP() << "this system does not let the test create links";
    }

    EXPECT_TRUE(ws.sources().empty());
}

TEST(MemberSources, LeavesOutAFolderWhoseNameWindowsWouldRewrite) {
    SourcesWorkspace ws;
    ws.file("libs/core/src/core.cpp");
    ws.file("libs/core/src/sub/hidden.cpp");
    if (!rename_verbatim(ws.temp.path() / "libs/core/src/sub", "sub.")) {
        GTEST_SKIP() << "only Windows rewrites names ending in a dot";
    }

    const Lines sources = ws.sources();

    EXPECT_EQ(sources, (Lines{"libs/core/src/core.cpp"}));
    // TempDir's cleanup cannot reach the name either.
    std::filesystem::remove_all(verbatim_path(ws.temp.path() / "libs/core/src") / "sub.");
}

TEST(FileArguments, AreAbsoluteWithForwardSlashes) {
    const TempDir temp;
    const std::filesystem::path file = temp.path() / "libs" / "--files=n" / "a.cpp";

    const Lines arguments = file_arguments({file});

    ASSERT_EQ(arguments.size(), 1U);
    EXPECT_EQ(arguments.front(), file.generic_string());
    EXPECT_TRUE(std::filesystem::path(arguments.front()).is_absolute());
    EXPECT_FALSE(arguments.front().starts_with("-"));
}

TEST(IsTranslationUnit, IsTrueForCompiledExtensionsOnly) {
    for (const char* name : {"a.c", "a.cc", "a.cpp", "a.cxx"}) {
        EXPECT_TRUE(is_translation_unit(name)) << name;
    }
    for (const char* name : {"a.h", "a.hh", "a.hpp", "a.hxx", "a.txt", "cpp"}) {
        EXPECT_FALSE(is_translation_unit(name)) << name;
    }
}

TEST(BatchArguments, KeepsShortListsInOneBatch) {
    const Batches batches = batch_arguments({"a.cpp", "b.cpp", "c.cpp"}, 100);

    EXPECT_EQ(batches, (Batches{{"a.cpp", "b.cpp", "c.cpp"}}));
}

TEST(BatchArguments, CountsOneSpaceBetweenArguments) {
    // "aaaa bbbb" is 9 characters: it fits a limit of 9 and not one of 8.
    const Batches fits = batch_arguments({"aaaa", "bbbb"}, 9);
    const Batches split = batch_arguments({"aaaa", "bbbb"}, 8);

    EXPECT_EQ(fits, (Batches{{"aaaa", "bbbb"}}));
    EXPECT_EQ(split, (Batches{{"aaaa"}, {"bbbb"}}));
}

TEST(BatchArguments, KeepsTheOrderAcrossBatches) {
    const Batches batches = batch_arguments({"aa", "bb", "cc", "dd", "ee"}, 5);

    EXPECT_EQ(batches, (Batches{{"aa", "bb"}, {"cc", "dd"}, {"ee"}}));
}

TEST(BatchArguments, GivesAnOverlongArgumentABatchOfItsOwn) {
    const Batches batches = batch_arguments({"a", "much-too-long", "b"}, 5);

    EXPECT_EQ(batches, (Batches{{"a"}, {"much-too-long"}, {"b"}}));
}

TEST(BatchArguments, NoArgumentsGiveNoBatches) {
    EXPECT_TRUE(batch_arguments({}, max_batch_length).empty());
}

TEST(BatchArguments, EveryBatchStaysUnderTheLimit) {
    const std::vector<std::string> files(2000, "libs/core/src/some_longer_file_name.cpp");

    const Batches batches = batch_arguments(files, max_batch_length);

    std::size_t total = 0;
    for (const std::vector<std::string>& batch : batches) {
        std::size_t length = batch.size() - 1;
        for (const std::string& file : batch) {
            length += file.size();
        }
        EXPECT_LE(length, max_batch_length);
        total += batch.size();
    }
    EXPECT_GT(batches.size(), 1U);
    EXPECT_EQ(total, files.size());
}

} // namespace
} // namespace brace
