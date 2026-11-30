#include "bracelib/errors.hpp"
#include "bracelib/names.hpp"

#include <gtest/gtest.h>

#include <string>
#include <string_view>

namespace {

std::string validation_message(std::string_view name) {
    try {
        brace::validate_name(name, "member name");
    } catch (const brace::UsageError& error) {
        return error.what();
    }
    return "accepted";
}

class RejectedName : public testing::TestWithParam<std::string> {};

TEST_P(RejectedName, ThrowsUsageError) {
    EXPECT_THROW(brace::validate_name(GetParam(), "member name"), brace::UsageError);
}

INSTANTIATE_TEST_SUITE_P(NameRules, RejectedName,
                         testing::Values("1abc", "class", "a b", "../x", "test", "all", "install",
                                         "clean", "package", "help", "std", "a__b", "a--b", "a-_b",
                                         "gtest", "gtest_main", "gmock", "gmock_main",
                                         "package_source", "edit_cache", "rebuild_cache",
                                         "list_install_components", "ALL_BUILD", "ZERO_CHECK",
                                         "RUN_TESTS", "INSTALL", "PACKAGE", "Test", "Nightly",
                                         "ExperimentalBuild", "NightlyMemoryCheck", "co_await",
                                         "and", "char8_t", "", "-abc", "_abc", "a.b", "a/b", "a\\b",
                                         "caf\xc3\xa9", std::string(65, 'a'), "main"));

class AcceptedName : public testing::TestWithParam<std::string> {};

TEST_P(AcceptedName, DoesNotThrow) {
    EXPECT_NO_THROW(brace::validate_name(GetParam(), "member name"));
}

INSTANTIATE_TEST_SUITE_P(NameRules, AcceptedName,
                         testing::Values("my-app", "a", "A1", "core_lib", "my-app_2", "tests",
                                         "classic", "standard", "nightly-build", "gtest-extras",
                                         "mainframe", "main-app", "console", "auxiliary", "com10",
                                         "lpt", "nullable", std::string(64, 'a')));

TEST(ValidateName, NamesTheValueAndTheRuleForABadCharacter) {
    EXPECT_EQ(validation_message("a b"), "member name `a b` is not valid; start with a letter "
                                         "and use only letters, digits, `_` and `-`");
}

TEST(ValidateName, ReportsTheLengthOfALongNameAndEchoesOnlyItsStart) {
    EXPECT_EQ(validation_message(std::string(65, 'a')),
              "member name `" + std::string(64, 'a') +
                  "...` is 65 characters long; use at most 64");
}

TEST(ValidateName, ExplainsWhyDoubleUnderscoresAreRejected) {
    EXPECT_EQ(validation_message("my--app"),
              "member name `my--app` becomes the C++ identifier `my__app`, and C++ reserves "
              "names containing `__`; use single separators");
}

TEST(ValidateName, SaysAKeywordIsReservedInCpp) {
    EXPECT_EQ(validation_message("class"),
              "member name `class` is reserved in C++; choose another name");
}

TEST(ValidateName, ShowsTheIdentifierWhenAHyphenHidesAKeyword) {
    EXPECT_EQ(validation_message("static-cast"),
              "member name `static-cast` is reserved in C++ (as `static_cast`); choose another "
              "name");
}

TEST(ValidateName, ExplainsWhyMainIsRejected) {
    EXPECT_EQ(validation_message("main"),
              "member name `main` would become a namespace that clashes with the `main` function; "
              "choose another name");
}

TEST(ValidateName, SaysADeviceNameIsReservedOnWindows) {
    EXPECT_EQ(validation_message("aux"),
              "member name `aux` is a reserved device name on Windows; choose another name");
}

// Windows reserves these in any case, and COM0 and LPT0 as well as 1 to 9.
class WindowsDeviceName : public testing::TestWithParam<std::string> {};

TEST_P(WindowsDeviceName, ThrowsUsageError) {
    EXPECT_THROW(brace::validate_name(GetParam(), "member name"), brace::UsageError);
}

INSTANTIATE_TEST_SUITE_P(NameRules, WindowsDeviceName,
                         testing::Values("con", "CON", "prn", "Prn", "aux", "Aux", "nul", "NUL",
                                         "com0", "com1", "COM9", "lpt0", "lpt1", "Lpt9"));

TEST(ValidateName, SaysAReservedTargetBelongsToCMakeOrGoogleTest) {
    EXPECT_EQ(validation_message("install"),
              "member name `install` is a target name CMake or GoogleTest already uses; choose "
              "another name");
}

TEST(ValidateName, UsesTheCallersWordingForAnEmptyName) {
    try {
        brace::validate_name("", "workspace name");
        FAIL() << "empty name accepted";
    } catch (const brace::UsageError& error) {
        EXPECT_STREQ(error.what(), "workspace name must not be empty");
    }
}

TEST(CppIdentifier, ReplacesHyphensWithUnderscores) {
    EXPECT_EQ(brace::cpp_identifier("my-app"), "my_app");
    EXPECT_EQ(brace::cpp_identifier("a-b-c"), "a_b_c");
}

TEST(CppIdentifier, KeepsANameWithoutHyphens) {
    EXPECT_EQ(brace::cpp_identifier("Core_2"), "Core_2");
}

TEST(MacroPrefix, UpperCasesTheIdentifier) {
    EXPECT_EQ(brace::macro_prefix("my-app"), "MY_APP");
    EXPECT_EQ(brace::macro_prefix("Core2-x"), "CORE2_X");
}

// Design D3: target collisions are compared without regard to case, since Windows and macOS
// file systems ignore it.
class ReservedTargetInAnyCase : public testing::TestWithParam<std::string> {};

TEST_P(ReservedTargetInAnyCase, ThrowsUsageError) {
    EXPECT_THROW(brace::validate_name(GetParam(), "member name"), brace::UsageError);
}

INSTANTIATE_TEST_SUITE_P(NameRules, ReservedTargetInAnyCase,
                         testing::Values("TEST", "All", "Install", "CLEAN", "Package", "HELP",
                                         "GTest", "Gtest_Main", "GMOCK", "gMock_main",
                                         "Package_Source", "EDIT_CACHE", "Rebuild_Cache",
                                         "List_Install_Components", "all_build", "Zero_Check",
                                         "run_tests"));

// Keywords are checked on the C++ identifier, so a hyphen does not hide one.
class KeywordAfterHyphenConversion : public testing::TestWithParam<std::string> {};

TEST_P(KeywordAfterHyphenConversion, ThrowsUsageError) {
    EXPECT_THROW(brace::validate_name(GetParam(), "member name"), brace::UsageError);
}

INSTANTIATE_TEST_SUITE_P(NameRules, KeywordAfterHyphenConversion,
                         testing::Values("static-assert", "and-eq", "co-await", "thread-local",
                                         "dynamic-cast", "char8-t"));

class RejectedControlOrSpace : public testing::TestWithParam<std::string> {};

TEST_P(RejectedControlOrSpace, ThrowsUsageError) {
    EXPECT_THROW(brace::validate_name(GetParam(), "member name"), brace::UsageError);
}

INSTANTIATE_TEST_SUITE_P(NameRules, RejectedControlOrSpace,
                         testing::Values("abc ", " abc", "a\tb", "a\nb", std::string("a\0b", 3),
                                         "a+b", "a:b", "a*b", "a@b", "."));

TEST(ValidateName, AcceptsA64CharacterNameWithDigitsAndSeparators) {
    const std::string name = "a" + std::string(31, '1') + "-" + std::string(29, 'b') + "_c";

    ASSERT_EQ(name.size(), 64U);
    EXPECT_NO_THROW(brace::validate_name(name, "member name"));
}

TEST(ValidateName, RejectsAHugeNameWithTheLengthMessage) {
    const std::string name(100000, 'a');

    const std::string message = validation_message(name);

    EXPECT_NE(message.find("is 100000 characters long; use at most 64"), std::string::npos);
}

// A trailing separator would give targets such as `abc__tests`, which C++ and D3 reserve.
TEST(ValidateName, RejectsATrailingHyphenOrUnderscore) {
    EXPECT_EQ(validation_message("abc-"),
              "member name `abc-` ends with `-`; end it with a letter or digit");
    EXPECT_EQ(validation_message("abc_"),
              "member name `abc_` ends with `_`; end it with a letter or digit");
}

TEST(ValidateName, TreatsKeywordsCaseSensitivelyLikeCpp) {
    EXPECT_NO_THROW(brace::validate_name("Class", "member name"));
    EXPECT_NO_THROW(brace::validate_name("Int", "member name"));
}

TEST(ValidateName, AcceptsNamesThatOnlyContainAReservedWord) {
    EXPECT_NO_THROW(brace::validate_name("testing", "member name"));
    EXPECT_NO_THROW(brace::validate_name("my-test", "member name"));
    EXPECT_NO_THROW(brace::validate_name("std-ext", "member name"));
    EXPECT_NO_THROW(brace::validate_name("installer", "member name"));
}

TEST(ValidateName, UsesTheCallersWordingInEveryMessage) {
    try {
        brace::validate_name("1abc", "workspace name");
        FAIL() << "1abc accepted";
    } catch (const brace::UsageError& error) {
        EXPECT_EQ(std::string(error.what()).rfind("workspace name `1abc` ", 0), 0U);
    }
}

TEST(CppIdentifier, ReturnsAnEmptyStringForAnEmptyName) {
    EXPECT_EQ(brace::cpp_identifier(""), "");
}

TEST(MacroPrefix, KeepsDigitsAndUnderscores) {
    EXPECT_EQ(brace::macro_prefix("v2_core-io"), "V2_CORE_IO");
}

TEST(ValidateName, RejectsMainOnlyInLowerCase) {
    // C++ is case-sensitive, so `namespace Main` does not clash with `int main()`.
    EXPECT_THROW(brace::validate_name("main", "member name"), brace::UsageError);
    EXPECT_NO_THROW(brace::validate_name("Main", "member name"));
    EXPECT_NO_THROW(brace::validate_name("MAIN", "member name"));
}

TEST(ValidateName, AcceptsDeviceNamesWithMoreCharacters) {
    EXPECT_NO_THROW(brace::validate_name("con1", "member name"));
    EXPECT_NO_THROW(brace::validate_name("nul-x", "member name"));
    EXPECT_NO_THROW(brace::validate_name("com", "member name"));
    EXPECT_NO_THROW(brace::validate_name("auxx", "member name"));
}

TEST(ValidateName, SaysADeviceNameIsReservedInTheCaseTyped) {
    EXPECT_EQ(validation_message("LPT1"),
              "member name `LPT1` is a reserved device name on Windows; choose another name");
}

TEST(ValidateName, EchoesAnInvalidNameOfExactlyTheLimitInFull) {
    const std::string name = std::string(63, 'a') + "!";

    EXPECT_EQ(validation_message(name),
              "member name `" + name +
                  "` is not valid; start with a letter and use only letters, digits, `_` and `-`");
}

TEST(ValidateName, TruncatesAHugeRejectedNameInTheMessage) {
    const std::string name(100000, 'a');

    EXPECT_EQ(validation_message(name), "member name `" + std::string(64, 'a') +
                                            "...` is 100000 characters long; use at most 64");
}

TEST(ValidateName, RejectsASingleSeparatorAfterALetter) {
    EXPECT_THROW(brace::validate_name("a-", "member name"), brace::UsageError);
    EXPECT_THROW(brace::validate_name("a_", "member name"), brace::UsageError);
}

TEST(IsPresetName, AcceptsAsciiLettersDigitsUnderscoresAndHyphens) {
    for (const char* name : {"dev", "asan", "my-preset_2", "0", "_", "-", "Release"}) {
        EXPECT_TRUE(brace::is_preset_name(name)) << name;
    }
}

TEST(IsPresetName, RejectsAnythingThatCouldLeaveTheBuildFolder) {
    for (const char* name : {"", ".", "..", "a/b", "a\\b", "../x", "a.b", "a b", "C:", "dev\n",
                             "\xC3\xA9", "nul.txt"}) {
        EXPECT_FALSE(brace::is_preset_name(name)) << name;
    }
}

TEST(IsPresetName, RejectsANameWithANulByte) {
    EXPECT_FALSE(brace::is_preset_name(std::string_view("dev\0x", 5)));
}

TEST(IsWindowsDeviceName, MatchesEveryFormWindowsOpensAsADevice) {
    for (const char* name : {"nul", "NUL", "Nul", "nul.txt", "NUL .txt", "nul  ", "con.tar.gz",
                             "prn", "aux", "CONIN$", "conout$.log", "com0", "COM9", "lpt1",
                             "LPT9.x", "COM\xC2\xB9", "lpt\xC2\xB2", "LPT\xC2\xB3.log"}) {
        EXPECT_TRUE(brace::is_windows_device_name(name)) << name;
    }
}

TEST(IsWindowsDeviceName, IgnoresNamesThatOnlyStartOrEndLikeADevice) {
    for (const char* name : {"", "nully", "console", "com", "lpt", "com10", "comx", "conin",
                             "conout", "xnul", ".nul", "auxiliary", "COM\xE2\x81\xB4", "nul-x"}) {
        EXPECT_FALSE(brace::is_windows_device_name(name)) << name;
    }
}

// The device rule now lives beside validate_name, so a member name it accepts or refuses must
// not depend on which module asks.
TEST(ValidateName, RefusesExactlyTheMemberNamesTheDeviceRuleMatches) {
    for (const char* name : {"nul", "COM1", "lpt0", "aux"}) {
        EXPECT_TRUE(brace::is_windows_device_name(name)) << name;
        EXPECT_NE(validation_message(name), "accepted") << name;
    }
    for (const char* name : {"nully", "com10", "console", "conin"}) {
        EXPECT_FALSE(brace::is_windows_device_name(name)) << name;
        EXPECT_EQ(validation_message(name), "accepted") << name;
    }
}

} // namespace
