#include "bracelib/errors.hpp"
#include "bracelib/toml.hpp"
#include "bracelib/utf8.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace {

using brace::RawValue;
using brace::TomlValue;
using Strings = std::vector<std::string>;

brace::TomlDocument parse(std::string_view text) {
    return brace::parse_toml(text, "brace.toml");
}

// The message of the ManifestError `text` produces, or a note that it parsed.
std::string parse_error(std::string_view text) {
    try {
        (void)parse(text);
    } catch (const brace::ManifestError& error) {
        return error.what();
    }
    return "parsed without an error";
}

TomlValue::Data value_of(const brace::TomlDocument& document, std::string_view table,
                         std::string_view key) {
    const TomlValue* value = document.find(table, key);
    if (value == nullptr) {
        return RawValue{.text = "<missing>"};
    }
    return value->data;
}

TEST(TomlReader, ReadsTheRootManifest) {
    const auto document = parse(R"([workspace]
name = "demo"
version = "0.1.0"
std = 20
members = ["apps/demo"]

[profile]
default = "dev"
)");

    EXPECT_EQ(document.require_string("workspace", "name"), "demo");
    EXPECT_EQ(document.require_string("workspace", "version"), "0.1.0");
    EXPECT_EQ(document.require_integer("workspace", "std"), 20);
    EXPECT_EQ(document.require_string_array("workspace", "members"), Strings{"apps/demo"});
    EXPECT_EQ(document.require_string("profile", "default"), "dev");
}

TEST(TomlReader, ReadsTheMemberManifestWithATrailingComment) {
    const auto document = parse("[package]\nname = \"demo\"\nkind = \"app\"   # app | static\n");

    EXPECT_EQ(document.require_string("package", "kind"), "app");
}

TEST(TomlReader, DecodesBasicStringEscapes) {
    const auto document = parse(R"(text = "q\" b\\ n\n t\t r\r b\b f\f e\u00e9 g\U0001F600")");

    EXPECT_EQ(document.require_string("", "text"),
              "q\" b\\ n\n t\t r\r b\b f\f e\xC3\xA9 g\xF0\x9F\x98\x80");
}

