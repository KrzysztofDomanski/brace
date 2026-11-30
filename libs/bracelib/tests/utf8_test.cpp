#include "bracelib/errors.hpp"
#include "bracelib/utf8.hpp"
#include "support/temp_dir.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

// The message of the brace::Error `action` throws, or a description of what happened instead.
template <typename Action>
std::string error_from(Action action) {
    try {
        action();
    } catch (const brace::Error& error) {
        return error.what();
    } catch (const std::exception& error) {
        return std::string("non-brace exception: ") + error.what();
    }
    return "no exception";
}

// Polish letters, two CJK characters and U+1F600: two-, three- and four-byte sequences.
const std::string non_ascii_name = "za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87-\xe6\x97\xa5\xe6\x9c\xac-"
                                   "\xf0\x9f\x98\x80";

TEST(Utf8Path, RoundTripsANonAsciiName) {
    const std::filesystem::path path = brace::path_from_utf8(non_ascii_name);

    EXPECT_EQ(brace::utf8_from_path(path), non_ascii_name);
}

TEST(Utf8Path, KeepsNonAsciiNamesOnDisk) {
    const brace::TempDir temp;
    const std::filesystem::path file = temp.path() / brace::path_from_utf8(non_ascii_name);

    std::ofstream{file} << "x";

    ASSERT_TRUE(std::filesystem::exists(file));
    const std::filesystem::path listed = std::filesystem::directory_iterator{temp.path()}->path();
    EXPECT_EQ(brace::utf8_from_path(listed.filename()), non_ascii_name);
}

TEST(Utf8Path, RoundTripsAnEmptyString) {
    EXPECT_EQ(brace::utf8_from_path(brace::path_from_utf8("")), "");
}

class InvalidUtf8 : public testing::TestWithParam<std::string> {};

TEST_P(InvalidUtf8, IsRejectedWithError) {
    EXPECT_THROW((void)brace::path_from_utf8(GetParam()), brace::Error);
}

INSTANTIATE_TEST_SUITE_P(Utf8Path, InvalidUtf8,
                         testing::Values("\x80",                 // continuation byte without a lead
                                         "a\xc3",                // truncated two-byte sequence
                                         "\xe6\x97",             // truncated three-byte sequence
                                         "\xc0\xaf",             // overlong '/'
                                         "\xe0\x80\xaf",         // overlong '/' in three bytes
                                         "\xed\xa0\x80",         // UTF-16 surrogate U+D800
                                         "\xf4\x90\x80\x80",     // above U+10FFFF
                                         "\xff",                 // never valid
                                         "\xc3\x28",             // lead byte followed by ASCII
                                         "\xc1\xbf",             // overlong two-byte form
                                         "\xf0\x80\x80\xaf",     // overlong '/' in four bytes
                                         "\xed\xbf\xbf",         // UTF-16 surrogate U+DFFF
                                         "\xf8\x88\x80\x80\x80", // five-byte form
                                         "\xfe",                 // never valid
                                         "ok\xe6\x97\xa5\x80",   // stray continuation
                                         std::string("libs/a\0b", 8))); // embedded NUL

TEST(Utf8Path, AcceptsTheLargestCodePoint) {
    EXPECT_NO_THROW((void)brace::path_from_utf8("\xf4\x8f\xbf\xbf"));
}

TEST(GenericUtf8FromPath, UsesForwardSlashes) {
    const std::filesystem::path path =
        brace::path_from_utf8("libs") / brace::path_from_utf8("caf\xc3\xa9");

    EXPECT_EQ(brace::generic_utf8_from_path(path), "libs/caf\xc3\xa9");
}

TEST(Utf8Path, AcceptsCodePointsAroundTheSurrogateRange) {
    EXPECT_NO_THROW((void)brace::path_from_utf8("\xed\x9f\xbf")); // U+D7FF
    EXPECT_NO_THROW((void)brace::path_from_utf8("\xee\x80\x80")); // U+E000
}

TEST(Utf8Path, RoundTripsANonAsciiPathWithFolders) {
    const std::string text = "zaj\xc4\x85"
                             "c/\xe6\x97\xa5\xe6\x9c\xac/caf\xc3\xa9.txt";

    const std::filesystem::path path = brace::path_from_utf8(text);

    EXPECT_EQ(brace::generic_utf8_from_path(path), text);
    EXPECT_EQ(brace::utf8_from_path(path.filename()), "caf\xc3\xa9.txt");
}

