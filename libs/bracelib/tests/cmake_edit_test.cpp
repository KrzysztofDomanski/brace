#include "bracelib/cmake_edit.hpp"
#include "bracelib/errors.hpp"

#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

using Strings = std::vector<std::string>;

const brace::BlockEntry new_library{.path = "libs/net", .is_library = true};
const brace::BlockEntry new_app{.path = "apps/server", .is_library = false};

// The message of the Error the edit throws, or a note that it succeeded.
std::string edit_error(std::string_view text) {
    try {
        (void)brace::add_member_to_block(text, new_app, {});
    } catch (const brace::Error& error) {
        return error.what();
    }
    return "edited without an error";
}

TEST(MarkerBlockEdit, FillsAnEmptyBlock) {
    const std::string text = R"(include(BraceMember)
# brace:members:begin
# brace:members:end
brace_install_package()
)";

    EXPECT_EQ(brace::add_member_to_block(text, new_app, {}), R"(include(BraceMember)
# brace:members:begin
add_subdirectory(apps/server)
# brace:members:end
brace_install_package()
)");
}

TEST(MarkerBlockEdit, AddsAnAppAtTheEndOfTheBlock) {
    const std::string text = R"(# brace:members:begin
add_subdirectory(libs/core)
add_subdirectory(apps/demo)
# brace:members:end
)";

    EXPECT_EQ(brace::add_member_to_block(text, new_app, {"libs/core"}), R"(# brace:members:begin
add_subdirectory(libs/core)
add_subdirectory(apps/demo)
add_subdirectory(apps/server)
# brace:members:end
)");
}

TEST(MarkerBlockEdit, AddsALibraryAfterTheLastLibraryAndBeforeTheApps) {
    const std::string text = R"(# brace:members:begin
add_subdirectory(libs/core)
add_subdirectory(libs/util)
add_subdirectory(apps/demo)
# brace:members:end
)";

    EXPECT_EQ(brace::add_member_to_block(text, new_library, {"libs/core", "libs/util"}),
              R"(# brace:members:begin
add_subdirectory(libs/core)
add_subdirectory(libs/util)
add_subdirectory(libs/net)
add_subdirectory(apps/demo)
# brace:members:end
)");
}

TEST(MarkerBlockEdit, AddsTheFirstLibraryAtTheTopOfTheBlock) {
    const std::string text = R"(# brace:members:begin
add_subdirectory(apps/demo)
# brace:members:end
)";

    EXPECT_EQ(brace::add_member_to_block(text, new_library, {}), R"(# brace:members:begin
add_subdirectory(libs/net)
add_subdirectory(apps/demo)
# brace:members:end
)");
}

TEST(MarkerBlockEdit, ClassifiesLibrariesByPathNotByFolder) {
    const std::string text = R"(# brace:members:begin
add_subdirectory(extra/codec)
add_subdirectory(apps/demo)
# brace:members:end
)";

    EXPECT_EQ(brace::add_member_to_block(text, new_library, {"extra/codec"}),
              R"(# brace:members:begin
add_subdirectory(extra/codec)
add_subdirectory(libs/net)
add_subdirectory(apps/demo)
# brace:members:end
)");
}

TEST(MarkerBlockEdit, KeepsLinesItDoesNotRecogniseWhereTheyAre) {
    const std::string text = R"(# brace:members:begin
  # libraries first
  ADD_SUBDIRECTORY ( "libs/core" )
if(BUILD_EXTRAS)
    add_subdirectory(extras)
endif()
add_subdirectory(apps/demo)
# brace:members:end
)";

    EXPECT_EQ(brace::add_member_to_block(text, new_library, {"libs/core"}),
              R"(# brace:members:begin
  # libraries first
  ADD_SUBDIRECTORY ( "libs/core" )
add_subdirectory(libs/net)
if(BUILD_EXTRAS)
    add_subdirectory(extras)
endif()
add_subdirectory(apps/demo)
# brace:members:end
)");
}