TEST(TomlReader, KeepsLiteralStringsAsWritten) {
    const auto document = parse(R"(path = 'C:\build\"x"')");

    EXPECT_EQ(document.require_string("", "path"), R"(C:\build\"x")");
}

TEST(TomlReader, KeepsAHashInsideAStringOutOfTheComment) {
    const auto document = parse("a = \"x # y\" # comment\nb = 'p#q'\n");

    EXPECT_EQ(document.require_string("", "a"), "x # y");
    EXPECT_EQ(document.require_string("", "b"), "p#q");
}

TEST(TomlReader, ReadsIntegersWithSignsSeparatorsAndPrefixes) {
    const auto document = parse(R"(plain = 42
negative = -17
positive = +5
zero = 0
grouped = 1_000_000
hex = 0x1F
octal = 0o17
binary = 0b101
largest = 9223372036854775807
smallest = -9223372036854775808
)");

    EXPECT_EQ(document.require_integer("", "plain"), 42);
    EXPECT_EQ(document.require_integer("", "negative"), -17);
    EXPECT_EQ(document.require_integer("", "positive"), 5);
    EXPECT_EQ(document.require_integer("", "zero"), 0);
    EXPECT_EQ(document.require_integer("", "grouped"), 1000000);
    EXPECT_EQ(document.require_integer("", "hex"), 31);
    EXPECT_EQ(document.require_integer("", "octal"), 15);
    EXPECT_EQ(document.require_integer("", "binary"), 5);
    EXPECT_EQ(document.require_integer("", "largest"), INT64_MAX);
    EXPECT_EQ(document.require_integer("", "smallest"), INT64_MIN);
}

TEST(TomlReader, ReadsBooleans) {
    const auto document = parse("yes = true\nno = false\n");

    EXPECT_EQ(value_of(document, "", "yes"), TomlValue::Data{true});
    EXPECT_EQ(value_of(document, "", "no"), TomlValue::Data{false});
}

TEST(TomlReader, ReadsAMultiLineArrayWithCommentsAndATrailingComma) {
    const auto document = parse(R"([workspace]
members = [
    "libs/core", # the library
    # an app comes next
    'apps/server',
]
name = "ws"
)");

    const TomlValue* members = document.find("workspace", "members");
    ASSERT_NE(members, nullptr);
    EXPECT_EQ(members->data, TomlValue::Data{(Strings{"libs/core", "apps/server"})});
    EXPECT_EQ(members->first_line, 2U);
    EXPECT_EQ(members->last_line, 6U);
    EXPECT_EQ(document.require_string("workspace", "name"), "ws");
}

TEST(TomlReader, ReadsAnEmptyArrayAsAnEmptyStringArray) {
    const auto document = parse("members = [ ]\n");

    EXPECT_EQ(document.require_string_array("", "members"), Strings{});
}

TEST(TomlReader, KeepsValuesItDoesNotInterpretAsRawText) {
    const auto document = parse(R"(ratio = 0.5
when = 1979-05-27 07:32:00Z
point = { x = 1, y = "a,}" }
numbers = [1, 2]
nested = [["a"], ["b"]]
mixed = ["a", 1]
)");

    EXPECT_EQ(value_of(document, "", "ratio"), TomlValue::Data{RawValue{.text = "0.5"}});
    EXPECT_EQ(value_of(document, "", "when"),
              TomlValue::Data{RawValue{.text = "1979-05-27 07:32:00Z"}});
    EXPECT_EQ(value_of(document, "", "point"),
              TomlValue::Data{RawValue{.text = R"({ x = 1, y = "a,}" })"}});
    EXPECT_EQ(value_of(document, "", "numbers"), TomlValue::Data{RawValue{.text = "[1, 2]"}});
    EXPECT_EQ(value_of(document, "", "nested"),
              TomlValue::Data{RawValue{.text = R"([["a"], ["b"]])"}});
    EXPECT_EQ(value_of(document, "", "mixed"), TomlValue::Data{RawValue{.text = R"(["a", 1])"}});
}

TEST(TomlReader, IgnoresUnknownTablesAndKeysWithoutFailing) {
    const auto document = parse(R"([workspace]
name = "demo"
homepage = "https://example.com"

[tool.formatter]
width = 100
)");

    EXPECT_EQ(document.require_string("workspace", "name"), "demo");
    EXPECT_TRUE(document.has_table("tool.formatter"));
    EXPECT_FALSE(document.has_table("package"));
}

TEST(TomlReader, SkipsTheKeysOfArraysOfTables) {
    const auto document = parse(R"([workspace]
name = "demo"

[[bin]]
name = "first"

[[bin]]
name = "second"
)");

    EXPECT_EQ(document.require_string("workspace", "name"), "demo");
    EXPECT_FALSE(document.has_table("bin"));
}

TEST(TomlReader, PutsKeysBeforeTheFirstHeaderInTheTopLevelTable) {
    const auto document = parse("title = \"x\"\n[workspace]\nname = \"demo\"\n");

    EXPECT_EQ(document.require_string("", "title"), "x");
    EXPECT_EQ(document.find("workspace", "title"), nullptr);
}

TEST(TomlReader, StoresDottedHeadersAndKeysByTheirFullName) {
    const auto document = parse(R"([ tool . lint ]
level = 2
rules.strict = true
)");

    EXPECT_TRUE(document.has_table("tool.lint"));
    EXPECT_EQ(document.require_integer("tool.lint", "level"), 2);
    EXPECT_EQ(value_of(document, "tool.lint.rules", "strict"), TomlValue::Data{true});
}

TEST(TomlReader, ReadsQuotedKeys) {
    const auto document = parse("[\"workspace\"]\n\"name\" = \"demo\"\n'odd key' = 1\n");

    EXPECT_EQ(document.require_string("workspace", "name"), "demo");
    EXPECT_EQ(document.require_integer("workspace", "odd key"), 1);
}