TEST(Utf8Path, ReportsInvalidUtf8WithAOneLineMessage) {
    try {
        (void)brace::path_from_utf8("\xff");
        FAIL() << "invalid UTF-8 accepted";
    } catch (const brace::Error& error) {
        EXPECT_STREQ(error.what(),
                     "a path is not valid UTF-8; use only UTF-8 file and folder names");
    }
}

TEST(Utf8Path, ReportsAnEmbeddedNulWithAOneLineMessage) {
    try {
        (void)brace::path_from_utf8(std::string("a\0b", 3));
        FAIL() << "embedded NUL accepted";
    } catch (const brace::Error& error) {
        EXPECT_STREQ(error.what(), "a path contains a NUL character; remove it");
    }
}

TEST(Utf8Path, RoundTripsALongNonAsciiName) {
    std::string text;
    for (int i = 0; i < 10000; ++i) {
        text += "\xc5\xbc";
    }

    EXPECT_EQ(brace::utf8_from_path(brace::path_from_utf8(text)), text);
}

TEST(Utf8FromPath, ReportsANameThatIsNotUnicodeOnlyAsError) {
    // An unpaired UTF-16 surrogate: Windows file names can hold one, UTF-8 cannot.
    if constexpr (sizeof(wchar_t) != 2) {
        GTEST_SKIP() << "only UTF-16 paths (Windows) can hold an unpaired surrogate";
    }
    const std::filesystem::path path{std::wstring{L'a', static_cast<wchar_t>(0xD800)}};

    EXPECT_EQ(error_from([&] { (void)brace::utf8_from_path(path); }),
              "a file or folder name is not valid Unicode; rename it");
    EXPECT_EQ(error_from([&] { (void)brace::generic_utf8_from_path(path); }),
              "a file or folder name is not valid Unicode; rename it");
}

TEST(EscapeForTerminal, KeepsPrintableAndNonAsciiText) {
    const std::string text = "cmake -S \"my app\" caf\xc3\xa9 \xf0\x9f\x98\x80";

    EXPECT_EQ(brace::escape_for_terminal(text), text);
}

TEST(EscapeForTerminal, ShowsNewlineCarriageReturnAndTabAsShortEscapes) {
    EXPECT_EQ(brace::escape_for_terminal("a\nb\rc\td"), R"(a\nb\rc\td)");
}

TEST(EscapeForTerminal, ShowsOtherC0ControlsAndDeleteAsHex) {
    EXPECT_EQ(brace::escape_for_terminal(std::string("\0\x07\x1b[31m\x1f\x7f", 9)),
              R"(\x00\x07\x1b[31m\x1f\x7f)");
}

TEST(EscapeForTerminal, ShowsC1ControlsAsTheHexOfTheirBytes) {
    // U+009B is the one-character form of ESC [ (CSI); U+00A0 is the first character after C1.
    EXPECT_EQ(brace::escape_for_terminal("\xc2\x80\xc2\x9b"
                                         "2J\xc2\x9f\xc2\xa0"),
              R"(\xc2\x80\xc2\x9b2J\xc2\x9f)"
              "\xc2\xa0");
}

TEST(EscapeForTerminal, ShowsInvalidUtf8BytesAsHex) {
    EXPECT_EQ(brace::escape_for_terminal("a\xff\xc3(\xed\xa0\x80"), R"(a\xff\xc3(\xed\xa0\x80)");
}

TEST(EscapeForTerminal, ReturnsAnEmptyStringForEmptyText) {
    EXPECT_EQ(brace::escape_for_terminal(""), "");
}

TEST(EscapeForTerminal, KeepsTheCharactersNextToTheControlRanges) {
    EXPECT_EQ(brace::escape_for_terminal(" ~\x1f"), R"( ~\x1f)");
}

TEST(EscapeForTerminal, ShowsAnOverlongNulAsHex) {
    // C0 80 is the overlong two-byte form of NUL; some decoders turn it into a real NUL.
    EXPECT_EQ(brace::escape_for_terminal("a\xc0\x80"
                                         "b"),
              R"(a\xc0\x80b)");
}

