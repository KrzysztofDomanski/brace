#include "brace/cli.hpp"
#include "bracelib/console.hpp"
#include "bracelib/member.hpp"
#include "bracelib/requests.hpp"
#include "bracelib/utf8.hpp"
#include "bracelib/version.hpp"

#include <gtest/gtest.h>

#include <array>
#include <filesystem>
#include <fstream>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

namespace {

using brace::cli::ParseOutcome;

struct CliResult {
    int exit_code;
    std::string out;
    std::string err;
};

CliResult run_cli(const std::vector<std::string>& args) {
    std::ostringstream out;
    std::ostringstream err;
    const int code = brace::cli::run(args, out, err);
    return {.exit_code = code, .out = out.str(), .err = err.str()};
}

// Parses without running anything, keeping what was printed.
struct Parsed {
    ParseOutcome outcome;
    std::string out;
    std::string err;
};

Parsed parse(const std::vector<std::string>& args) {
    std::ostringstream out;
    std::ostringstream err;
    brace::Console console(out, err, false, false);
    ParseOutcome outcome = brace::cli::parse_command_line(args, out, console);
    return {.outcome = std::move(outcome), .out = out.str(), .err = err.str()};
}

template <typename RequestType>
RequestType parsed_request(const std::vector<std::string>& args) {
    const Parsed parsed = parse(args);
    EXPECT_TRUE(parsed.outcome.invocation.has_value()) << parsed.err;
    if (!parsed.outcome.invocation) {
        return {};
    }
    const auto* request = std::get_if<RequestType>(&parsed.outcome.invocation->request);
    EXPECT_NE(request, nullptr);
    return request == nullptr ? RequestType{} : *request;
}

constexpr std::array all_commands{"new",      "init",  "add",      "build", "run",  "test",
                                  "valgrind", "check", "coverage", "fmt",   "lint", "clean"};

bool is_single_error_line(const std::string& text) {
    return text.starts_with("error: ") && text.find('\n') == text.size() - 1;
}

TEST(Cli, VersionFlagPrintsBraceAndTheVersion) {
    const CliResult result = run_cli({"--version"});

    EXPECT_EQ(result.exit_code, 0);
    EXPECT_EQ(result.out, "brace " + std::string(brace::version()) + "\n");
}

TEST(Cli, HelpListsEveryCommand) {
    const CliResult result = run_cli({"--help"});

    EXPECT_EQ(result.exit_code, 0);
    for (const std::string_view command : all_commands) {
        EXPECT_NE(result.out.find("  " + std::string(command) + " "), std::string::npos) << command;
    }
    EXPECT_NE(result.out.find("--dry-run"), std::string::npos);
    EXPECT_NE(result.out.find("--quiet"), std::string::npos);
}

TEST(Cli, HelpDescribesVersionLikeHelpAndPointsToCommandHelp) {
    const CliResult result = run_cli({"--help"});

    EXPECT_NE(result.out.find("--version           Print the version and exit"), std::string::npos)
        << result.out;
    EXPECT_NE(result.out.find("Run `brace <command> --help` for its options and an example."),
              std::string::npos)
        << result.out;
}

TEST(Cli, NoCommandPrintsHelp) {
    const CliResult result = run_cli({});

    EXPECT_EQ(result.exit_code, 0);
    EXPECT_NE(result.out.find("\nCOMMANDS:\n"), std::string::npos) << result.out;
}

TEST(Cli, EachCommandHelpShowsAnExample) {
    for (const std::string_view command : all_commands) {
        const CliResult result = run_cli({std::string(command), "--help"});

        EXPECT_EQ(result.exit_code, 0) << command;
        EXPECT_NE(result.out.find("Example: brace " + std::string(command)), std::string::npos)
            << command << ":\n"
            << result.out;
    }
}

TEST(Cli, UnknownOptionIsOneErrorLineAndExitsTwo) {
    const CliResult result = run_cli({"--no-such-flag"});

    EXPECT_EQ(result.exit_code, 2);
    EXPECT_TRUE(is_single_error_line(result.err)) << result.err;
    EXPECT_NE(result.err.find("--no-such-flag"), std::string::npos);
    EXPECT_TRUE(result.out.empty());
}

TEST(Cli, UnknownOptionOfACommandPointsAtThatCommandsHelp) {
    const CliResult result = run_cli({"new", "demo", "--bogus"});

    EXPECT_EQ(result.exit_code, 2);
    EXPECT_TRUE(is_single_error_line(result.err)) << result.err;
    EXPECT_NE(result.err.find("`brace new --help`"), std::string::npos) << result.err;
}

TEST(Cli, ErrorLinesEscapeTerminalControlCharacters) {
    const CliResult result = run_cli({"--\x1b]0;title\x07"});

    EXPECT_EQ(result.exit_code, 2);
    EXPECT_EQ(result.err.find('\x1b'), std::string::npos);
    EXPECT_NE(result.err.find("\\x1b"), std::string::npos) << result.err;
    EXPECT_TRUE(is_single_error_line(result.err)) << result.err;
}

TEST(Cli, CommandErrorsStartInLowerCase) {
    const CliResult result = run_cli({"--no-such-flag"});

    EXPECT_TRUE(result.err.starts_with("error: the following")) << result.err;
}

TEST(Cli, MissingNameIsAUsageError) {
    const CliResult result = run_cli({"new"});

    EXPECT_EQ(result.exit_code, 2);
    EXPECT_TRUE(is_single_error_line(result.err)) << result.err;
}

TEST(Cli, InvalidNameIsAnErrorLineAndExitsTwo) {
    const CliResult result = run_cli({"new", "1abc"});

    EXPECT_EQ(result.exit_code, 2);
    EXPECT_TRUE(is_single_error_line(result.err)) << result.err;
}

TEST(Cli, CommandFailureIsAnErrorLineAndExitsOne) {
    const std::filesystem::path folder =
        std::filesystem::temp_directory_path() /
        ("brace-cli-test-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(folder);
    std::ofstream(folder / "keep.txt") << "user file";

    const CliResult result = run_cli({"new", "demo", "--path", folder.string()});

    EXPECT_EQ(result.exit_code, 1);
    EXPECT_TRUE(is_single_error_line(result.err)) << result.err;
    EXPECT_NE(result.err.find("not empty"), std::string::npos) << result.err;
    std::filesystem::remove_all(folder);
}

TEST(CliParse, NewDefaultsToAnAppWithGitAndCi) {
    const auto request = parsed_request<brace::NewRequest>({"new", "demo"});

    EXPECT_EQ(request.name, "demo");
    EXPECT_EQ(request.kind, brace::MemberKind::app);
    EXPECT_EQ(request.cxx_std, 20);
    EXPECT_EQ(request.vcs, brace::Vcs::git);
    EXPECT_TRUE(request.ci);
    EXPECT_FALSE(request.path.has_value());
}

TEST(CliParse, NewReadsEveryOption) {
    const auto request = parsed_request<brace::NewRequest>(
        {"new", "kit", "--shared", "--std", "17", "--vcs", "none", "--no-ci", "--path", "out/kit",
         "--test-framework", "gtest"});

    EXPECT_EQ(request.kind, brace::MemberKind::shared_library);
    EXPECT_EQ(request.cxx_std, 17);
    EXPECT_EQ(request.vcs, brace::Vcs::none);
    EXPECT_FALSE(request.ci);
    ASSERT_TRUE(request.path.has_value());
    EXPECT_EQ(request.path->generic_string(), "out/kit");
}

TEST(CliParse, LibIsAnAliasForStatic) {
    const auto request = parsed_request<brace::NewRequest>({"new", "kit", "--lib"});

    EXPECT_EQ(request.kind, brace::MemberKind::static_library);
}

TEST(CliParse, KindFlagsExcludeEachOther) {
    const Parsed parsed = parse({"new", "kit", "--static", "--shared"});

    EXPECT_FALSE(parsed.outcome.invocation.has_value());
    EXPECT_EQ(parsed.outcome.exit_code, 2);
    EXPECT_TRUE(is_single_error_line(parsed.err)) << parsed.err;
}

TEST(CliParse, RejectsUnsupportedOptionValues) {
    const std::vector<std::vector<std::string>> bad_lines{
        {"new", "kit", "--std", "18"},
        {"new", "kit", "--vcs", "svn"},
        {"new", "kit", "--test-framework", "catch2"},
        {"test", "--sanitize", "leak"},
        {"build", "-j", "0"},
        {"build", "--release", "--dist"},
    };
    for (const std::vector<std::string>& line : bad_lines) {
        const Parsed parsed = parse(line);

        EXPECT_EQ(parsed.outcome.exit_code, 2) << line.at(2);
        EXPECT_TRUE(is_single_error_line(parsed.err)) << parsed.err;
    }
}

TEST(CliParse, InitTakesNameAndPath) {
    const auto request = parsed_request<brace::InitRequest>(
        {"init", "--name", "demo", "--path", "here", "--static"});

    EXPECT_EQ(request.name, std::optional<std::string>("demo"));
    EXPECT_EQ(request.kind, brace::MemberKind::static_library);
    ASSERT_TRUE(request.path.has_value());
    EXPECT_EQ(request.path->generic_string(), "here");
}

TEST(CliParse, InitWithoutNameLeavesItToTheFolder) {
    const auto request = parsed_request<brace::InitRequest>({"init"});

    EXPECT_FALSE(request.name.has_value());
}

TEST(CliParse, AddCollectsRepeatedDeps) {
    const auto request = parsed_request<brace::AddRequest>(
        {"add", "server", "--app", "--dep", "core", "--dep", "util", "--path", "apps/srv"});

    EXPECT_EQ(request.name, "server");
    EXPECT_EQ(request.kind, brace::MemberKind::app);
    EXPECT_EQ(request.deps, (std::vector<std::string>{"core", "util"}));
    ASSERT_TRUE(request.path.has_value());
    EXPECT_EQ(request.path->generic_string(), "apps/srv");
}

TEST(CliParse, GlobalFlagsWorkBeforeAndAfterTheCommand) {
    const Parsed before = parse({"-q", "--dry-run", "add", "core", "--static"});
    const Parsed after = parse({"add", "core", "--static", "--dry-run", "--quiet"});

    ASSERT_TRUE(before.outcome.invocation.has_value()) << before.err;
    ASSERT_TRUE(after.outcome.invocation.has_value()) << after.err;
    EXPECT_TRUE(before.outcome.invocation->globals.quiet);
    EXPECT_TRUE(before.outcome.invocation->globals.dry_run);
    EXPECT_TRUE(after.outcome.invocation->globals.quiet);
    EXPECT_TRUE(after.outcome.invocation->globals.dry_run);
}

TEST(CliParse, RunPassesArgumentsAfterTheSeparatorUntouched) {
    const auto request = parsed_request<brace::RunRequest>(
        {"run", "-p", "server", "--", "--port", "8080", "--", "-q"});

    EXPECT_EQ(request.member, std::optional<std::string>("server"));
    EXPECT_EQ(request.args, (std::vector<std::string>{"--port", "8080", "--", "-q"}));
}

TEST(CliParse, TestReadsFilterSanitizerAndCtestArguments) {
    const auto request = parsed_request<brace::TestRequest>(
        {"test", "--sanitize", "thread", "-p", "core", "Add.*", "--", "--repeat", "until-fail:3"});

    EXPECT_EQ(request.sanitize, std::optional<brace::Sanitizer>(brace::Sanitizer::thread));
    EXPECT_EQ(request.member, std::optional<std::string>("core"));
    EXPECT_EQ(request.filter, std::optional<std::string>("Add.*"));
    EXPECT_EQ(request.ctest_args, (std::vector<std::string>{"--repeat", "until-fail:3"}));
}

TEST(CliParse, TestMapsEverySanitizerName) {
    const std::vector<std::pair<std::string, brace::Sanitizer>> names{
        {"address", brace::Sanitizer::address},
        {"undefined", brace::Sanitizer::undefined},
        {"thread", brace::Sanitizer::thread},
        {"memory", brace::Sanitizer::memory},
    };
    for (const auto& [name, sanitizer] : names) {
        const auto request = parsed_request<brace::TestRequest>({"test", "--sanitize", name});

        EXPECT_EQ(request.sanitize, std::optional<brace::Sanitizer>(sanitizer)) << name;
    }
}

TEST(CliParse, BuildReadsProfileMemberJobsTargetAndVerbose) {
    const auto request = parsed_request<brace::BuildRequest>(
        {"build", "--profile", "asan", "-p", "core", "-j", "4", "--target", "core_tests", "-v"});

    EXPECT_EQ(request.profile.profile, std::optional<std::string>("asan"));
    EXPECT_EQ(request.member, std::optional<std::string>("core"));
    EXPECT_EQ(request.jobs, std::optional<int>(4));
    EXPECT_EQ(request.target, std::optional<std::string>("core_tests"));
    EXPECT_TRUE(request.verbose);
}

TEST(CliParse, BuildReadsReleaseAndDist) {
    const auto release = parsed_request<brace::BuildRequest>({"build", "--release"});
    const auto dist = parsed_request<brace::BuildRequest>({"build", "--dist"});

    EXPECT_TRUE(release.profile.release);
    EXPECT_FALSE(release.profile.dist);
    EXPECT_TRUE(dist.profile.dist);
    EXPECT_FALSE(dist.profile.release);
}

TEST(CliParse, RunReadsProfileMemberAndExample) {
    const auto request = parsed_request<brace::RunRequest>(
        {"run", "--profile", "asan", "-p", "core", "--example", "basic"});

    EXPECT_EQ(request.profile.profile, std::optional<std::string>("asan"));
    EXPECT_EQ(request.member, std::optional<std::string>("core"));
    EXPECT_EQ(request.example, std::optional<std::string>("basic"));
    EXPECT_TRUE(request.args.empty());
}

TEST(CliParse, RunKeepsAnEmptyArgumentAfterTheSeparator) {
    const auto request = parsed_request<brace::RunRequest>({"run", "--", "", "b c"});

    EXPECT_EQ(request.args, (std::vector<std::string>{"", "b c"}));
}

TEST(CliParse, ValgrindRunTakesTheMemberAndTheProgramsArguments) {
    const auto request = parsed_request<brace::ValgrindRequest>(
        {"valgrind", "--run", "-p", "server", "--", "--port", "8080"});

    EXPECT_TRUE(request.run_app);
    EXPECT_EQ(request.member, std::optional<std::string>("server"));
    EXPECT_EQ(request.args, (std::vector<std::string>{"--port", "8080"}));
}

TEST(CliParse, ValgrindWithoutRunRunsTheTests) {
    const auto request = parsed_request<brace::ValgrindRequest>({"valgrind"});

    EXPECT_FALSE(request.run_app);
    EXPECT_FALSE(request.member.has_value());
    EXPECT_TRUE(request.args.empty());
}

TEST(CliParse, FmtTakesCheckAndMember) {
    const auto request = parsed_request<brace::FmtRequest>({"fmt", "--check", "-p", "core"});

    EXPECT_TRUE(request.check);
    EXPECT_EQ(request.member, std::optional<std::string>("core"));
}

TEST(CliParse, FmtWithoutCheckRewritesFiles) {
    const auto request = parsed_request<brace::FmtRequest>({"fmt"});

    EXPECT_FALSE(request.check);
    EXPECT_FALSE(request.member.has_value());
}

TEST(CliParse, LintTakesFixAndMember) {
    const auto request = parsed_request<brace::LintRequest>({"lint", "--fix", "--member", "core"});

    EXPECT_TRUE(request.fix);
    EXPECT_EQ(request.member, std::optional<std::string>("core"));
}

TEST(CliParse, CoverageTakesNoArguments) {
    const Parsed parsed = parse({"coverage", "extra"});

    EXPECT_EQ(parsed.outcome.exit_code, 2);
    EXPECT_TRUE(is_single_error_line(parsed.err)) << parsed.err;
}

TEST(CliParse, TestWithoutOptionsUsesTheDefaults) {
    const auto request = parsed_request<brace::TestRequest>({"test"});

    EXPECT_FALSE(request.sanitize.has_value());
    EXPECT_FALSE(request.member.has_value());
    EXPECT_FALSE(request.filter.has_value());
    EXPECT_FALSE(request.profile.release || request.profile.dist ||
                 request.profile.profile.has_value());
    EXPECT_TRUE(request.ctest_args.empty());
}

TEST(CliParse, ProfileFlagsExcludeEachOtherOnEveryCommandThatTakesThem) {
    const std::vector<std::vector<std::string>> bad_lines{
        {"run", "--release", "--profile", "asan"},
        {"test", "--dist", "--profile", "asan"},
        {"test", "--release", "--dist"},
    };
    for (const std::vector<std::string>& line : bad_lines) {
        const Parsed parsed = parse(line);

        EXPECT_EQ(parsed.outcome.exit_code, 2) << line.at(0);
        EXPECT_TRUE(is_single_error_line(parsed.err)) << parsed.err;
    }
}

TEST(CliParse, CleanReadsTheProfile) {
    const auto whole = parsed_request<brace::CleanRequest>({"clean"});
    const auto one = parsed_request<brace::CleanRequest>({"clean", "--profile", "asan"});

    EXPECT_FALSE(whole.profile.has_value());
    EXPECT_EQ(one.profile, std::optional<std::string>("asan"));
}

TEST(CliParse, AnEmptyValueIsAUsageErrorNamingTheOption) {
    const std::vector<std::pair<std::vector<std::string>, std::string>> lines{
        {{"clean", "--profile", ""}, "--profile"},
        {{"build", "--profile", ""}, "--profile"},
        {{"build", "-p", ""}, "--member"},
        {{"build", "--target", ""}, "--target"},
        {{"build", "-j", ""}, "--jobs"},
        {{"run", "--example", ""}, "--example"},
        {{"test", "--sanitize", ""}, "--sanitize"},
        {{"test", ""}, "filter"},
        {{"fmt", "--member", ""}, "--member"},
        {{"new", "demo", "--path", ""}, "--path"},
        {{"new", "demo", "--std", ""}, "--std"},
        {{"new", "demo", "--test-framework", ""}, "--test-framework"},
        {{"init", "--name", ""}, "--name"},
        {{"add", "core", "--dep", ""}, "--dep"},
        {{"check", "--only", ""}, "--only"},
        {{"run", "-p", ""}, "--member"},
        {{"test", "-p", ""}, "--member"},
        {{"new", ""}, "name"},
        {{"add", "", "--app"}, "name"},
    };
    for (const auto& [line, option] : lines) {
        const Parsed parsed = parse(line);

        EXPECT_FALSE(parsed.outcome.invocation.has_value()) << option;
        EXPECT_EQ(parsed.outcome.exit_code, 2) << option;
        EXPECT_TRUE(is_single_error_line(parsed.err)) << parsed.err;
        EXPECT_NE(parsed.err.find(option), std::string::npos) << parsed.err;
    }
}

TEST(CliParse, AnEmptyValueSaysWhatToDo) {
    const Parsed parsed = parse({"clean", "--profile", ""});

    EXPECT_EQ(parsed.err,
              "error: --profile: the value is empty; give a value or leave the option out; "
              "run `brace clean --help` to see the options\n");
}

TEST(CliParse, AnEmptyValueForACheckedOptionSaysTheValueIsEmpty) {
    const std::vector<std::vector<std::string>> lines = {
        {"test", "--sanitize", ""},
        {"new", "demo", "--vcs", ""},
        {"new", "demo", "--std", ""},
        {"build", "-j", ""},
    };
    for (const auto& line : lines) {
        const Parsed parsed = parse(line);

        EXPECT_EQ(parsed.outcome.exit_code, 2) << parsed.err;
        EXPECT_NE(parsed.err.find(": the value is empty; give a value or leave the option out;"),
                  std::string::npos)
            << parsed.err;
    }
}

TEST(CliParse, AnEmptyPositionalAsksForAValueOnly) {
    const Parsed parsed = parse({"new", ""});

    EXPECT_EQ(parsed.outcome.exit_code, 2);
    EXPECT_EQ(parsed.err, "error: name: the value is empty; give a value; "
                          "run `brace new --help` to see the options\n");
    EXPECT_EQ(parsed.err.find("leave the option out"), std::string::npos) << parsed.err;
}

TEST(CliParse, AnEmptyValueInEqualsFormIsAUsageError) {
    const Parsed parsed = parse({"clean", "--profile="});

    EXPECT_EQ(parsed.outcome.exit_code, 2);
    EXPECT_EQ(parsed.err,
              "error: --profile: the value is empty; give a value or leave the option out; "
              "run `brace clean --help` to see the options\n");
}

TEST(CliParse, AnUnknownOptionInEqualsFormKeepsTheUnknownOptionMessage) {
    const Parsed parsed = parse({"clean", "--bogus="});

    EXPECT_EQ(parsed.outcome.exit_code, 2);
    EXPECT_EQ(parsed.err.find("the value is empty"), std::string::npos) << parsed.err;
}

TEST(CliParse, CheckSplitsTheOnlyList) {
    const auto request = parsed_request<brace::CheckRequest>({"check", "--only", "asan,valgrind"});

    EXPECT_EQ(request.only, (std::vector<std::string>{"asan", "valgrind"}));
}

TEST(CliParse, CheckWithoutOnlyRunsEverything) {
    const auto request = parsed_request<brace::CheckRequest>({"check"});

    EXPECT_TRUE(request.only.empty());
}

TEST(CliParse, CheckJoinsRepeatedOnlyOptions) {
    const auto request =
        parsed_request<brace::CheckRequest>({"check", "--only", "asan", "--only", "tsan,valgrind"});

    EXPECT_EQ(request.only, (std::vector<std::string>{"asan", "tsan", "valgrind"}));
}

TEST(CliParse, CheckOnlyWithAnEmptyItemIsAUsageError) {
    for (const std::string list : {"asan,", ",asan", "asan,,tsan", ","}) {
        const Parsed parsed = parse({"check", "--only", list});

        EXPECT_FALSE(parsed.outcome.invocation.has_value()) << list;
        EXPECT_EQ(parsed.outcome.exit_code, 2) << list;
        EXPECT_EQ(parsed.err, "error: --only `" + list +
                                  "` has an empty item; separate the checks with single commas, "
                                  "as in `asan,valgrind`\n");
    }
}

TEST(CliParse, SeparatorIsAUsageErrorForCommandsThatPassNothingOn) {
    const Parsed parsed = parse({"new", "demo", "--", "extra"});

    EXPECT_FALSE(parsed.outcome.invocation.has_value());
    EXPECT_EQ(parsed.outcome.exit_code, 2);
    EXPECT_TRUE(is_single_error_line(parsed.err)) << parsed.err;
    EXPECT_EQ(parsed.err, "error: `brace new` takes no arguments after `--`; see `brace new "
                          "--help`\n");
}

TEST(CliParse, InvalidUtf8InAPathIsAUsageError) {
    const Parsed parsed = parse({"new", "demo", "--path", "bad\xff"});

    EXPECT_EQ(parsed.outcome.exit_code, 2);
    EXPECT_TRUE(is_single_error_line(parsed.err)) << parsed.err;
    EXPECT_NE(parsed.err.find("--path"), std::string::npos) << parsed.err;
}

// A unique empty folder under the system temp folder, removed at the end of the test.
class ScratchFolder final {
public:
    ScratchFolder()
        : path_(std::filesystem::temp_directory_path() /
                ("brace-cli-scratch-" + std::to_string(std::random_device{}()))) {
        std::filesystem::create_directories(path_);
    }
    ScratchFolder(const ScratchFolder&) = delete;
    ScratchFolder(ScratchFolder&&) = delete;
    ScratchFolder& operator=(const ScratchFolder&) = delete;
    ScratchFolder& operator=(ScratchFolder&&) = delete;
    ~ScratchFolder() {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

private:
    std::filesystem::path path_;
};

// Runs brace from inside a folder and goes back to the previous folder at the end.
class CurrentFolder final {
public:
    explicit CurrentFolder(const std::filesystem::path& folder)
        : previous_(std::filesystem::current_path()) {
        std::filesystem::current_path(folder);
    }
    CurrentFolder(const CurrentFolder&) = delete;
    CurrentFolder(CurrentFolder&&) = delete;
    CurrentFolder& operator=(const CurrentFolder&) = delete;
    CurrentFolder& operator=(CurrentFolder&&) = delete;
    ~CurrentFolder() {
        std::error_code ignored;
        std::filesystem::current_path(previous_, ignored);
    }

private:
    std::filesystem::path previous_;
};

TEST(Cli, CleanWithAnEmptyProfileDeletesNothing) {
    ScratchFolder scratch;
    const std::filesystem::path workspace = scratch.path() / "demo";
    ASSERT_EQ(run_cli({"new", "demo", "--vcs", "none", "--path", brace::utf8_from_path(workspace)})
                  .exit_code,
              0);
    const std::filesystem::path dev_cache = workspace / "build" / "dev" / "CMakeCache.txt";
    const std::filesystem::path asan_cache = workspace / "build" / "asan" / "CMakeCache.txt";
    std::filesystem::create_directories(dev_cache.parent_path());
    std::filesystem::create_directories(asan_cache.parent_path());
    std::ofstream(dev_cache) << "dev cache";
    std::ofstream(asan_cache) << "asan cache";

    CliResult dry_run;
    CliResult result;
    {
        const CurrentFolder inside(workspace);
        dry_run = run_cli({"--dry-run", "clean", "--profile", ""});
        result = run_cli({"clean", "--profile", ""});
    }

    EXPECT_EQ(dry_run.exit_code, 2);
    EXPECT_TRUE(dry_run.out.empty()) << dry_run.out;
    EXPECT_EQ(result.exit_code, 2);
    EXPECT_TRUE(is_single_error_line(result.err)) << result.err;
    EXPECT_NE(result.err.find("--profile"), std::string::npos) << result.err;
    EXPECT_TRUE(std::filesystem::is_regular_file(dev_cache));
    EXPECT_TRUE(std::filesystem::is_regular_file(asan_cache));
}

TEST(Cli, EveryInvalidNameOfTheSpecExitsTwoAndWritesNothing) {
    ScratchFolder scratch;
    const std::string target = brace::utf8_from_path(scratch.path() / "target");

    for (const std::string_view name : {"1abc", "class", "a b", "../x", "test"}) {
        const CliResult result =
            run_cli({"new", std::string(name), "--vcs", "none", "--path", target});

        EXPECT_EQ(result.exit_code, 2) << name;
        EXPECT_TRUE(is_single_error_line(result.err)) << name << ": " << result.err;
        EXPECT_TRUE(std::filesystem::is_empty(scratch.path())) << name;
    }
}

TEST(Cli, DryRunBeforeOrAfterTheCommandWritesNothing) {
    ScratchFolder scratch;
    const std::string target = brace::utf8_from_path(scratch.path() / "demo");

    const CliResult before =
        run_cli({"--dry-run", "new", "demo", "--vcs", "none", "--path", target});
    const CliResult after =
        run_cli({"new", "demo", "--vcs", "none", "--path", target, "--dry-run"});

    EXPECT_EQ(before.exit_code, 0) << before.err;
    EXPECT_EQ(after.exit_code, 0) << after.err;
    EXPECT_NE(before.out.find("would create "), std::string::npos) << before.out;
    EXPECT_NE(after.out.find("would create "), std::string::npos) << after.out;
    EXPECT_TRUE(std::filesystem::is_empty(scratch.path()));
}

TEST(Cli, CreatesAWorkspaceAtANonAsciiPath) {
    ScratchFolder scratch;
    // "żółw" (turtle) in UTF-8, written as bytes so the test does not depend on the source
    // encoding.
    const std::string target =
        brace::utf8_from_path(scratch.path()) + "/" + "\xc5\xbc\xc3\xb3\xc5\x82w";

    const CliResult result = run_cli({"new", "demo", "--vcs", "none", "--path", target});

    EXPECT_EQ(result.exit_code, 0) << result.err;
    EXPECT_TRUE(std::filesystem::is_regular_file(brace::path_from_utf8(target) / "apps" / "demo" /
                                                 "src" / "main.cpp"));
}

} // namespace