TEST(MarkerBlockEdit, LeavesEverythingOutsideTheBlockAlone) {
    const std::string text = "project(demo)\nadd_subdirectory(libs/core)\n"
                             "  # brace:members:begin   \nadd_subdirectory(libs/core)\n"
                             "\t# brace:members:end\nadd_subdirectory(apps/late)";

    EXPECT_EQ(brace::add_member_to_block(text, new_app, {"libs/core"}),
              "project(demo)\nadd_subdirectory(libs/core)\n"
              "  # brace:members:begin   \nadd_subdirectory(libs/core)\n"
              "add_subdirectory(apps/server)\n"
              "\t# brace:members:end\nadd_subdirectory(apps/late)");
}

TEST(MarkerBlockEdit, KeepsCrlfLineEndings) {
    const std::string text =
        "project(demo)\r\n# brace:members:begin\r\nadd_subdirectory(apps/demo)\r\n"
        "# brace:members:end\r\n";

    EXPECT_EQ(brace::add_member_to_block(text, new_library, {}),
              "project(demo)\r\n# brace:members:begin\r\nadd_subdirectory(libs/net)\r\n"
              "add_subdirectory(apps/demo)\r\n# brace:members:end\r\n");
}

TEST(MarkerBlockEdit, QuotesAPathCMakeWouldOtherwiseSplitOrExpand) {
    const std::string text = "# brace:members:begin\n# brace:members:end\n";
    const brace::BlockEntry entry{.path = "apps/my app/${x}", .is_library = false};

    EXPECT_EQ(brace::add_member_to_block(text, entry, {}),
              "# brace:members:begin\nadd_subdirectory(\"apps/my app/\\${x}\")\n"
              "# brace:members:end\n");
}

TEST(MarkerBlockEdit, RecognisesAQuotedLibraryLineItWroteBefore) {
    const std::string text =
        "# brace:members:begin\nadd_subdirectory(\"libs/my lib\")\nadd_subdirectory(apps/a)\n"
        "# brace:members:end\n";

    EXPECT_EQ(brace::add_member_to_block(text, new_library, {"libs/my lib"}),
              "# brace:members:begin\nadd_subdirectory(\"libs/my lib\")\n"
              "add_subdirectory(libs/net)\nadd_subdirectory(apps/a)\n# brace:members:end\n");
}

TEST(MarkerBlockEdit, AddsALibraryAfterTheLastLibraryEvenWhenAnAppSitsBetween) {
    const std::string text = "# brace:members:begin\nadd_subdirectory(libs/core)\n"
                             "add_subdirectory(apps/demo)\nadd_subdirectory(libs/util)\n"
                             "add_subdirectory(apps/tool)\n# brace:members:end\n";

    EXPECT_EQ(brace::add_member_to_block(text, new_library, {"libs/core", "libs/util"}),
              "# brace:members:begin\nadd_subdirectory(libs/core)\n"
              "add_subdirectory(apps/demo)\nadd_subdirectory(libs/util)\n"
              "add_subdirectory(libs/net)\n"
              "add_subdirectory(apps/tool)\n# brace:members:end\n");
}

TEST(MarkerBlockEdit, RecognisesLibraryPathsGivenWithATrailingSlash) {
    const std::string text = "# brace:members:begin\nadd_subdirectory(libs/core)\n"
                             "add_subdirectory(apps/demo)\n# brace:members:end\n";

    EXPECT_EQ(brace::add_member_to_block(text, new_library, {"libs/core/"}),
              "# brace:members:begin\nadd_subdirectory(libs/core)\nadd_subdirectory(libs/net)\n"
              "add_subdirectory(apps/demo)\n# brace:members:end\n");
}

TEST(MarkerBlockEdit, RecognisesALibraryLineWithExtraArgumentsAndAComment) {
    const std::string text = "# brace:members:begin\n"
                             "add_subdirectory(libs/core EXCLUDE_FROM_ALL) # keep\n"
                             "add_subdirectory(apps/demo)\n# brace:members:end\n";

    EXPECT_EQ(brace::add_member_to_block(text, new_library, {"libs/core"}),
              "# brace:members:begin\n"
              "add_subdirectory(libs/core EXCLUDE_FROM_ALL) # keep\n"
              "add_subdirectory(libs/net)\n"
              "add_subdirectory(apps/demo)\n# brace:members:end\n");
}