TEST(TomlReader, AcceptsCrlfLineEndings) {
    const auto document =
        parse("[workspace]\r\nname = \"demo\"\r\nmembers = [\r\n  \"a\",\r\n]\r\n");

    EXPECT_EQ(document.require_string("workspace", "name"), "demo");
    EXPECT_EQ(document.require_string_array("workspace", "members"), Strings{"a"});
    EXPECT_EQ(document.find("workspace", "members")->last_line, 5U);
}

TEST(TomlReader, SkipsAByteOrderMark) {
    const auto document = parse("\xEF\xBB\xBF[workspace]\nname = \"demo\"\n");

    EXPECT_EQ(document.require_string("workspace", "name"), "demo");
}

TEST(TomlReader, AcceptsAFileWithoutAFinalLineBreak) {
    const auto document = parse("[workspace]\nname = \"demo\"");

    EXPECT_EQ(document.require_string("workspace", "name"), "demo");
}

TEST(TomlReader, ReadsAnEmptyFileAsNoTables) {
    const auto document = parse("");

    EXPECT_FALSE(document.has_table("workspace"));
    EXPECT_EQ(document.find("", "name"), nullptr);
}

TEST(TomlReader, RecordsWhereEachValueStartsAndEnds) {
    const std::string_view text = "a = \"x\"  # note\nb = [\n  1,\n]\n";

    const auto document = parse(text);

    const TomlValue* a = document.find("", "a");
    const TomlValue* b = document.find("", "b");
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    EXPECT_EQ(text.substr(a->value_begin, a->value_end - a->value_begin), "\"x\"");
    EXPECT_EQ(text.substr(b->value_begin, b->value_end - b->value_begin), "[\n  1,\n]");
}

TEST(TomlReader, ReportsTheFileOfTheDocument) {
    EXPECT_EQ(parse("").file(), std::filesystem::path("brace.toml"));
}

struct MalformedCase {
    std::string_view name;
    std::string_view text;
    std::string_view message;
};

void PrintTo(const MalformedCase& malformed, std::ostream* out) {
    *out << malformed.name;
}

class MalformedToml : public testing::TestWithParam<MalformedCase> {};

TEST_P(MalformedToml, ReportsFileLineAndProblem) {
    EXPECT_EQ(parse_error(GetParam().text), GetParam().message);
}