TEST(EscapeForTerminal, ShowsASequenceCutShortAtTheEndAsHex) {
    EXPECT_EQ(brace::escape_for_terminal("ok\xe6\x97"), R"(ok\xe6\x97)");
}

TEST(EscapeForTerminal, ShowsAnEightBitCsiByteAsHex) {
    // A lone 0x9B byte is CSI on terminals that read 8-bit controls.
    EXPECT_EQ(brace::escape_for_terminal("\x9b"
                                         "2J"),
              R"(\x9b2J)");
}

TEST(Utf8Path, RejectsAPathThatIsOnlyANul) {
    EXPECT_EQ(error_from([] { (void)brace::path_from_utf8(std::string("\0", 1)); }),
              "a path contains a NUL character; remove it");
}

TEST(QuotedExcerpt, QuotesShortTextWhole) {
    EXPECT_EQ(brace::quoted_excerpt("libs/core", 9), "`libs/core`");
}

TEST(QuotedExcerpt, CutsLongTextAndMarksTheCut) {
    EXPECT_EQ(brace::quoted_excerpt("libs/core", 4), "`libs...`");
}

TEST(QuotedExcerpt, QuotesEmptyText) {
    EXPECT_EQ(brace::quoted_excerpt("", 4), "``");
}

TEST(QuotedExcerpt, NeverCutsInsideAMultiByteCharacter) {
    // Three bytes of "a", then U+65E5 (three bytes): the limit falls after its first byte.
    const std::string text = "aaa\xe6\x97\xa5z";

    EXPECT_EQ(brace::quoted_excerpt(text, 4), "`aaa...`");
    EXPECT_EQ(brace::quoted_excerpt(text, 5), "`aaa...`");
    EXPECT_EQ(brace::quoted_excerpt(text, 6), "`aaa\xe6\x97\xa5...`");
}

TEST(QuotedExcerpt, KeepsEveryCutOfMixedTextValidUtf8) {
    for (std::size_t limit = 0; limit <= non_ascii_name.size(); ++limit) {
        EXPECT_TRUE(brace::is_valid_utf8(brace::quoted_excerpt(non_ascii_name, limit)))
            << "limit " << limit;
    }
}

TEST(ShortenUtf8, LeavesTextThatFitsUnchanged) {
    EXPECT_EQ(brace::shorten_utf8("core", 4), "core");
}

TEST(ShortenUtf8, KeepsAFourByteCharacterOnlyWhenItFits) {
    const std::string text = "\xf0\x9f\x98\x80\xf0\x9f\x98\x80";

    EXPECT_EQ(brace::shorten_utf8(text, 7), "\xf0\x9f\x98\x80...");
    EXPECT_EQ(brace::shorten_utf8(text, 3), "...");
}

TEST(CommaSeparated, JoinsTheItemsWithACommaAndASpace) {
    EXPECT_EQ(brace::comma_separated({"core", "server", "cli"}), "core, server, cli");
}

TEST(CommaSeparated, GivesOneItemAloneAndNoItemsAsEmptyText) {
    EXPECT_EQ(brace::comma_separated({"core"}), "core");
    EXPECT_EQ(brace::comma_separated({}), "");
}

TEST(LowerAscii, LowersOnlyAsciiLetters) {
    EXPECT_EQ(brace::lower_ascii("Core-LIB_9 \xc3\x84"), "core-lib_9 \xc3\x84");
}

TEST(LowerAscii, LeavesTheCharactersNextToTheLetterRangesAlone) {
    EXPECT_EQ(brace::lower_ascii("@[`{"), "@[`{");
}

TEST(IsAsciiControl, CoversC0AndDeleteOnly) {
    EXPECT_TRUE(brace::is_ascii_control('\0'));
    EXPECT_TRUE(brace::is_ascii_control('\t'));
    EXPECT_TRUE(brace::is_ascii_control('\x1f'));
    EXPECT_TRUE(brace::is_ascii_control('\x7f'));
    EXPECT_FALSE(brace::is_ascii_control(' '));
    EXPECT_FALSE(brace::is_ascii_control('~'));
    EXPECT_FALSE(brace::is_ascii_control('\xc2'));
}

} // namespace