TEST(MarkerBlockEdit, IgnoresACommentedOutLineForOrderAndDuplicates) {
    const std::string text = "# brace:members:begin\n# add_subdirectory(libs/net)\n"
                             "add_subdirectory(apps/demo)\n# brace:members:end\n";

    EXPECT_EQ(brace::add_member_to_block(text, new_library, {"libs/net"}),
              "# brace:members:begin\nadd_subdirectory(libs/net)\n# add_subdirectory(libs/net)\n"
              "add_subdirectory(apps/demo)\n# brace:members:end\n");
}

TEST(MarkerBlockEdit, AddsAnAppWhenTheEndMarkerEndsTheFileWithoutALineBreak) {
    const std::string text =
        "# brace:members:begin\nadd_subdirectory(apps/demo)\n# brace:members:end";

    EXPECT_EQ(brace::add_member_to_block(text, new_app, {}),
              "# brace:members:begin\nadd_subdirectory(apps/demo)\nadd_subdirectory(apps/server)\n"
              "# brace:members:end");
}

TEST(MarkerBlockEdit, KeepsCrlfMarkersWhenAddingAnApp) {
    const std::string text = "# brace:members:begin\r\n# brace:members:end\r\n";

    EXPECT_EQ(brace::add_member_to_block(text, new_app, {}),
              "# brace:members:begin\r\nadd_subdirectory(apps/server)\r\n# brace:members:end\r\n");
}

TEST(MarkerBlockEdit, RefusesALibraryPathTheBlockAlreadyAddsInQuotes) {
    const std::string text =
        "# brace:members:begin\nadd_subdirectory(\"libs/net\")\n# brace:members:end\n";

    try {
        (void)brace::add_member_to_block(text, new_library, {"libs/net"});
        FAIL() << "duplicate library line accepted";
    } catch (const brace::Error& error) {
        EXPECT_STREQ(error.what(), "CMakeLists.txt already has add_subdirectory(libs/net) between "
                                   "the brace:members lines; remove it or choose another path");
    }
}

TEST(MarkerBlockEdit, AcceptsAPathOutsideTheBlockThatTheBlockDoesNotAdd) {
    const std::string text =
        "add_subdirectory(apps/server)\n# brace:members:begin\n# brace:members:end\n";

    EXPECT_EQ(brace::add_member_to_block(text, new_app, {}),
              "add_subdirectory(apps/server)\n# brace:members:begin\n"
              "add_subdirectory(apps/server)\n# brace:members:end\n");
}

TEST(MarkerBlockEdit, HandlesABlockWithManyMembers) {
    std::string text = "# brace:members:begin\n";
    Strings libraries;
    for (int i = 0; i < 1000; ++i) {
        libraries.push_back("libs/l" + std::to_string(i));
        text += "add_subdirectory(libs/l" + std::to_string(i) + ")\n";
    }
    text += "add_subdirectory(apps/demo)\n# brace:members:end\n";

    const std::string edited = brace::add_member_to_block(text, new_library, libraries);

    EXPECT_NE(edited.find("add_subdirectory(libs/l999)\nadd_subdirectory(libs/net)\n"
                          "add_subdirectory(apps/demo)\n"),
              std::string::npos);
    EXPECT_EQ(edited.size(), text.size() + std::string("add_subdirectory(libs/net)\n").size());
}

TEST(MarkerBlockEdit, RefusesAPathTheBlockAlreadyAdds) {
    const std::string text =
        "# brace:members:begin\nadd_subdirectory(apps/server/)\n# brace:members:end\n";

    EXPECT_EQ(edit_error(text),
              "CMakeLists.txt already has add_subdirectory(apps/server) between the "
              "brace:members lines; remove it or choose another path");
}

TEST(MarkerBlockEdit, ExplainsHowToRestoreAMissingBeginLine) {
    EXPECT_EQ(edit_error("project(demo)\nadd_subdirectory(apps/demo)\n# brace:members:end\n"),
              "CMakeLists.txt is missing the line `# brace:members:begin`; add it back above "
              "the add_subdirectory() lines for apps/ and libs/, and `# brace:members:end` "
              "below them");
}