INSTANTIATE_TEST_SUITE_P(
    TomlReader, MalformedToml,
    testing::Values(
        MalformedCase{"unterminated_string", "[workspace]\nname = \"demo\n",
                      "brace.toml:2: unterminated string; close it with `\"` on the same line"},
        MalformedCase{"unterminated_literal_string", "name = 'demo",
                      "brace.toml:1: unterminated string; close it with `'` on the same line"},
        MalformedCase{"missing_equals", "[workspace]\n\nname \"demo\"\n",
                      "brace.toml:3: expected `=` after the key `name`, found `\"demo\"`"},
        MalformedCase{"missing_value", "a = 1\nname =\n",
                      "brace.toml:2: expected a value, found the end of the line"},
        MalformedCase{"duplicate_key", "[workspace]\nname = \"a\"\nname = \"b\"\n",
                      "brace.toml:3: `name` appears twice in [workspace]; keep one of them"},
        MalformedCase{"duplicate_top_level_key", "a = 1\na = 2\n",
                      "brace.toml:2: `a` appears twice in the top level; keep one of them"},
        MalformedCase{"duplicate_table", "[workspace]\n[profile]\n[workspace]\n",
                      "brace.toml:3: [workspace] appears twice; merge the two tables into one"},
        MalformedCase{"unterminated_array", "a = 1\nmembers = [\n  \"a\",\n  \"b\"\n",
                      "brace.toml:2: unterminated array; close it with `]`"},
        MalformedCase{"array_without_comma", "members = [\"a\" \"b\"]\n",
                      "brace.toml:1: expected `,` or `]` in the array, found `\"b\"]`"},
        MalformedCase{"unclosed_header", "[workspace\nname = \"x\"\n",
                      "brace.toml:1: expected `]` to close the table header, found the end of "
                      "the line"},
        MalformedCase{"text_after_header", "[workspace] name = \"x\"\n",
                      "brace.toml:1: expected the end of the line after the table header, found "
                      "`name = \"x\"`; put each key and table header on its own line"},
        MalformedCase{"text_after_value", "a = \"x\" \"y\"\n",
                      "brace.toml:1: expected the end of the line after the value, found "
                      "`\"y\"`; put each key and table header on its own line"},
        MalformedCase{"multi_line_basic_string", "a = 1\ntext = \"\"\"\nx\n\"\"\"\n",
                      "brace.toml:2: multi-line strings are not supported; write the string on "
                      "one line"},
        MalformedCase{"multi_line_literal_string", "text = '''x'''\n",
                      "brace.toml:1: multi-line strings are not supported; write the string on "
                      "one line"},
        MalformedCase{"unknown_escape", R"(path = "C:\projects")",
                      "brace.toml:1: unknown escape `\\p` in a string; use `\\\\` for a "
                      "backslash"},
        MalformedCase{"short_unicode_escape", R"(a = "\u12")",
                      "brace.toml:1: a `\\u` escape needs 4 hex digits"},
        MalformedCase{"surrogate_escape", R"(a = "\uD800")",
                      "brace.toml:1: a `\\u` escape names a value that is not a Unicode "
                      "character"},
        MalformedCase{"control_character", "a = \"x\x1B[31my\"\n",
                      "brace.toml:1: a string contains a control character; write it as an "
                      "escape such as `\\t`"},
        MalformedCase{"unquoted_text", "[package]\nname = demo\n",
                      "brace.toml:2: invalid value `demo`; put text in double quotes (\"...\")"},
        MalformedCase{"integer_too_large", "std = 9223372036854775808\n",
                      "brace.toml:1: integer `9223372036854775808` does not fit in 64 bits"},
        MalformedCase{"missing_key", "= \"x\"\n",
                      "brace.toml:1: expected a key, found `= \"x\"`; keys use letters, digits, "
                      "`_` and `-`, or quotes"},
        MalformedCase{"invalid_utf8", "a = 1\nb = \"\xC3\x28\"\n",
                      "brace.toml:2: the file is not valid UTF-8; save it with UTF-8 encoding"},
        MalformedCase{"lone_carriage_return", "a = 1\rb = 2\n",
                      "brace.toml:1: expected the end of the line after the value, found a "
                      "carriage return without a line feed; put each key and table header on "
                      "its own line"},
        MalformedCase{"inline_table_across_lines", "point = { x = 1,\ny = 2 }\n",
                      "brace.toml:1: expected a key, found the end of the line; keys use "
                      "letters, digits, `_` and `-`, or quotes"}),
    [](const testing::TestParamInfo<MalformedCase>& param_info) {
        return std::string(param_info.param.name);
    });

TEST(TomlReader, ShortensLongTextQuotedInAnError) {
    const std::string text = "name = " + std::string(500, 'x') + "\n";

    EXPECT_EQ(parse_error(text), "brace.toml:1: invalid value `" + std::string(40, 'x') +
                                     "...`; put text in double quotes (\"...\")");
}

TEST(TomlReader, ShortensALongTableNameInADuplicateTableError) {
    const std::string table = std::string(500, 't');
    const std::string text = "[" + table + "]\n[" + table + "]\n";

    EXPECT_EQ(parse_error(text), "brace.toml:2: [" + std::string(40, 't') +
                                     "...] appears twice; merge the two tables into one");
}

TEST(TomlReader, ShortensALongTableNameInADuplicateKeyError) {
    const std::string table = std::string(500, 't');
    const std::string text = "[" + table + "]\na = 1\na = 2\n";

    EXPECT_EQ(parse_error(text), "brace.toml:3: `a` appears twice in [" + std::string(40, 't') +
                                     "...]; keep one of them");
}

TEST(TomlReader, RejectsArraysNestedTooDeeply) {
    const std::string text = "a = " + std::string(10000, '[') + std::string(10000, ']') + "\n";

    EXPECT_EQ(parse_error(text), "brace.toml:1: arrays and inline tables are nested too deeply");
}

