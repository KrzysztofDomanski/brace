#pragma once

#include "bracelib/environment.hpp"
#include "bracelib/host.hpp"
#include "bracelib/process.hpp"
#include "bracelib/tools.hpp"
#include "bracelib/workspace.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace brace {

// Sanitizer options, the `brace check` plan and table, Valgrind and coverage command lines
// (R11 to R13, R15).

// Sanitizer options for a test run under a sanitizer preset: ASAN_OPTIONS and UBSAN_OPTIONS
// that stop at the first error with a stack trace, plus leak detection where LeakSanitizer
// works (Linux). A variable the user already set, even to an empty value, is left out so
// theirs wins.
[[nodiscard]] std::vector<std::pair<std::string, std::string>> sanitizer_env(const Environment& env,
                                                                             const HostInfo& host);

// What follows "valgrind not found; " when Valgrind is missing.
inline constexpr std::string_view valgrind_install_hint = "it runs on Linux and Intel macOS";

// The analyses `brace check` runs, in the order it runs them.
enum class CheckKind : std::uint8_t { asan, tsan, valgrind };

// "asan", "tsan" or "valgrind": the name in --only and in the table.
[[nodiscard]] std::string_view check_name(CheckKind kind) noexcept;

// One --only value split at commas. Throws UsageError for an empty item, as in `asan,` or
// `asan,,tsan`, so a stray comma is not read as "every analysis".
[[nodiscard]] std::vector<std::string> split_check_list(std::string_view list);

struct CheckStep {
    CheckKind kind = CheckKind::asan;
    std::optional<std::string> skip_reason; // set when the host cannot run it
};

// The steps in the order asan, tsan, valgrind, narrowed to the names in `only` unless it is
// empty. tsan is skipped where ThreadSanitizer is not available (Windows), valgrind when it is
// not on PATH. Throws UsageError for a name in `only` that is not a check.
[[nodiscard]] std::vector<CheckStep> plan_check(const HostInfo& host, const ToolFinder& tools,
                                                const std::vector<std::string>& only);

// `planned` is a step a dry run only printed the commands of.
enum class StepStatus : std::uint8_t { passed, failed, skipped, planned };

struct CheckResult {
    CheckKind kind = CheckKind::asan;
    StepStatus status = StepStatus::passed;
    std::string detail; // the skip reason, or the exit code of a failed step
    std::chrono::milliseconds elapsed{0};
};

// The rows of the `brace check` table: a header "check", "status", "time", then one row per
// result. Status is "passed", "failed (<detail>)", "skipped: <reason>" or "would run"; time is
// "12.3s", or "-" for a step that did not run.
[[nodiscard]] std::vector<std::vector<std::string>>
check_table(const std::vector<CheckResult>& results);

// The ctest arguments for a memcheck run with `valgrind`: -T memcheck, plus the Valgrind path and
// its options (--error-exitcode=1 --leak-check=full --errors-for-leak-kinds=definite) as CTest
// configuration overrides. Overriding them on the command line means the run works even when the
// build folder was configured before Valgrind was installed. ctest -T reads DartConfiguration.tcl
// from the current folder unless --test-dir names the build folder, and --preset does not.
[[nodiscard]] std::vector<std::string> memcheck_arguments(const std::filesystem::path& valgrind,
                                                          const std::filesystem::path& build_dir);

// `valgrind <options> <executable> <args...>` with the same options as memcheck_arguments.
[[nodiscard]] Command valgrind_app_command(const std::filesystem::path& valgrind,
                                           const std::filesystem::path& executable,
                                           const std::vector<std::string>& args);

// The C++ compiler a build folder was configured with, as CMake identified it.
struct CompilerInfo {
    std::string id;             // CMAKE_CXX_COMPILER_ID: "GNU", "Clang", "AppleClang", "MSVC"
    std::filesystem::path path; // CMAKE_CXX_COMPILER
};

// The quoted value of `set(<variable> "<value>")` in a CMake file CMake wrote, or nothing when
// the file has no such line.
[[nodiscard]] std::optional<std::string> cmake_set_value(std::string_view text,
                                                         std::string_view variable);

// The compiler of a configured build folder, read from CMakeFiles/<cmake version>/
// CMakeCXXCompiler.cmake, the file CMake writes when it identifies the compiler. The version
// folder may carry a suffix such as `-rc1`. Nothing when the folder is not configured. Throws Error
// when the file is a link, not a regular file or over 1 MiB.
[[nodiscard]] std::optional<CompilerInfo> read_cxx_compiler(const std::filesystem::path& build_dir);

enum class CoverageTool : std::uint8_t { gcovr, llvm_cov, none };

struct CoverageTools {
    CoverageTool tool = CoverageTool::none;
    std::filesystem::path report; // gcovr, or llvm-cov
    std::filesystem::path merge;  // llvm-profdata; empty for gcovr
    std::filesystem::path gcov;   // for gcovr: gcov-13 for g++-13; empty for the plain gcov
};

// gcovr for GCC builds, with the gcov of the same version when the compiler has one
// (`gcov-13` for `g++-13`). llvm-profdata and llvm-cov for Clang and AppleClang builds, looked up
// first next to the compiler (where Xcode and LLVM install them), then on PATH with the
// compiler's version suffix (`llvm-cov-18` for `clang++-18`), then plain. A compiler path that
// is a link is also tried resolved, so /usr/bin/clang++ leading to /usr/lib/llvm-18/bin/clang++
// finds the tools there. CoverageTool::none when the tools for the compiler are missing.
[[nodiscard]] CoverageTools choose_coverage_tools(const CompilerInfo& compiler,
                                                  const ToolFinder& tools);

// What to install for a coverage report with this compiler, as a sentence part in lower case.
[[nodiscard]] std::string coverage_install_hint(std::string_view compiler_id);

// LLVM_PROFILE_FILE for the coverage test run. `%m` makes every run of one test program merge
// into a single file, so build/coverage/profiles holds one file per program, not per test.
[[nodiscard]] std::pair<std::string, std::string>
coverage_profile_env(const std::filesystem::path& build_dir);

// The folders below build/coverage for raw profiles and for the HTML report.
inline constexpr std::string_view coverage_profiles_folder = "profiles";
inline constexpr std::string_view coverage_report_folder = "html";

// <build>/profiles, where the coverage test run writes its raw profiles. `brace coverage` empties
// it first, so profiles of programs that have since been rebuilt do not reach the report.
[[nodiscard]] std::filesystem::path coverage_profiles_dir(const std::filesystem::path& build_dir);

// <build>/html/index.html, the report both tools write.
[[nodiscard]] std::filesystem::path coverage_report_index(const std::filesystem::path& build_dir);

// The commands that turn a coverage test run into a summary on the terminal and an HTML report
// in <build>/html: one gcovr run over the members' apps/ and libs/ sources without tests/, or
// llvm-profdata merge then llvm-cov report and show over every member's test program and shared
// library. `build_dir` is build/coverage. Empty for CoverageTool::none.
[[nodiscard]] std::vector<Command> coverage_report_commands(const Workspace& workspace,
                                                            const CoverageTools& tools,
                                                            const std::filesystem::path& build_dir,
                                                            const HostInfo& host);

} // namespace brace
