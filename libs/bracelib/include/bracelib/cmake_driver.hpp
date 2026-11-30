#pragma once

#include "bracelib/context.hpp"
#include "bracelib/host.hpp"
#include "bracelib/member.hpp"
#include "bracelib/process.hpp"
#include "bracelib/workspace.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace brace {

// The cmake and ctest command lines brace runs, and the build-folder facts they depend on.

// The generator to pass with -G in place of the presets' Ninja. Empty when Ninja is installed.
struct GeneratorOverride {
    std::optional<std::string> generator;
};

// The generator `cmake --help` marks as the host default with `* ` in its Generators section, or
// nothing when the text has no such line.
[[nodiscard]] std::optional<std::string> default_generator_from_help(std::string_view cmake_help);

// The generator to use when Ninja is missing and `cmake --help` names no default: Visual Studio
// on Windows, Unix Makefiles elsewhere.
[[nodiscard]] std::string fallback_generator(const HostInfo& host);

// cmake --preset <preset> [-G <generator>], run from the workspace root.
[[nodiscard]] Command configure_command(const Workspace& workspace, std::string_view preset,
                                        const GeneratorOverride& generator);

struct BuildOptions {
    std::vector<std::string> targets; // all targets when empty
    std::optional<int> jobs;
    bool verbose = false;
    // Set for multi-config generators (Visual Studio), which build every configuration from one
    // folder and need to be told which.
    std::optional<std::string> configuration;
};

// cmake --build --preset <preset> [--config C] [--target T...] [-j N] [-v]
[[nodiscard]] Command build_command(const Workspace& workspace, std::string_view preset,
                                    const BuildOptions& options);

struct TestSelection {
    std::optional<std::string> member; // only tests labelled with this member
    std::optional<std::string> filter; // ctest -R regular expression
    std::vector<std::string> extra;    // passed to ctest unchanged
    std::optional<std::string> configuration;
    std::vector<std::pair<std::string, std::string>> env; // for the test processes
};

// ctest --preset <preset> [-C C] [-L ^member$] [-R filter] extra..., run from the root.
[[nodiscard]] Command ctest_command(const Workspace& workspace, std::string_view preset,
                                    const TestSelection& selection);

// The targets `-p <member>` builds: every target the member creates.
[[nodiscard]] std::vector<std::string> member_build_targets(const Member& member);

// The value of `key` in a CMakeCache.txt (`KEY:TYPE=value` lines), or nothing when the file or
// the key is missing. Throws Error when the cache is a link, not a regular file, or over 16 MiB.
[[nodiscard]] std::optional<std::string> read_cache_value(const std::filesystem::path& cache,
                                                          std::string_view key);

// For a build folder made by a multi-config generator, the configuration to build and test:
// the preset's CMAKE_BUILD_TYPE. Nothing for single-config generators such as Ninja, and for a
// folder that is not configured yet. Throws Error when CMAKE_BUILD_TYPE is not a plain name
// such as `Debug`, since it becomes a folder name.
[[nodiscard]] std::optional<std::string>
multi_config_configuration(const std::filesystem::path& build_dir);

// Runs `cmake --preset` unless the build folder is configured, and returns its exit code; 0 when
// it is. Configured means CMakeCache.txt is there and so is the build system of the generator it
// names (build.ninja, Makefile, a .sln), which a failed configure leaves out. Throws Error when
// cmake is not installed. Without Ninja it passes CMake's default generator with -G (a guess in
// a dry run, where `cmake --help` is not run) and tells the user that Ninja is recommended.
[[nodiscard]] int ensure_configured(Context& ctx, const Workspace& workspace,
                                    std::string_view preset);

// ensure_configured, then `cmake --build`, passing --config when the folder was configured for a
// multi-config generator and `options` names no configuration. Returns the first non-zero exit
// code, or 0. Throws Error when cmake is not installed.
[[nodiscard]] int build_preset(Context& ctx, const Workspace& workspace, std::string_view preset,
                               BuildOptions options);

// `ctest --preset`, with -C when the folder was configured for a multi-config generator and
// `selection` names no configuration. Returns ctest's exit code. Throws Error when ctest is not
// installed.
[[nodiscard]] int run_tests(Context& ctx, const Workspace& workspace, std::string_view preset,
                            const TestSelection& selection);

// How many tests `selection` picks, from the "Total Tests: N" line of `ctest --preset ... -N`.
// Of `selection.extra` it passes only the options that choose tests (-C, -L, -LE, -R, -E, -I,
// -U and their long forms, with the value as the next argument or after `=`), so report files
// such as --output-junit are not written again. A test preset's outputJUnitFile and
// outputLogFile still apply to the listing, so those files end up describing it.
// Nothing when ctest fails or prints no such line, as in a dry run.
[[nodiscard]] std::optional<int> count_selected_tests(Context& ctx, const Workspace& workspace,
                                                      std::string_view preset,
                                                      const TestSelection& selection);

// The executable the target built: <build>/bin/<target>, then <build>/bin/<configuration>/
// <target>, each also with `.exe`. Nothing when none of them is a regular file.
[[nodiscard]] std::optional<std::filesystem::path>
find_built_executable(const std::filesystem::path& build_dir, std::string_view target,
                      std::string_view configuration);

// The executable `target` built in build/<preset>, looked up with find_built_executable in the
// configuration folder of a multi-config build. In a dry run, where nothing was built, the path a
// single-config build would produce. Throws Error naming build/<preset>/bin when it is missing.
[[nodiscard]] std::filesystem::path built_executable(const Context& ctx, const Workspace& workspace,
                                                     std::string_view preset,
                                                     std::string_view target);

} // namespace brace