TEST(TomlReader, AcceptsArraysNestedAFewLevels) {
    const auto document = parse("a = [[[[\"x\"]]]]\n");

    EXPECT_EQ(value_of(document, "", "a"), TomlValue::Data{RawValue{.text = R"([[[["x"]]]])"}});
}

TEST(TomlReader, ReportsTheErrorLineAfterAMultiLineArray) {
    EXPECT_EQ(parse_error("members = [\n  \"a\",\n]\nname = \"x\nb = 1\n"),
              "brace.toml:4: unterminated string; close it with `\"` on the same line");
}

TEST(TomlReader, ReportsLinesOfCrlfFiles) {
    EXPECT_EQ(parse_error("[workspace]\r\nname = \"a\"\r\nname = \"b\"\r\n"),
              "brace.toml:3: `name` appears twice in [workspace]; keep one of them");
}

TEST(TomlReader, ReadsTablesThatFollowAnArrayOfTables) {
    const auto document = parse(R"([[bin]]
name = "skipped"

[workspace]
name = "demo"
)");

    EXPECT_EQ(document.require_string("workspace", "name"), "demo");
}

TEST(TomlReader, ReadsAnEmptyTableHeaderAsATable) {
    const auto document = parse("[workspace]\n# nothing yet\n");

    EXPECT_TRUE(document.has_table("workspace"));
}

TEST(TomlReader, ReadsAKeyAfterACommentOnTheOpeningLineOfAnArray) {
    const auto document = parse("members = [ # first\n  \"a\" # only\n]\nnext = 1\n");

    EXPECT_EQ(document.require_string_array("", "members"), Strings{"a"});
    EXPECT_EQ(document.require_integer("", "next"), 1);
}

TEST(TomlReader, AcceptsTabsAroundKeysAndValues) {
    const auto document = parse("[workspace]\n\tname\t=\t\"demo\"\t# c\n");

    EXPECT_EQ(document.require_string("workspace", "name"), "demo");
}

TEST(TomlReader, DoesNotTakeMisplacedSeparatorsOrLeadingZerosForIntegers) {
    const auto document = parse("a = 1__0\nb = 2_\nc = 012\nd = 0x\n");

    EXPECT_THROW((void)document.require_integer("", "a"), brace::ManifestError);
    EXPECT_THROW((void)document.require_integer("", "b"), brace::ManifestError);
    EXPECT_THROW((void)document.require_integer("", "c"), brace::ManifestError);
    EXPECT_THROW((void)document.require_integer("", "d"), brace::ManifestError);
}

TEST(TomlReader, ReportsTheLineOfAWronglyTypedIntegerLikeValue) {
    const auto document = parse("[workspace]\nname = \"x\"\nstd = 2_0_\n");

    try {
        (void)document.require_integer("workspace", "std");
        FAIL() << "malformed integer accepted";
    } catch (const brace::ManifestError& error) {
        EXPECT_STREQ(error.what(), "brace.toml:3: `std` must be an integer");
    }
}

TEST(TomlReader, ReportsAnErrorFarDownTheFileAtItsLine) {
    std::string text = "[workspace]\n";
    for (int i = 0; i < 98; ++i) {
        text += (i % 2 == 0) ? "# comment\n" : "\n";
    }
    text += "name = \"x\n";

    EXPECT_EQ(parse_error(text),
              "brace.toml:100: unterminated string; close it with `\"` on the same line");
}

TEST(TomlReader, ReadsAHugeMultiLineArray) {
    std::string text = "[workspace]\nmembers = [\n";
    for (int i = 0; i < 20000; ++i) {
        text += "    \"libs/m" + std::to_string(i) + "\",\n";
    }
    text += "]\n";

    const auto document = parse(text);

    const Strings members = document.require_string_array("workspace", "members");
    ASSERT_EQ(members.size(), 20000U);
    EXPECT_EQ(members.back(), "libs/m19999");
    EXPECT_EQ(document.find("workspace", "members")->last_line, 20003U);
}

