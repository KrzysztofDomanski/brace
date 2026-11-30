#include "bracelib/errors.hpp"
#include "bracelib/toml.hpp"
#include "bracelib/toml_edit.hpp"

#include <gtest/gtest.h>

#include <string>
#include <string_view>
#include <vector>

namespace {

using Strings = std::vector<std::string>;

std::string replace(std::string_view text, const Strings& members) {
    return brace::replace_members_array(text, members, "brace.toml");
}

TEST(MembersArrayEdit, ReplacesASingleLineArray) {
    const std::string text = R"([workspace]
name = "demo"
members = ["apps/demo"]
)";

    EXPECT_EQ(replace(text, {"libs/core", "apps/demo"}), R"([workspace]
name = "demo"
members = ["libs/core", "apps/demo"]
)");
}

TEST(MembersArrayEdit, FillsAnEmptyArray) {
    EXPECT_EQ(replace("[workspace]\nmembers = []\n", {"apps/demo"}),
              "[workspace]\nmembers = [\"apps/demo\"]\n");
}

TEST(MembersArrayEdit, KeepsCommentsOtherKeysAndTablesOutsideTheArray) {
    const std::string text = R"(# the workspace manifest
[workspace]
name = "demo"   # shown in messages
members = ["apps/demo"] # keep this note
std = 20

# profiles
[profile]
default = "dev"

[tool.other]
members = ["not", "this", "one"]
)";

    EXPECT_EQ(replace(text, {"apps/demo", "apps/server"}), R"(# the workspace manifest
[workspace]
name = "demo"   # shown in messages
members = ["apps/demo", "apps/server"] # keep this note
std = 20

# profiles
[profile]
default = "dev"

[tool.other]
members = ["not", "this", "one"]
)");
}

TEST(MembersArrayEdit, ReplacesAMultiLineArrayAndDropsTheCommentsInsideIt) {
    const std::string text = R"([workspace]
name = "demo"
members = [
    "libs/core", # core library
    # the app
    "apps/demo",
] # after
std = 20
)";

    EXPECT_EQ(replace(text, {"libs/core", "apps/demo", "apps/tool"}), R"([workspace]
name = "demo"
members = ["libs/core", "apps/demo", "apps/tool"] # after
std = 20
)");
}

TEST(MembersArrayEdit, WritesOneEntryPerLineWhenTheArrayIsTooLongForOneLine) {
    const Strings members{"libs/networking", "libs/serialization", "libs/storage",
                          "apps/command-line-client", "apps/server"};

    EXPECT_EQ(replace("[workspace]\nmembers = []\nstd = 20\n", members), R"([workspace]
members = [
    "libs/networking",
    "libs/serialization",
    "libs/storage",
    "apps/command-line-client",
    "apps/server",
]
std = 20
)");
}

TEST(MembersArrayEdit, KeepsALineOfExactlyOneHundredColumnsOnOneLine) {
    // `members = [` takes 11 columns, the quoted entry 88 and `]` 1.
    const std::string entry(86, 'a');
    const std::string text = "[workspace]\nmembers = []\n";

    const std::string edited = replace(text, {entry});

    EXPECT_EQ(edited, "[workspace]\nmembers = [\"" + entry + "\"]\n");
    EXPECT_EQ(std::string("members = [\"" + entry + "\"]").size(), 100U);
}

TEST(MembersArrayEdit, BreaksALineOfOneHundredAndOneColumns) {
    const std::string entry(87, 'a');

    EXPECT_EQ(replace("[workspace]\nmembers = []\n", {entry}),
              "[workspace]\nmembers = [\n    \"" + entry + "\",\n]\n");
}

TEST(MembersArrayEdit, IndentsEntriesPastAnIndentedKey) {
    const Strings members{"libs/networking", "libs/serialization", "libs/storage",
                          "apps/command-line-client", "apps/server"};

    EXPECT_EQ(replace("[workspace]\n  members = []\n", members), R"([workspace]
  members = [
      "libs/networking",
      "libs/serialization",
      "libs/storage",
      "apps/command-line-client",
      "apps/server",
  ]
)");
}

TEST(MembersArrayEdit, KeepsCrlfLineEndings) {
    const std::string text = "[workspace]\r\nmembers = [\r\n  \"a\",\r\n]\r\nstd = 20\r\n";

    EXPECT_EQ(replace(text, {"a", "b"}), "[workspace]\r\nmembers = [\"a\", \"b\"]\r\nstd = 20\r\n");
}

TEST(MembersArrayEdit, UsesCrlfForAMultiLineArrayInACrlfFile) {
    const Strings members{"libs/networking", "libs/serialization", "libs/storage",
                          "apps/command-line-client", "apps/server"};

    EXPECT_EQ(replace("[workspace]\r\nmembers = []\r\n", members),
              "[workspace]\r\nmembers = [\r\n"
              "    \"libs/networking\",\r\n"
              "    \"libs/serialization\",\r\n"
              "    \"libs/storage\",\r\n"
              "    \"apps/command-line-client\",\r\n"
              "    \"apps/server\",\r\n"
              "]\r\n");
}

TEST(MembersArrayEdit, KeepsAFileWithoutAFinalLineBreakThatWay) {
    EXPECT_EQ(replace("[workspace]\nmembers = []", {"a"}), "[workspace]\nmembers = [\"a\"]");
}

