#include "bracelib/analysis.hpp"
#include "bracelib/errors.hpp"
#include "bracelib/host.hpp"
#include "bracelib/member.hpp"
#include "bracelib/process.hpp"
#include "bracelib/workspace.hpp"
#include "support/fake_environment.hpp"
#include "support/fake_tool_finder.hpp"
#include "support/links.hpp"
#include "support/temp_dir.hpp"
#include "support/tree_snapshot.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace brace {
namespace {

using Variables = std::vector<std::pair<std::string, std::string>>;
using Lines = std::vector<std::string>;
using Rows = std::vector<std::vector<std::string>>;

constexpr HostInfo linux_host{.os = HostOs::linux, .arm64 = false};
constexpr HostInfo windows_host{.os = HostOs::windows, .arm64 = false};

TEST(SanitizerEnv, StopsAtTheFirstErrorWithAStackTrace) {
    const FakeEnvironment env;

    const Variables variables = sanitizer_env(env, HostInfo{.os = HostOs::windows, .arm64 = false});

    EXPECT_EQ(variables, (Variables{{"ASAN_OPTIONS", "halt_on_error=1:print_stacktrace=1"},
                                    {"UBSAN_OPTIONS", "halt_on_error=1:print_stacktrace=1"}}));
}

TEST(SanitizerEnv, DetectsLeaksOnLinux) {
    const FakeEnvironment env;

    const Variables variables = sanitizer_env(env, HostInfo{.os = HostOs::linux, .arm64 = false});

    EXPECT_EQ(variables,
              (Variables{{"ASAN_OPTIONS", "halt_on_error=1:print_stacktrace=1:detect_leaks=1"},
                         {"UBSAN_OPTIONS", "halt_on_error=1:print_stacktrace=1"}}));
}

TEST(SanitizerEnv, LeavesLeakDetectionOffOnMacos) {
    const FakeEnvironment env;

    const Variables variables = sanitizer_env(env, HostInfo{.os = HostOs::macos, .arm64 = true});

    EXPECT_EQ(variables.front(), (std::pair<std::string, std::string>{
                                     "ASAN_OPTIONS", "halt_on_error=1:print_stacktrace=1"}));
}

TEST(SanitizerEnv, KeepsOptionsTheUserSet) {
    FakeEnvironment env;
    env.set("ASAN_OPTIONS", "detect_leaks=0");

    const Variables variables = sanitizer_env(env, HostInfo{.os = HostOs::linux, .arm64 = false});

    EXPECT_EQ(variables, (Variables{{"UBSAN_OPTIONS", "halt_on_error=1:print_stacktrace=1"}}));
}

TEST(SanitizerEnv, TreatsAnEmptyValueAsSetByTheUser) {
    FakeEnvironment env;
    env.set("ASAN_OPTIONS", "");
    env.set("UBSAN_OPTIONS", "");

    const Variables variables = sanitizer_env(env, HostInfo{.os = HostOs::linux, .arm64 = false});

    EXPECT_TRUE(variables.empty());
}

TEST(SanitizerEnv, SetsTheVariableTheUserLeftUnset) {
    FakeEnvironment env;
    env.set("UBSAN_OPTIONS", "print_stacktrace=0");

    const Variables variables = sanitizer_env(env, HostInfo{.os = HostOs::windows, .arm64 = false});

    EXPECT_EQ(variables, (Variables{{"ASAN_OPTIONS", "halt_on_error=1:print_stacktrace=1"}}));
}

std::vector<CheckKind> kinds_of(const std::vector<CheckStep>& steps) {
    std::vector<CheckKind> kinds;
    for (const CheckStep& step : steps) {
        kinds.push_back(step.kind);
    }
    return kinds;
}

FakeToolFinder with_valgrind() {
    FakeToolFinder tools;
    tools.add("valgrind", "/usr/bin/valgrind");
    return tools;
}

std::string usage_error_of(const std::vector<std::string>& only) {
    try {
        (void)plan_check(linux_host, FakeToolFinder{}, only);
    } catch (const UsageError& error) {
        return error.what();
    }
    return "no usage error";
}

TEST(PlanCheck, RunsAsanTsanAndValgrindInOrder) {
    const std::vector<CheckStep> steps = plan_check(linux_host, with_valgrind(), {});

    EXPECT_EQ(kinds_of(steps),
              (std::vector<CheckKind>{CheckKind::asan, CheckKind::tsan, CheckKind::valgrind}));
    for (const CheckStep& step : steps) {
        EXPECT_FALSE(step.skip_reason.has_value()) << check_name(step.kind);
    }
}

TEST(PlanCheck, SkipsTsanOnWindowsWithTheReason) {
    const std::vector<CheckStep> steps = plan_check(windows_host, with_valgrind(), {});

    EXPECT_EQ(steps.at(1).kind, CheckKind::tsan);
    EXPECT_EQ(steps.at(1).skip_reason,
              std::optional<std::string>("ThreadSanitizer is not available on Windows"));
}

TEST(PlanCheck, SkipsValgrindWhenItIsNotInstalled) {
    const std::vector<CheckStep> steps = plan_check(linux_host, FakeToolFinder{}, {});

    EXPECT_EQ(steps.at(2).kind, CheckKind::valgrind);
    EXPECT_EQ(steps.at(2).skip_reason,
              std::optional<std::string>("valgrind not found; it runs on Linux and Intel macOS"));
}

TEST(PlanCheck, OnlyNarrowsTheListAndKeepsTheOrder) {
    const std::vector<CheckStep> steps =
        plan_check(linux_host, with_valgrind(), {"valgrind", "asan"});

    EXPECT_EQ(kinds_of(steps), (std::vector<CheckKind>{CheckKind::asan, CheckKind::valgrind}));
}

TEST(PlanCheck, NamingACheckTwiceRunsItOnce) {
    const std::vector<CheckStep> steps = plan_check(linux_host, with_valgrind(), {"asan", "asan"});

    EXPECT_EQ(kinds_of(steps), (std::vector<CheckKind>{CheckKind::asan}));
}

TEST(PlanCheck, AnUnknownNameIsAUsageError) {
    EXPECT_EQ(usage_error_of({"asan", "msan"}),
              "unknown check `msan` in --only; use asan, tsan or valgrind");
}

TEST(PlanCheck, NamesAreCaseSensitive) {
    EXPECT_EQ(usage_error_of({"ASAN"}),
              "unknown check `ASAN` in --only; use asan, tsan or valgrind");
}

TEST(SplitCheckList, SplitsAtCommas) {
    EXPECT_EQ(split_check_list("asan,valgrind"), (Lines{"asan", "valgrind"}));
    EXPECT_EQ(split_check_list("tsan"), (Lines{"tsan"}));
}

TEST(SplitCheckList, AnEmptyItemIsAUsageError) {
    for (const char* list : {"asan,", ",asan", "asan,,tsan", ","}) {
        try {
            (void)split_check_list(list);
            ADD_FAILURE() << list;
        } catch (const UsageError& error) {
            EXPECT_EQ(std::string(error.what()),
                      "--only `" + std::string(list) +
                          "` has an empty item; separate the checks with single commas, as in "
                          "`asan,valgrind`");
        }
    }
}

TEST(CheckTable, ShowsStatusAndTimeForEachStep) {
    const std::vector<CheckResult> results{
        {.kind = CheckKind::asan,
         .status = StepStatus::passed,
         .detail = {},
         .elapsed = std::chrono::milliseconds(12345)},
        {.kind = CheckKind::tsan,
         .status = StepStatus::skipped,
         .detail = "ThreadSanitizer is not available on Windows",
         .elapsed = {}},
        {.kind = CheckKind::valgrind,
         .status = StepStatus::failed,
         .detail = "exit code 8",
         .elapsed = std::chrono::milliseconds(951)},
    };

    const Rows rows = check_table(results);

    EXPECT_EQ(rows, (Rows{{"check", "status", "time"},
                          {"asan", "passed", "12.3s"},
                          {"tsan", "skipped: ThreadSanitizer is not available on Windows", "-"},
                          {"valgrind", "failed (exit code 8)", "1.0s"}}));
}

TEST(CheckTable, APlannedStepWouldRunAndHasNoTime) {
    const Rows rows = check_table({{.kind = CheckKind::tsan,
                                    .status = StepStatus::planned,
                                    .detail = {},
                                    .elapsed = std::chrono::milliseconds(5)}});

    EXPECT_EQ(rows.at(1), (std::vector<std::string>{"tsan", "would run", "-"}));
}

TEST(CheckTable, RoundsTimeToTheNearestTenth) {
    const auto time_of = [](int milliseconds) {
        return check_table({{.kind = CheckKind::asan,
                             .status = StepStatus::passed,
                             .detail = {},
                             .elapsed = std::chrono::milliseconds(milliseconds)}})
            .at(1)
            .at(2);
    };

    EXPECT_EQ(time_of(0), "0.0s");
    EXPECT_EQ(time_of(49), "0.0s");
    EXPECT_EQ(time_of(50), "0.1s");
    EXPECT_EQ(time_of(59999), "60.0s");
}

TEST(MemcheckArguments, RunCtestMemcheckWithValgrindAndItsOptions) {
    const Lines args = memcheck_arguments("/usr/bin/valgrind", "/ws/build/dev");

    EXPECT_EQ(args,
              (Lines{"--test-dir", std::filesystem::path("/ws/build/dev").string(), "-T",
                     "memcheck", "--overwrite",
                     "MemoryCheckCommand=" + std::filesystem::path("/usr/bin/valgrind").string(),
                     "--overwrite",
                     "MemoryCheckCommandOptions=--error-exitcode=1 --leak-check=full "
                     "--errors-for-leak-kinds=definite"}));
}

TEST(ValgrindAppCommand, RunsTheProgramWithItsArgumentsUnderValgrind) {
    const Command command =
        valgrind_app_command("valgrind", "/ws/build/dev/bin/server", {"--port", "8080", ""});

    EXPECT_EQ(command.program, "valgrind");
    EXPECT_EQ(
        command.args,
        (Lines{"--error-exitcode=1", "--leak-check=full", "--errors-for-leak-kinds=definite",
               std::filesystem::path("/ws/build/dev/bin/server").string(), "--port", "8080", ""}));
}

TEST(CmakeSetValue, ReadsTheQuotedValue) {
    const std::string text = "set(CMAKE_CXX_COMPILER \"/usr/bin/g++\")\r\n"
                             "set(CMAKE_CXX_COMPILER_ARG1 \"\")\n"
                             "set(CMAKE_CXX_COMPILER_ID \"GNU\")\n";

    EXPECT_EQ(cmake_set_value(text, "CMAKE_CXX_COMPILER_ID"), std::optional<std::string>("GNU"));
    EXPECT_EQ(cmake_set_value(text, "CMAKE_CXX_COMPILER"),
              std::optional<std::string>("/usr/bin/g++"));
    EXPECT_EQ(cmake_set_value(text, "CMAKE_CXX_COMPILER_ARG1"), std::optional<std::string>(""));
}

TEST(CmakeSetValue, NothingForAMissingVariable) {
    EXPECT_FALSE(cmake_set_value("set(CMAKE_CXX_COMPILER_ID_RUN 1)\n", "CMAKE_CXX_COMPILER_ID"));
    EXPECT_FALSE(cmake_set_value("", "CMAKE_CXX_COMPILER_ID"));
}

// A build folder configured by CMake 3.28.1 whose compiler file holds `compiler`.
void write_configured_folder(const std::filesystem::path& build, const std::string& compiler) {
    write_file(build / "CMakeCache.txt", "CMAKE_CACHE_MAJOR_VERSION:INTERNAL=3\n"
                                         "CMAKE_CACHE_MINOR_VERSION:INTERNAL=28\n"
                                         "CMAKE_CACHE_PATCH_VERSION:INTERNAL=1\n");
    write_file(build / "CMakeFiles/3.28.1/CMakeCXXCompiler.cmake", compiler);
}

TEST(ReadCxxCompiler, ReadsTheIdAndPathCmakeFound) {
    const TempDir temp;
    write_configured_folder(temp.path(), "set(CMAKE_CXX_COMPILER \"/usr/bin/clang++-18\")\n"
                                         "set(CMAKE_CXX_COMPILER_ID \"Clang\")\n");

    const std::optional<CompilerInfo> compiler = read_cxx_compiler(temp.path());

    ASSERT_TRUE(compiler.has_value());
    EXPECT_EQ(compiler->id, "Clang");
    EXPECT_EQ(compiler->path, std::filesystem::path("/usr/bin/clang++-18"));
}

TEST(ReadCxxCompiler, NothingForAFolderThatIsNotConfigured) {
    const TempDir temp;

    EXPECT_FALSE(read_cxx_compiler(temp.path()).has_value());
}

TEST(ReadCxxCompiler, NothingWhenTheVersionIsNotAPlainNumber) {
    const TempDir temp;
    write_file(temp.path() / "CMakeCache.txt", "CMAKE_CACHE_MAJOR_VERSION:INTERNAL=..\n"
                                               "CMAKE_CACHE_MINOR_VERSION:INTERNAL=/x\n"
                                               "CMAKE_CACHE_PATCH_VERSION:INTERNAL=1\n");

    EXPECT_FALSE(read_cxx_compiler(temp.path()).has_value());
}

TEST(ReadCxxCompiler, FindsAVersionFolderWithASuffix) {
    const TempDir temp;
    write_file(temp.path() / "CMakeCache.txt", "CMAKE_CACHE_MAJOR_VERSION:INTERNAL=3\n"
                                               "CMAKE_CACHE_MINOR_VERSION:INTERNAL=31\n"
                                               "CMAKE_CACHE_PATCH_VERSION:INTERNAL=0\n");
    write_file(temp.path() / "CMakeFiles/3.31.0-rc1/CMakeCXXCompiler.cmake",
               "set(CMAKE_CXX_COMPILER_ID \"GNU\")\n");
    write_file(temp.path() / "CMakeFiles/3.31.01/CMakeCXXCompiler.cmake",
               "set(CMAKE_CXX_COMPILER_ID \"Clang\")\n");

    const std::optional<CompilerInfo> compiler = read_cxx_compiler(temp.path());

    ASSERT_TRUE(compiler.has_value());
    EXPECT_EQ(compiler->id, "GNU");
}

TEST(ReadCxxCompiler, PrefersTheExactVersionFolderAndThenTheNewestSuffix) {
    const TempDir temp;
    write_file(temp.path() / "CMakeCache.txt", "CMAKE_CACHE_MAJOR_VERSION:INTERNAL=3\n"
                                               "CMAKE_CACHE_MINOR_VERSION:INTERNAL=31\n"
                                               "CMAKE_CACHE_PATCH_VERSION:INTERNAL=0\n");
    write_file(temp.path() / "CMakeFiles/3.31.0-rc1/CMakeCXXCompiler.cmake",
               "set(CMAKE_CXX_COMPILER_ID \"Clang\")\n");
    write_file(temp.path() / "CMakeFiles/3.31.0-rc2/CMakeCXXCompiler.cmake",
               "set(CMAKE_CXX_COMPILER_ID \"AppleClang\")\n");

    EXPECT_EQ(read_cxx_compiler(temp.path())->id, "AppleClang");

    write_file(temp.path() / "CMakeFiles/3.31.0/CMakeCXXCompiler.cmake",
               "set(CMAKE_CXX_COMPILER_ID \"GNU\")\n");

    EXPECT_EQ(read_cxx_compiler(temp.path())->id, "GNU");
}

TEST(ReadCxxCompiler, RefusesACompilerFileThatIsAFolder) {
    const TempDir temp;
    write_configured_folder(temp.path(), "");
    const std::filesystem::path file = temp.path() / "CMakeFiles/3.28.1/CMakeCXXCompiler.cmake";
    std::filesystem::remove(file);
    std::filesystem::create_directory(file);

    EXPECT_THROW((void)read_cxx_compiler(temp.path()), Error);
}

const CompilerInfo gcc{.id = "GNU", .path = "/usr/bin/g++"};

TEST(ChooseCoverageTools, GccUsesGcovr) {
    FakeToolFinder tools;
    tools.add("gcovr", "/usr/local/bin/gcovr");

    const CoverageTools chosen = choose_coverage_tools(gcc, tools);

    EXPECT_EQ(chosen.tool, CoverageTool::gcovr);
    EXPECT_EQ(chosen.report, std::filesystem::path("/usr/local/bin/gcovr"));
}

TEST(ChooseCoverageTools, GccWithoutGcovrHasNoTool) {
    FakeToolFinder tools;
    tools.add("llvm-cov", "/usr/bin/llvm-cov");
    tools.add("llvm-profdata", "/usr/bin/llvm-profdata");

    EXPECT_EQ(choose_coverage_tools(gcc, tools).tool, CoverageTool::none);
}

TEST(ChooseCoverageTools, ClangUsesLlvmToolsOnPath) {
    FakeToolFinder tools;
    tools.add("llvm-cov", "/usr/bin/llvm-cov");
    tools.add("llvm-profdata", "/usr/bin/llvm-profdata");
    tools.add("gcovr", "/usr/bin/gcovr");

    const CoverageTools chosen =
        choose_coverage_tools({.id = "Clang", .path = "/usr/bin/clang++"}, tools);

    EXPECT_EQ(chosen.tool, CoverageTool::llvm_cov);
    EXPECT_EQ(chosen.report, std::filesystem::path("/usr/bin/llvm-cov"));
    EXPECT_EQ(chosen.merge, std::filesystem::path("/usr/bin/llvm-profdata"));
}

TEST(ChooseCoverageTools, PrefersTheToolsNextToTheCompiler) {
    const TempDir temp;
    const std::filesystem::path toolchain = temp.path() / "toolchain";
    FakeToolFinder tools;
    tools.add("llvm-cov", "/usr/local/bin/llvm-cov");
    tools.add("llvm-profdata", "/usr/local/bin/llvm-profdata");
    tools.add((toolchain / "llvm-cov").string(), toolchain / "llvm-cov");
    tools.add((toolchain / "llvm-profdata").string(), toolchain / "llvm-profdata");

    const CoverageTools chosen =
        choose_coverage_tools({.id = "AppleClang", .path = toolchain / "clang++"}, tools);

    EXPECT_EQ(chosen.tool, CoverageTool::llvm_cov);
    EXPECT_EQ(chosen.report, toolchain / "llvm-cov");
    EXPECT_EQ(chosen.merge, toolchain / "llvm-profdata");
}

TEST(ChooseCoverageTools, TriesTheCompilersVersionSuffix) {
    FakeToolFinder tools;
    tools.add("llvm-cov-18", "/usr/bin/llvm-cov-18");
    tools.add("llvm-profdata-18", "/usr/bin/llvm-profdata-18");

    const CoverageTools chosen =
        choose_coverage_tools({.id = "Clang", .path = "/usr/bin/clang++-18"}, tools);

    EXPECT_EQ(chosen.report, std::filesystem::path("/usr/bin/llvm-cov-18"));
    EXPECT_EQ(chosen.merge, std::filesystem::path("/usr/bin/llvm-profdata-18"));
}

TEST(ChooseCoverageTools, ResolvesACompilerLinkToFindTheToolsNextToTheRealCompiler) {
    const TempDir temp;
    const std::filesystem::path llvm_bin = temp.path() / "llvm-18" / "bin";
    write_file(llvm_bin / "clang++", "");
    if (!make_file_symlink(llvm_bin / "clang++", temp.path() / "clang++")) {
        GTEST_SKIP() << "this system does not let the test create symbolic links";
    }
    const std::filesystem::path real_bin = std::filesystem::canonical(llvm_bin);
    FakeToolFinder tools;
    tools.add((real_bin / "llvm-cov").string(), real_bin / "llvm-cov");
    tools.add((real_bin / "llvm-profdata").string(), real_bin / "llvm-profdata");

    const CoverageTools chosen =
        choose_coverage_tools({.id = "Clang", .path = temp.path() / "clang++"}, tools);

    EXPECT_EQ(chosen.report, real_bin / "llvm-cov");
    EXPECT_EQ(chosen.merge, real_bin / "llvm-profdata");
}

TEST(ChooseCoverageTools, TakesTheVersionSuffixFromTheResolvedCompiler) {
    const TempDir temp;
    write_file(temp.path() / "clang++-18", "");
    if (!make_file_symlink(temp.path() / "clang++-18", temp.path() / "clang++")) {
        GTEST_SKIP() << "this system does not let the test create symbolic links";
    }
    FakeToolFinder tools;
    tools.add("llvm-cov-18", "/usr/bin/llvm-cov-18");
    tools.add("llvm-profdata-18", "/usr/bin/llvm-profdata-18");

    const CoverageTools chosen =
        choose_coverage_tools({.id = "Clang", .path = temp.path() / "clang++"}, tools);

    EXPECT_EQ(chosen.report, std::filesystem::path("/usr/bin/llvm-cov-18"));
}

TEST(ChooseCoverageTools, AVersionedGccGetsTheGcovOfTheSameVersion) {
    FakeToolFinder tools;
    tools.add("gcovr", "/usr/bin/gcovr");
    tools.add("gcov", "/usr/bin/gcov");
    tools.add("gcov-13", "/usr/bin/gcov-13");

    const CoverageTools chosen =
        choose_coverage_tools({.id = "GNU", .path = "/usr/bin/x86_64-linux-gnu-g++-13"}, tools);

    EXPECT_EQ(chosen.tool, CoverageTool::gcovr);
    EXPECT_EQ(chosen.gcov, std::filesystem::path("/usr/bin/gcov-13"));
}

TEST(ChooseCoverageTools, APlainGccLeavesTheGcovToGcovr) {
    FakeToolFinder tools;
    tools.add("gcovr", "/usr/bin/gcovr");
    tools.add("gcov-13", "/usr/bin/gcov-13");
    // A path that does not exist: on a real host /usr/bin/g++ may link to g++-13.
    const CompilerInfo plain_gcc{.id = "GNU", .path = "/brace-test-missing/bin/g++"};

    EXPECT_TRUE(choose_coverage_tools(plain_gcc, tools).gcov.empty());
}

TEST(ChooseCoverageTools, AVersionedGccWithoutItsGcovLeavesTheGcovToGcovr) {
    FakeToolFinder tools;
    tools.add("gcovr", "/usr/bin/gcovr");

    EXPECT_TRUE(
        choose_coverage_tools({.id = "GNU", .path = "/usr/bin/g++-13"}, tools).gcov.empty());
}

TEST(ChooseCoverageTools, ClangNeedsBothLlvmTools) {
    FakeToolFinder tools;
    tools.add("llvm-cov", "/usr/bin/llvm-cov");

    EXPECT_EQ(choose_coverage_tools({.id = "Clang", .path = "/usr/bin/clang++"}, tools).tool,
              CoverageTool::none);
}

TEST(ChooseCoverageTools, OtherCompilersHaveNoTool) {
    FakeToolFinder tools;
    tools.add("gcovr", "/usr/bin/gcovr");
    tools.add("llvm-cov", "/usr/bin/llvm-cov");
    tools.add("llvm-profdata", "/usr/bin/llvm-profdata");

    EXPECT_EQ(choose_coverage_tools({.id = "MSVC", .path = "cl.exe"}, tools).tool,
              CoverageTool::none);
}

TEST(CoverageInstallHint, NamesTheToolForTheCompiler) {
    EXPECT_EQ(coverage_install_hint("GNU"), "install gcovr (`pip install gcovr`)");
    EXPECT_EQ(coverage_install_hint("Clang"),
              "install llvm-profdata and llvm-cov, which come with LLVM, or add the folder that "
              "holds them to PATH");
    EXPECT_EQ(coverage_install_hint(""),
              "configure the coverage preset with GCC and install gcovr, or with Clang and "
              "install llvm-profdata and llvm-cov");
}

TEST(CoverageProfileEnv, MergesEachProgramsRunsIntoOneFile) {
    const std::filesystem::path build("/ws/build/coverage");

    const std::pair<std::string, std::string> variable = coverage_profile_env(build);

    EXPECT_EQ(variable.first, "LLVM_PROFILE_FILE");
    EXPECT_EQ(variable.second, (build / "profiles" / "%m.profraw").string());
}

// A workspace at /ws with an app, a static library and a shared library in a folder whose name
// has regular expression characters.
Workspace coverage_workspace() {
    Workspace workspace;
    workspace.root = std::filesystem::path("/ws");
    workspace.name = "ws";
    workspace.members = {
        Member{.name = "server", .kind = MemberKind::app, .path = "apps/server", .deps = {}},
        Member{.name = "core", .kind = MemberKind::static_library, .path = "libs/core", .deps = {}},
        Member{.name = "plug", .kind = MemberKind::shared_library, .path = "libs/c++", .deps = {}},
    };
    return workspace;
}

std::filesystem::path coverage_build() {
    return std::filesystem::path("/ws") / "build" / "coverage";
}

std::string at_build(const std::string& relative) {
    return (coverage_build() / std::filesystem::path(relative).make_preferred()).string();
}

TEST(CoverageReportCommands, GcovrFiltersTheMembersAndWritesHtml) {
    const CoverageTools tools{
        .tool = CoverageTool::gcovr, .report = "/usr/bin/gcovr", .merge = {}, .gcov = {}};

    const std::vector<Command> commands =
        coverage_report_commands(coverage_workspace(), tools, coverage_build(), linux_host);

    ASSERT_EQ(commands.size(), 1U);
    EXPECT_EQ(commands.front().program, std::filesystem::path("/usr/bin/gcovr").string());
    EXPECT_EQ(commands.front().args,
              (Lines{"--root", std::filesystem::path("/ws").string(), "--filter", "apps/server/",
                     "--filter", "libs/core/", "--filter", "libs/c\\+\\+/", "--exclude",
                     ".*/tests/.*", "--print-summary", "--html-details",
                     at_build("html/index.html"), coverage_build().string()}));
    EXPECT_EQ(commands.front().working_dir, std::filesystem::path("/ws"));
}

TEST(CoverageReportCommands, GcovrRunsTheGcovThatMatchesTheCompiler) {
    const CoverageTools tools{.tool = CoverageTool::gcovr,
                              .report = "/usr/bin/gcovr",
                              .merge = {},
                              .gcov = "/usr/bin/gcov-13"};

    const std::vector<Command> commands =
        coverage_report_commands(coverage_workspace(), tools, coverage_build(), linux_host);

    const Lines& args = commands.front().args;
    ASSERT_GE(args.size(), 4U);
    EXPECT_EQ(args.at(2), "--gcov-executable");
    EXPECT_EQ(args.at(3), "/usr/bin/gcov-13");
}

TEST(CoverageReportCommands, GcovrGetsAGcovPathWithSpacesQuotedForItsSplit) {
    const CoverageTools tools{.tool = CoverageTool::gcovr,
                              .report = "/usr/bin/gcovr",
                              .merge = {},
                              .gcov = "/opt/gcc 13/it's/gcov-13"};

    const std::vector<Command> commands =
        coverage_report_commands(coverage_workspace(), tools, coverage_build(), linux_host);

    const std::string expected = R"('/opt/gcc 13/it'"'"'s/gcov-13')";
    EXPECT_EQ(commands.front().args.at(3), expected);
}

TEST(CoverageReportCommands, LlvmMergesProfilesThenReportsAndWritesHtml) {
    const CoverageTools tools{.tool = CoverageTool::llvm_cov,
                              .report = "/usr/bin/llvm-cov",
                              .merge = "/usr/bin/llvm-profdata",
                              .gcov = {}};

    const std::vector<Command> commands =
        coverage_report_commands(coverage_workspace(), tools, coverage_build(), linux_host);

    ASSERT_EQ(commands.size(), 3U);
    EXPECT_EQ(commands.at(0).args, (Lines{"merge", "-sparse", at_build("profiles"), "-o",
                                          at_build("coverage.profdata")}));
    const Lines inputs{at_build("bin/server_tests"),
                       "-object",
                       at_build("bin/core_tests"),
                       "-object",
                       at_build("bin/plug_tests"),
                       "-object",
                       at_build("lib/libplug.so"),
                       "-instr-profile=" + at_build("coverage.profdata"),
                       R"(-ignore-filename-regex=[/\\](_deps|tests)[/\\])"};
    Lines report{"report"};
    report.insert(report.end(), inputs.begin(), inputs.end());
    Lines show{"show"};
    show.insert(show.end(), inputs.begin(), inputs.end());
    show.emplace_back("-format=html");
    show.push_back("-output-dir=" + at_build("html"));
    EXPECT_EQ(commands.at(1).args, report);
    EXPECT_EQ(commands.at(2).args, show);
}

TEST(CoverageReportCommands, MacosSharedLibrariesAreDylibs) {
    const CoverageTools tools{.tool = CoverageTool::llvm_cov,
                              .report = "/usr/bin/llvm-cov",
                              .merge = "/usr/bin/llvm-profdata",
                              .gcov = {}};

    const std::vector<Command> commands =
        coverage_report_commands(coverage_workspace(), tools, coverage_build(),
                                 HostInfo{.os = HostOs::macos, .arm64 = true});

    EXPECT_EQ(commands.at(1).args.at(7), at_build("lib/libplug.dylib"));
}

TEST(CoverageReportCommands, NoToolGivesNoCommands) {
    EXPECT_TRUE(coverage_report_commands(coverage_workspace(), CoverageTools{}, coverage_build(),
                                         linux_host)
                    .empty());
}

} // namespace
} // namespace brace