TEST(TomlReader, UsesTheGivenFileNameInErrors) {
    try {
        (void)brace::parse_toml("a = \n", "libs/core/brace.toml");
        FAIL() << "missing value accepted";
    } catch (const brace::ManifestError& error) {
        EXPECT_STREQ(error.what(),
                     "libs/core/brace.toml:1: expected a value, found the end of the line");
    }
}

INSTANTIATE_TEST_SUITE_P(
    TomlReaderMore, MalformedToml,
    testing::Values(
        MalformedCase{"empty_header", "a = 1\n[]\n",
                      "brace.toml:2: expected a key, found `]`; keys use letters, digits, `_` and "
                      "`-`, or quotes"},
        MalformedCase{"unterminated_array_at_end_of_file", "x = 1\nmembers = [\"a\"",
                      "brace.toml:2: unterminated array; close it with `]`"},
        MalformedCase{"backslash_at_end_of_line", "a = \"abc\\\nb = 1\n",
                      "brace.toml:1: unterminated string; close it with `\"` on the same line"},
        MalformedCase{"escape_beyond_unicode", R"(a = "\U00110000")",
                      "brace.toml:1: a `\\U` escape names a value that is not a Unicode "
                      "character"},
        MalformedCase{"short_long_unicode_escape", R"(a = "\U0001F60")",
                      "brace.toml:1: a `\\U` escape needs 8 hex digits"},
        MalformedCase{"array_with_empty_element", "a = [\"x\", , \"y\"]\n",
                      "brace.toml:1: expected a value, found `, \"y\"]`"},
        MalformedCase{"duplicate_quoted_and_bare_key",
                      "[workspace]\nname = \"a\"\n\"name\" = \"b\"\n",
                      "brace.toml:3: `name` appears twice in [workspace]; keep one of them"},
        MalformedCase{"duplicate_table_written_differently", "[workspace]\n[ \"workspace\" ]\n",
                      "brace.toml:2: [workspace] appears twice; merge the two tables into one"},
        MalformedCase{"invalid_utf8_on_a_crlf_line", "a = 1\r\nb = 2\r\n# \xFF\r\n",
                      "brace.toml:3: the file is not valid UTF-8; save it with UTF-8 encoding"},
        MalformedCase{"bare_word_value", "[package]\nkind = static\n",
                      "brace.toml:2: invalid value `static`; put text in double quotes "
                      "(\"...\")"}),
    [](const testing::TestParamInfo<MalformedCase>& param_info) {
        return std::string(param_info.param.name);
    });

TEST(TomlDocument, NamesAMissingRequiredKeyAndItsTable) {
    const auto document = parse("[workspace]\nversion = \"1\"\n");

    try {
        (void)document.require_string("workspace", "name");
        FAIL() << "missing key accepted";
    } catch (const brace::ManifestError& error) {
        EXPECT_STREQ(error.what(), "brace.toml: missing `name` in [workspace]");
    }
}

TEST(TomlDocument, NamesTheLineOfAValueWithTheWrongType) {
    const auto document = parse("[workspace]\nname = \"demo\"\nstd = \"20\"\n");

    try {
        (void)document.require_integer("workspace", "std");
        FAIL() << "string accepted as integer";
    } catch (const brace::ManifestError& error) {
        EXPECT_STREQ(error.what(), "brace.toml:3: `std` must be an integer");
    }
}

TEST(TomlDocument, RejectsAnArrayWithOtherValuesWhereStringsAreRequired) {
    const auto document = parse("[workspace]\nmembers = [\"a\", 2]\n");

    try {
        (void)document.require_string_array("workspace", "members");
        FAIL() << "mixed array accepted";
    } catch (const brace::ManifestError& error) {
        EXPECT_STREQ(error.what(), "brace.toml:2: `members` must be an array of strings");
    }
}

TEST(TomlDocument, RejectsAnOptionalStringKeyHoldingAnInteger) {
    const auto document = parse("[profile]\ndefault = 3\n");

    EXPECT_THROW((void)document.optional_string("profile", "default"), brace::ManifestError);
}