TEST(MarkerBlockEdit, ExplainsHowToRestoreAMissingEndLine) {
    EXPECT_EQ(edit_error("# brace:members:begin\nadd_subdirectory(apps/demo)\n"),
              "CMakeLists.txt is missing the line `# brace:members:end`; add it back below "
              "the add_subdirectory() lines for apps/ and libs/, and `# brace:members:begin` "
              "above them");
}

TEST(MarkerBlockEdit, ExplainsHowToRestoreBothMissingLines) {
    EXPECT_EQ(edit_error("add_subdirectory(apps/demo)\n"),
              "CMakeLists.txt is missing the lines `# brace:members:begin` and "
              "`# brace:members:end`; add them back above and below the add_subdirectory() "
              "lines for apps/ and libs/");
}

TEST(MarkerBlockEdit, DoesNotTakeAMarkerWithExtraTextForTheMarker) {
    EXPECT_EQ(edit_error("# brace:members:begin here\n# brace:members:end\n"),
              "CMakeLists.txt is missing the line `# brace:members:begin`; add it back above "
              "the add_subdirectory() lines for apps/ and libs/, and `# brace:members:end` "
              "below them");
}

TEST(MarkerBlockEdit, RefusesARepeatedBeginLine) {
    EXPECT_EQ(edit_error("# brace:members:begin\n# brace:members:begin\n# brace:members:end\n"),
              "CMakeLists.txt has the line `# brace:members:begin` more than once; keep only "
              "the one above the add_subdirectory() lines for apps/ and libs/");
}

TEST(MarkerBlockEdit, RefusesARepeatedEndLine) {
    EXPECT_EQ(edit_error("# brace:members:begin\n# brace:members:end\n# brace:members:end\n"),
              "CMakeLists.txt has the line `# brace:members:end` more than once; keep only "
              "the one below the add_subdirectory() lines for apps/ and libs/");
}

TEST(MarkerBlockEdit, RefusesAnEndLineAboveTheBeginLine) {
    EXPECT_EQ(edit_error("# brace:members:end\nadd_subdirectory(apps/a)\n# brace:members:begin\n"),
              "CMakeLists.txt has `# brace:members:end` above `# brace:members:begin`; put "
              "the begin line above the add_subdirectory() lines for apps/ and libs/ and the "
              "end line below them");
}

TEST(MarkerBlockEdit, RefusesAnEmptyFile) {
    EXPECT_EQ(edit_error(""),
              "CMakeLists.txt is missing the lines `# brace:members:begin` and "
              "`# brace:members:end`; add them back above and below the add_subdirectory() "
              "lines for apps/ and libs/");
}

TEST(DeclaredExamples, ListsTheMembersExamplesInFileOrder) {
    const std::string_view text = "brace_add_library(core STATIC SOURCES src/core.cpp)\n"
                                  "brace_add_example(core basic examples/basic.cpp)\n"
                                  "  BRACE_ADD_EXAMPLE( core  stress examples/stress.cpp )\n"
                                  "brace_add_example(other demo examples/demo.cpp)\n";

    EXPECT_EQ(brace::declared_examples(text, "core"), (Strings{"basic", "stress"}));
}

TEST(DeclaredExamples, IgnoresCommentsAndLongerCommandNames) {
    const std::string_view text = "# brace_add_example(core old examples/old.cpp)\n"
                                  "brace_add_examples(core many)\n";

    EXPECT_EQ(brace::declared_examples(text, "core"), Strings{});
}

TEST(DeclaredExamples, GivesUpOnCallsItCannotReadWithoutCMake) {
    for (const std::string_view text : {"brace_add_example(${member} basic examples/basic.cpp)\n",
                                        "brace_add_example(core \"basic\" examples/basic.cpp)\n",
                                        "brace_add_example(core\n    basic examples/basic.cpp)\n",
                                        "brace_add_example\n(core basic examples/basic.cpp)\n"}) {
        EXPECT_EQ(brace::declared_examples(text, "core"), std::nullopt) << text;
    }
}

} // namespace
