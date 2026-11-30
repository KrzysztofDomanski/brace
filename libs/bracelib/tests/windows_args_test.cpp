#include "bracelib/windows_args.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

struct QuotingCase {
    std::string_view description;
    std::string_view argument;
    std::string_view expected;
};

// Expected values follow the MSVCRT rules: 2n backslashes before a quote read back as n
// backslashes, 2n+1 backslashes before a quote as n backslashes and a literal quote, and
// backslashes anywhere else as themselves.
constexpr std::array quoting_cases{
    QuotingCase{"plain word stays bare", "build", "build"},
    QuotingCase{"empty argument is an empty quoted pair", "", R"("")"},
    QuotingCase{"space is quoted", "my project", R"("my project")"},
    QuotingCase{"tab is quoted", "a\tb", "\"a\tb\""},
    QuotingCase{"newline is quoted", "a\nb", "\"a\nb\""},
    QuotingCase{"vertical tab is quoted", "a\vb", "\"a\vb\""},
    QuotingCase{"carriage return is quoted", "a\rb", "\"a\rb\""},
    QuotingCase{"lone quote is escaped", R"(")", R"("\"")"},
    QuotingCase{"embedded quotes are escaped", R"(say "hi")", R"("say \"hi\"")"},
    QuotingCase{"backslashes without a quote stay bare", R"(C:\work\x)", R"(C:\work\x)"},
    QuotingCase{"trailing backslash without spaces stays bare", R"(C:\work\)", R"(C:\work\)"},
    QuotingCase{"backslashes inside quotes stay single", R"(C:\my work\x)", R"("C:\my work\x")"},
    QuotingCase{"trailing backslash is doubled before the closing quote", R"(C:\my work\)",
                R"("C:\my work\\")"},
    QuotingCase{"trailing backslashes are all doubled", R"(a b\\)", R"("a b\\\\")"},
    QuotingCase{"backslash before a quote is doubled and the quote escaped", R"(a\"b)",
                R"("a\\\"b")"},
    QuotingCase{"two backslashes before a quote become five", R"(a\\"b)", R"("a\\\\\"b")"},
    QuotingCase{"UNC path with a space keeps its leading backslashes", R"(\\server\my share)",
                R"("\\server\my share")"},
    QuotingCase{"non-ASCII text stays bare", "za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87",
                "za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87"},
};

TEST(QuoteWindowsArgument, FollowsMsvcrtRules) {
    for (const QuotingCase& test_case : quoting_cases) {
        SCOPED_TRACE(test_case.description);

        const std::string quoted = brace::quote_windows_argument(test_case.argument);

        EXPECT_EQ(quoted, test_case.expected);
    }
}

TEST(JoinWindowsCommandLine, QuotesEachArgumentAndJoinsWithSpaces) {
    const std::vector<std::string> arguments{
        R"(C:\Program Files\CMake\bin\cmake.exe)", "-E", "echo", "two words", "", R"(back\)"};

    // Outside EXPECT_EQ: MSVC misreads a raw string holding quotes inside a macro argument.
    const std::string expected =
        R"("C:\Program Files\CMake\bin\cmake.exe" -E echo "two words" "" back\)";

    const std::string line = brace::join_windows_command_line(arguments);

    EXPECT_EQ(line, expected);
}

// Splits a command line the way the MSVCRT startup code (2008 and later) does, so the tests can
// check that what join_windows_command_line builds reads back as the same arguments.
std::vector<std::string> msvcrt_split(std::string_view line) {
    std::vector<std::string> arguments;
    std::size_t i = 0;
    for (;;) {
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) {
            ++i;
        }
        if (i == line.size()) {
            return arguments;
        }
        std::string argument;
        bool in_quotes = false;
        while (i < line.size() && (in_quotes || (line[i] != ' ' && line[i] != '\t'))) {
            std::size_t backslashes = 0;
            while (i < line.size() && line[i] == '\\') {
                ++backslashes;
                ++i;
            }
            if (i < line.size() && line[i] == '"') {
                argument.append(backslashes / 2, '\\');
                if (backslashes % 2 == 1) {
                    argument += '"';
                } else if (in_quotes && i + 1 < line.size() && line[i + 1] == '"') {
                    argument += '"';
                    ++i;
                } else {
                    in_quotes = !in_quotes;
                }
                ++i;
            } else {
                argument.append(backslashes, '\\');
                if (i < line.size() && (in_quotes || (line[i] != ' ' && line[i] != '\t'))) {
                    argument += line[i];
                    ++i;
                }
            }
        }
        arguments.push_back(std::move(argument));
    }
}

TEST(JoinWindowsCommandLine, ReadsBackAsTheSameArgumentsForTheTableCases) {
    std::vector<std::string> arguments{"C:/tools/app.exe"};
    for (const QuotingCase& test_case : quoting_cases) {
        arguments.emplace_back(test_case.argument);
    }

    const std::vector<std::string> parsed =
        msvcrt_split(brace::join_windows_command_line(arguments));

    EXPECT_EQ(parsed, arguments);
}

// Random arguments built from the characters the quoting rules care about. The seed is fixed so
// a failure repeats.
TEST(JoinWindowsCommandLine, ReadsBackAsTheSameArgumentsForRandomArguments) {
    constexpr std::string_view alphabet = "a \t\"\\\n";
    constexpr int rounds = 5000;
    constexpr std::size_t max_arguments = 4;
    constexpr std::size_t max_length = 8;
    std::mt19937 generator(20261130U);
    std::uniform_int_distribution<std::size_t> pick_char(0, alphabet.size() - 1);
    std::uniform_int_distribution<std::size_t> pick_count(1, max_arguments);
    std::uniform_int_distribution<std::size_t> pick_length(0, max_length);

    for (int round = 0; round < rounds; ++round) {
        std::vector<std::string> arguments{"app.exe"};
        const std::size_t count = pick_count(generator);
        for (std::size_t a = 0; a < count; ++a) {
            std::string argument;
            const std::size_t length = pick_length(generator);
            for (std::size_t c = 0; c < length; ++c) {
                argument += alphabet[pick_char(generator)];
            }
            arguments.push_back(std::move(argument));
        }

        const std::string line = brace::join_windows_command_line(arguments);

        ASSERT_EQ(msvcrt_split(line), arguments) << "command line: " << line;
    }
}

TEST(NeedsWindowsQuotes, IsTrueExactlyWhenQuoteWindowsArgumentAddsQuotes) {
    for (int code = 1; code < 128; ++code) {
        const std::string argument = std::string("a") + static_cast<char>(code) + "b";

        EXPECT_EQ(brace::needs_windows_quotes(argument),
                  brace::quote_windows_argument(argument) != argument)
            << "character code " << code;
    }
    EXPECT_TRUE(brace::needs_windows_quotes(""));
    EXPECT_FALSE(brace::needs_windows_quotes(R"(C:\work\x)"));
}

TEST(JoinWindowsCommandLine, IsEmptyForNoArguments) {
    EXPECT_EQ(brace::join_windows_command_line({}), "");
}

} // namespace