TEST(MembersArrayEdit, KeepsTheWayTheKeyIsWritten) {
    EXPECT_EQ(replace("[workspace]\n\"members\"=[ 'x' ]\n", {"y"}),
              "[workspace]\n\"members\"=[\"y\"]\n");
}

TEST(MembersArrayEdit, EditsADottedMembersKeyAtTheTopLevel) {
    EXPECT_EQ(replace("workspace.name = \"demo\"\nworkspace.members = []\n", {"a"}),
              "workspace.name = \"demo\"\nworkspace.members = [\"a\"]\n");
}

TEST(MembersArrayEdit, EscapesQuotesBackslashesAndControlCharacters) {
    const std::string edited = replace("[workspace]\nmembers = []\n", {"a\"b\\c\td"});

    EXPECT_EQ(edited, "[workspace]\nmembers = [\"a\\\"b\\\\c\\u0009d\"]\n");
    EXPECT_EQ(brace::parse_toml(edited, "brace.toml").require_string_array("workspace", "members"),
              Strings{"a\"b\\c\td"});
}

TEST(MembersArrayEdit, CanEmptyTheArray) {
    EXPECT_EQ(replace("[workspace]\nmembers = [\"a\"]\n", {}), "[workspace]\nmembers = []\n");
}

TEST(MembersArrayEdit, EditsOnlyTheWorkspaceArrayWhenAnotherTableComesFirst) {
    const std::string text = "[tool]\nmembers = [\"x\"]\n\n[workspace]\nmembers = [\"a\"]\n";

    EXPECT_EQ(replace(text, {"a", "b"}),
              "[tool]\nmembers = [\"x\"]\n\n[workspace]\nmembers = [\"a\", \"b\"]\n");
}

TEST(MembersArrayEdit, KeepsACommentRightAfterTheClosingBracket) {
    EXPECT_EQ(replace("[workspace]\nmembers = [\"a\"]# note\n", {"b"}),
              "[workspace]\nmembers = [\"b\"]# note\n");
}

TEST(MembersArrayEdit, KeepsAByteOrderMarkAndEverythingAroundIt) {
    const std::string text = "\xEF\xBB\xBF# top\n[workspace]\nmembers = []\n";

    EXPECT_EQ(replace(text, {"a"}), "\xEF\xBB\xBF# top\n[workspace]\nmembers = [\"a\"]\n");
}

TEST(MembersArrayEdit, CountsColumnsNotBytesForNonAsciiEntries) {
    // 86 two-byte characters: 172 bytes but 100 columns with `members = ["` and `"]`.
    std::string entry;
    for (int i = 0; i < 86; ++i) {
        entry += "\xC3\xA9";
    }

    EXPECT_EQ(replace("[workspace]\nmembers = []\n", {entry}),
              "[workspace]\nmembers = [\"" + entry + "\"]\n");
}

TEST(MembersArrayEdit, ProducesAFileThatReadsBackToTheSameMembers) {
    Strings members;
    for (int i = 0; i < 500; ++i) {
        members.push_back("libs/member_" + std::to_string(i));
    }
    const std::string text = "# head\r\n[workspace]\r\n\tmembers = [\"x\"] # tail\r\nstd = 20\r\n";

    const std::string edited = replace(text, members);

    const auto document = brace::parse_toml(edited, "brace.toml");
    EXPECT_EQ(document.require_string_array("workspace", "members"), members);
    EXPECT_EQ(document.require_integer("workspace", "std"), 20);
    EXPECT_TRUE(
        edited.starts_with("# head\r\n[workspace]\r\n\tmembers = [\r\n\t    \"libs/member_0\","
                           "\r\n"));
    EXPECT_TRUE(edited.ends_with("\t] # tail\r\nstd = 20\r\n"));
    EXPECT_EQ(edited.find("\n\n"), std::string::npos);
    EXPECT_EQ(edited.find('\n'), edited.find("\r\n") + 1);
}

TEST(MembersArrayEdit, EditingTwiceGivesTheSameFileAsEditingOnce) {
    const std::string text = "[workspace]\nname = \"demo\" # n\nmembers = [\n  \"a\",\n]\n";

    const std::string once = replace(text, {"a", "b"});
    const std::string twice = replace(once, {"a", "b"});

    EXPECT_EQ(once, twice);
}

TEST(MembersArrayEdit, RefusesAWorkspaceWithoutMembers) {
    try {
        (void)replace("[workspace]\nname = \"demo\"\n", {"a"});
        FAIL() << "edit without a members key succeeded";
    } catch (const brace::ManifestError& error) {
        EXPECT_STREQ(error.what(), "brace.toml: missing `members` in [workspace]");
    }
}

TEST(MembersArrayEdit, RefusesMembersThatAreNotAnArrayOfStrings) {
    try {
        (void)replace("[workspace]\nmembers = \"apps/demo\"\n", {"a"});
        FAIL() << "edit of a string value succeeded";
    } catch (const brace::ManifestError& error) {
        EXPECT_STREQ(error.what(), "brace.toml:2: `members` must be an array of strings");
    }
}

TEST(MembersArrayEdit, ReportsAMalformedFileWithItsLine) {
    try {
        (void)replace("[workspace]\nmembers = []\nname = \"x\n", {"a"});
        FAIL() << "edit of a malformed file succeeded";
    } catch (const brace::ManifestError& error) {
        EXPECT_STREQ(error.what(),
                     "brace.toml:3: unterminated string; close it with `\"` on the same line");
    }
}

} // namespace