TEST(TomlDocument, ReturnsNothingForAbsentOptionalKeys) {
    const auto document = parse("[workspace]\nname = \"demo\"\n");

    EXPECT_EQ(document.optional_string("profile", "default"), std::nullopt);
    EXPECT_EQ(document.optional_integer("workspace", "std"), std::nullopt);
}

TEST(TomlDocument, ReturnsPresentOptionalKeys) {
    const auto document = parse("[workspace]\nstd = 23\n[profile]\ndefault = \"release\"\n");

    EXPECT_EQ(document.optional_string("profile", "default"), "release");
    EXPECT_EQ(document.optional_integer("workspace", "std"), 23);
}

std::string repeated(std::string_view text, int count) {
    std::string result;
    for (int i = 0; i < count; ++i) {
        result += text;
    }
    return result;
}

TEST(TomlReader, CutsALongNonAsciiTableNameAtACharacterBoundary) {
    // 30 two-byte characters then `x`: the 40-byte limit keeps exactly 20 characters.
    const std::string table = "\"" + repeated("\xc3\xa9", 30) + "x\"";
    const std::string text = "[" + table + "]\n[" + table + "]\n";

    const std::string message = parse_error(text);

    EXPECT_EQ(message, "brace.toml:2: [" + repeated("\xc3\xa9", 20) +
                           "...] appears twice; merge the two tables into one");
    EXPECT_TRUE(brace::is_valid_utf8(message));
}

TEST(TomlReader, CutsALongNonAsciiInvalidValueAtACharacterBoundary) {
    // Three-byte characters: 40 bytes would end inside the 14th, so 13 are kept.
    const std::string text = "name = " + repeated("\xe6\x97\xa5", 30) + "\n";

    EXPECT_EQ(parse_error(text), "brace.toml:1: invalid value `" + repeated("\xe6\x97\xa5", 13) +
                                     "...`; put text in double quotes (\"...\")");
}

TEST(TomlReader, CountsLinesPastTheRangeOfASixteenBitCounter) {
    const std::string text = std::string(70000, '\n') + "name = \"x\n";

    EXPECT_EQ(parse_error(text),
              "brace.toml:70001: unterminated string; close it with `\"` on the same line");
}

TEST(TomlReader, RecordsTheLineOfAValueFarDownTheFile) {
    const auto document = parse(std::string(70000, '\n') + "name = \"x\"\n");

    EXPECT_EQ(document.find("", "name")->first_line, 70001U);
}

TEST(DeclaresTable, FindsTheHeaderInTextThatDoesNotParse) {
    const std::string_view text = "name = \"unterminated\n[workspace]\nmembers = [\n";

    EXPECT_TRUE(brace::declares_table(text, "workspace"));
}

TEST(DeclaresTable, AcceptsSpacesQuotesACommentAndCrlf) {
    EXPECT_TRUE(brace::declares_table("\t[ workspace ]  # root\r\n", "workspace"));
    EXPECT_TRUE(brace::declares_table("[\"workspace\"]\n", "workspace"));
    EXPECT_TRUE(brace::declares_table("['workspace']", "workspace"));
    EXPECT_TRUE(brace::declares_table("\xEF\xBB\xBF[workspace]\n", "workspace"));
}

TEST(DeclaresTable, IgnoresOtherTablesAndLinesThatOnlyMentionIt) {
    EXPECT_FALSE(brace::declares_table("[package]\nname = \"workspace\"\n", "workspace"));
    EXPECT_FALSE(brace::declares_table("[workspace.extra]\n", "workspace"));
    EXPECT_FALSE(brace::declares_table("[[workspace]]\n", "workspace"));
    EXPECT_FALSE(brace::declares_table("# [workspace]\n", "workspace"));
    EXPECT_FALSE(brace::declares_table("[workspace] name = \"x\"\n", "workspace"));
    EXPECT_FALSE(brace::declares_table("[\"workspace']\n", "workspace"));
}

} // namespace
